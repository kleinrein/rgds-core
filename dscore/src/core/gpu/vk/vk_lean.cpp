// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
#include "core/gpu/vk/vk_lean.h"

#if !DSPERATE_VULKAN
// Built without the Vulkan headers: the raster declines, and the renderer
// keeps drawing on the CPU (Renderer3D::set_gpu reports the reason).
namespace ds::gpu::vk {
struct Lean::Impl {};

Lean::~Lean() = default;

std::unique_ptr<Lean> Lean::create(Device&, bool, std::string* why, u32) {
  if (why) {
    *why = "built without Vulkan";
  }
  return nullptr;
}

bool Lean::msaa() const {
  return false;
}

GpuPoly* Lean::poly_buffer() {
  return nullptr;
}

GpuVert* Lean::vert_buffer() {
  return nullptr;
}

u32* Lean::texel_buffer(u32* cap) {
  if (cap) {
    *cap = 0;
  }
  return nullptr;
}

bool Lean::atlas_place(u32, u32, u32*) {
  return false;
}

void Lean::atlas_upload(u32, u32, u32, u32) {}

void Lean::atlas_reset() {}

GpuPost* Lean::post_buffer() {
  return nullptr;
}

bool Lean::submit(u32, u32, u32, const GpuFrame&) {
  return false;
}

void Lean::wait() {}

void Lean::wait_all() {}

const u32* Lean::output() {
  return nullptr;
}

const u32* Lean::newest_ready(bool) {
  return nullptr;
}

u64 Lean::submitted() const {
  return 0;
}

const u32* Lean::ready(u64) {
  return nullptr;
}

bool Lean::has_frame() const {
  return false;
}

u64 Lean::gpu_ns() const {
  return 0;
}

u32 Lean::draws() const {
  return 0;
}

Lean::Stats Lean::stats(bool) {
  return {};
}
} // namespace ds::gpu::vk
#else

#include "core/gpu/rgds_sample_plan.hpp"
#include "core/gpu/vk/vk_internal.h"
#include "core/gpu/vk/vk_shaders.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace ds::gpu::vk {

namespace {

constexpr u32 kTexelWords = 4u << 20; // 16 MB of decoded texels (RGDS: fewer arena restarts)
constexpr u32 kMaxDraws = 4096;
// Stencil layout: bit 7 drawn, bit 6 shadow mask, bit 5 the last write was
// translucent, bits 0-4 the pixel's polygon id as a per-frame code. The DS
// rules that read the id are "equal translucent ids don't blend" and
// "a shadow skips its own id (opaque or translucent)", so only the ids of
// translucent and shadow polygons need telling apart: they get codes 1..31
// per frame, every other id is code 0 (never equal to anything). A frame
// with more than 31 such ids folds them (id & 31: rare, and only a wrong
// same-id refusal).
constexpr u32 S_DRAWN = 0x80, S_MASK = 0x40, S_T = 0x20, S_CODE = 0x1F;

enum Pipe : u32 {
  P_OPAQUE = 0,
  P_TRANS_A,
  P_TRANS_B,
  P_TRANS_A_DW,
  P_TRANS_B_DW,
  P_MASK,
  P_SHADOW,
  P_SHADOW_PREP,
  P_MASK_CLEAR,
  P_OPAQUE_EARLY,
  P_TRANS_OPQ,
  P_TRANS_B_ND,
  P_TRANS_B_DW_ND,
  P_MASK_FAST, // RG DS: P_MASK without a fragment stage, for runs that cannot fail the alpha test
  P_SHADOW_EARLY,
  P_MOD_OPAQUE,
  P_MOD_EARLY,
  P_COUNT
}; // _ND: pass B without discard (RG DS, DS_LEAN_NODISCARD)
}

struct Lean::Impl {
  const DeviceInternal* vk = nullptr;
  const Api* api = nullptr;
  Device* dev = nullptr;
  bool msaa = false, timing = false;
  bool store_out = false; // RG DS: the resolve writes out[slot] itself (no record image or copy)
  // RG DS: with no fog to apply, a frame needs no resolve: colour goes straight to the slot's linear image in cached
  // memory, the record as the compositor reads it (Mario Kart's ink scene at 3x: 23.2 ms of GPU time with the resolve,
  // 19.5 without). A fog frame takes the resolve path. DS_LEAN_RESOLVE=1: always that path.
  bool direct = false;
  u32 width = 256, height = 192, scale = 1;
  double tick_ns = 0;
  VkFormat ds_format = VK_FORMAT_D24_UNORM_S8_UINT;

  static constexpr u32 kSlots = 4;
  // The frame's polygons, vertices and post tables are staged on the host
  // (built and read there: mapped write-combined memory is not for reading)
  // and copied once into the slot's own device buffers, so the next frame
  // is built while the GPU draws this one. The texel arena is shared and
  // append-only: a frame reads only what was in it when it was submitted.
  std::vector<GpuPoly> host_polys;
  std::vector<GpuVert> host_verts;
  GpuPost host_post{};
  Buffer polys[kSlots], verts[kSlots], post[kSlots], texels, out[kSlots];
  std::vector<u8> nverts; // each polygon's vertex count in the slot's order (the slot's records are not for reading)
  u32 tex_flushed = 0;    // arena words already flushed to the GPU

  struct Img {
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
  };

  // RG DS: the texture atlas (RGBA8 integer texels, optimal tiling), filled from the
  // arena by copies recorded at submit; shelves of one height each.
  static constexpr u32 kAtlas = 2048;
  Img atlas;
  VkSampler atlas_sampler = VK_NULL_HANDLE;
  bool atlas_ready = false; // out of UNDEFINED (shader-read layout between submits)

  struct Shelf {
    u32 y, h, x;
  };

  std::vector<Shelf> shelves;
  u32 atlas_top = 0;
  std::mutex atlas_m; // pending copies: queued on the emulation thread, taken by submit
  std::vector<VkBufferImageCopy> atlas_pending;
  Img col_ms, ds_ms, fog_ms, res; // multisampled colour, depth/stencil and fog flag (transient); the 1x resolved record

  struct Linear {
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    Buffer map; // the mapping, for the reader
  };

  Linear lin[kSlots];
  bool slot_direct[kSlots] = {}; // the slot's frame is in lin[], not out[]

  const Buffer& record(u32 slot) const { return slot_direct[slot] ? lin[slot].map : out[slot]; }

  VkImageView ds_depth_view = VK_NULL_HANDLE; // the depth aspect alone, for the resolve's input attachment
  VkShaderModule mod_vert = VK_NULL_HANDLE, mod_frag = VK_NULL_HANDLE, mod_frag_early = VK_NULL_HANDLE,
                 mod_frag_opq = VK_NULL_HANDLE, mod_frag_trans = VK_NULL_HANDLE, mod_frag_trans_nd = VK_NULL_HANDLE,
                 mod_res = VK_NULL_HANDLE, mod_fs = VK_NULL_HANDLE, mod_frag_d = VK_NULL_HANDLE,
                 mod_frag_shadow_d = VK_NULL_HANDLE, mod_frag_early_d = VK_NULL_HANDLE, mod_frag_opq_d = VK_NULL_HANDLE,
                 mod_frag_trans_d = VK_NULL_HANDLE, mod_frag_trans_nd_d = VK_NULL_HANDLE;
  bool nostencil = false; // DS_LEAN_NOSTENCIL=1: translucent pass B alone, always (debug)
  // RG DS, measured switches (docs/PERFORMANCE.md). DS_LEAN_HALFPX=1: the viewport
  // sits half a pixel on and the fragment stage reads its varyings at the centre
  // instead of interpolateAtOffset(-0.5). DS_LEAN_NODISCARD=1: every translucent
  // pass B without discard (early ZS; its stencil and depth updates for would-be
  // discarded fragments are real side effects), =2: only the runs where no
  // fragment can be discarded, which changes nothing by construction.
  bool halfpx = false;
  u32 nodiscard = 0;
  // RG DS: fog without the resolve, after DSperate's fog by vertex (6470e500) but keeping the table's bends. The
  // resolve reads each pixel's colour, depth and fog flag back from the tile and stores the word itself: a quarter of a
  // 5x frame. Here each polygon mixes the fog into its own colour. A polygon inside one straight stretch of the density
  // table interpolates its vertices' densities; one across a bend looks the table up at each pixel (fog_polygons()).
  // Not the DS's in one case: a translucent pixel is fogged by its own depth and fog bit, not by those of the pixel
  // beneath it. So only from 4x up, where the resolve costs a frame its time. DS_LEAN_VFOG=0: off, 1: at every scale.
  bool vfog = false;
  bool centre = false; // attributes at pixel centres (lean.frag DS_CENTRE), from 4x up. DS_LEAN_CENTRE=0/1
  std::vector<std::pair<s64, u32>> key; // the opaque prefix's sort keys (front to back, alpha-tested last)
  VkDescriptorSetLayout dsl = VK_NULL_HANDLE, dsl_in = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  VkDescriptorSet set[kSlots] = {}, set_in = VK_NULL_HANDLE;
  VkRenderPass rp = VK_NULL_HANDLE, rp_d = VK_NULL_HANDLE;
  VkFramebuffer fb = VK_NULL_HANDLE;
  VkPipeline pipe[2][2][P_COUNT] = {}, pipe_d[2][2][P_COUNT] = {}; // [wbuffer][depth-equal][kind]; d: direct frames
  VkPipeline pipe_f[2][2][P_COUNT] = {}; // ... direct frames whose polygons fog themselves (vfog)
  VkPipeline pipe_resolve = VK_NULL_HANDLE;
  VkCommandPool cpool = VK_NULL_HANDLE;
  VkCommandBuffer cmd[kSlots] = {};
  std::mutex m; // the slot state below: submit() on the emulation thread, newest_ready() on the compositor's
  VkFence fence[kSlots] = {};
  bool fence_live[kSlots] = {};  // submitted, not yet known finished
  bool valid[kSlots] = {};       // holds a finished, invalidated frame
  u64 gen = 0;                   // frames submitted; the newest is slot (gen - 1) % kSlots
  double submit_at[kSlots] = {}; // wall ms of each slot's submit (trace)
  u64 asked_gen = 0;             // the generation newest_ready() was last asked about (trace: the read gap)
  VkQueryPool qpool = VK_NULL_HANDLE;
  u64 last_gpu_ns = 0;
  u32 last_draws = 0;
  double sync_ms = 0; // DS_LEAN_SYNC
  u32 sync_n = 0;
  Lean::Stats st;

  void destroy() {
    if (!vk) {
      return;
    }
    const Api& a = *api;
    for (u32 i = 0; i < kSlots; ++i) {
      if (fence_live[i]) {
        a.vkWaitForFences(vk->dev, 1, &fence[i], VK_TRUE, ~0ull);
        fence_live[i] = false;
      }
    }
    for (auto& wb : pipe) {
      for (auto& row : wb) {
        for (auto& p : row) {
          if (p) {
            a.vkDestroyPipeline(vk->dev, p, nullptr);
          }
        }
      }
    }
    for (auto& wb : pipe_d) {
      for (auto& row : wb) {
        for (auto& p : row) {
          if (p) {
            a.vkDestroyPipeline(vk->dev, p, nullptr);
          }
        }
      }
    }
    for (auto& wb : pipe_f) {
      for (auto& row : wb) {
        for (auto& p : row) {
          if (p) {
            a.vkDestroyPipeline(vk->dev, p, nullptr);
          }
        }
      }
    }
    for (Linear& l : lin) {
      if (l.fb) {
        a.vkDestroyFramebuffer(vk->dev, l.fb, nullptr);
      }
      if (l.view) {
        a.vkDestroyImageView(vk->dev, l.view, nullptr);
      }
      if (l.img) {
        a.vkDestroyImage(vk->dev, l.img, nullptr);
      }
      if (l.mem) {
        a.vkFreeMemory(vk->dev, l.mem, nullptr);
      }
    }
    if (rp_d) {
      a.vkDestroyRenderPass(vk->dev, rp_d, nullptr);
    }
    if (pipe_resolve) {
      a.vkDestroyPipeline(vk->dev, pipe_resolve, nullptr);
    }
    if (fb) {
      a.vkDestroyFramebuffer(vk->dev, fb, nullptr);
    }
    if (rp) {
      a.vkDestroyRenderPass(vk->dev, rp, nullptr);
    }
    if (ds_depth_view) {
      a.vkDestroyImageView(vk->dev, ds_depth_view, nullptr);
    }
    for (Img* im : {&col_ms, &ds_ms, &fog_ms, &res}) {
      if (im->view) {
        a.vkDestroyImageView(vk->dev, im->view, nullptr);
      }
      if (im->img) {
        a.vkDestroyImage(vk->dev, im->img, nullptr);
      }
      if (im->mem) {
        a.vkFreeMemory(vk->dev, im->mem, nullptr);
      }
    }
    if (qpool) {
      a.vkDestroyQueryPool(vk->dev, qpool, nullptr);
    }
    for (VkFence f : fence) {
      if (f) {
        a.vkDestroyFence(vk->dev, f, nullptr);
      }
    }
    if (cpool) {
      a.vkDestroyCommandPool(vk->dev, cpool, nullptr);
    }
    if (pool) {
      a.vkDestroyDescriptorPool(vk->dev, pool, nullptr);
    }
    if (layout) {
      a.vkDestroyPipelineLayout(vk->dev, layout, nullptr);
    }
    if (dsl) {
      a.vkDestroyDescriptorSetLayout(vk->dev, dsl, nullptr);
    }
    if (dsl_in) {
      a.vkDestroyDescriptorSetLayout(vk->dev, dsl_in, nullptr);
    }
    for (VkShaderModule* m : {&mod_vert, &mod_frag, &mod_frag_early, &mod_frag_opq, &mod_frag_trans, &mod_frag_trans_nd,
                              &mod_res, &mod_fs, &mod_frag_d, &mod_frag_shadow_d, &mod_frag_early_d, &mod_frag_opq_d,
                              &mod_frag_trans_d, &mod_frag_trans_nd_d}) {
      if (*m) {
        a.vkDestroyShaderModule(vk->dev, *m, nullptr);
      }
    }
    if (atlas_sampler) {
      a.vkDestroySampler(vk->dev, atlas_sampler, nullptr);
    }
    if (atlas.view) {
      a.vkDestroyImageView(vk->dev, atlas.view, nullptr);
    }
    if (atlas.img) {
      a.vkDestroyImage(vk->dev, atlas.img, nullptr);
    }
    if (atlas.mem) {
      a.vkFreeMemory(vk->dev, atlas.mem, nullptr);
    }
    if (texels) {
      dev->free(texels);
    }
    for (u32 i = 0; i < kSlots; ++i) {
      for (Buffer* b : {&polys[i], &verts[i], &post[i], &out[i]}) {
        if (*b) {
          dev->free(*b);
        }
      }
    }
  }
};

Lean::~Lean() {
  if (d_) {
    d_->destroy();
  }
}

bool Lean::msaa() const {
  return d_->msaa;
}

GpuPoly* Lean::poly_buffer() {
  return d_->host_polys.data();
}

GpuVert* Lean::vert_buffer() {
  return d_->host_verts.data();
}

u32* Lean::texel_buffer(u32* cap) {
  if (cap) {
    *cap = kTexelWords;
  }
  return static_cast<u32*>(d_->texels.ptr);
}

bool Lean::atlas_place(u32 w, u32 h, u32* corner) {
  Impl& d = *d_;
  if (!w || !h || w > Impl::kAtlas || h > Impl::kAtlas) {
    return false;
  }
  for (Impl::Shelf& s : d.shelves) {
    if (s.h == h && s.x + w <= Impl::kAtlas) {
      *corner = s.x | (s.y << 16);
      s.x += w;
      return true;
    }
  }
  if (d.atlas_top + h > Impl::kAtlas) {
    return false;
  }
  d.shelves.push_back({d.atlas_top, h, w});
  *corner = d.atlas_top << 16;
  d.atlas_top += h;
  return true;
}

void Lean::atlas_upload(u32 word, u32 corner, u32 w, u32 h) {
  VkBufferImageCopy c{};
  c.bufferOffset = VkDeviceSize{word} * sizeof(u32);
  c.bufferRowLength = w;
  c.bufferImageHeight = h;
  c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  c.imageOffset = {static_cast<s32>(corner & 0xFFFF), static_cast<s32>(corner >> 16), 0};
  c.imageExtent = {w, h, 1};
  std::lock_guard<std::mutex> lk(d_->atlas_m);
  d_->atlas_pending.push_back(c);
}

void Lean::atlas_reset() {
  Impl& d = *d_;
  d.shelves.clear();
  d.atlas_top = 0;
  std::lock_guard<std::mutex> lk(d.atlas_m);
  d.atlas_pending.clear();
}

GpuPost* Lean::post_buffer() {
  return &d_->host_post;
}

const u32* Lean::output() {
  return newest_ready(false);
}

bool Lean::has_frame() const {
  return d_->gen != 0;
}

u64 Lean::gpu_ns() const {
  return d_->last_gpu_ns;
}

u32 Lean::draws() const {
  return d_->last_draws;
}

Lean::Stats Lean::stats(bool reset) {
  std::lock_guard<std::mutex> lk(d_->m);
  Stats s = d_->st;
  if (reset) {
    d_->st = Stats{};
  }
  return s;
}

static double now_ms() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::unique_ptr<Lean> Lean::create(Device& dev, bool msaa, std::string* why, u32 scale) {
  auto fail_null = [&](const char* m) {
    if (why) {
      *why = m;
    }
    return nullptr;
  };
  if (!rgds::valid_scale(static_cast<int>(scale))) {
    return fail_null("internal scale must be 1..5 or 2.5x");
  }
  static const bool timing_log = std::getenv("DS_HIRES_DEBUG") != nullptr;
  const double created_at = now_ms();
  auto mark = [&](const char* what) {
    if (timing_log) {
      std::fprintf(stderr, "gpu lean timing: %s at %.1f ms\n", what, now_ms() - created_at);
    }
  };
  const DeviceInternal* vk = dev.internal();
  if (!vk || !vk->api) {
    return fail_null("no Vulkan context");
  }
  const Api& a = *vk->api;
  if (!dev.limits().graphics || !a.vkCreateGraphicsPipelines || !a.vkCreateRenderPass || !a.vkCmdCopyImageToBuffer) {
    return fail_null("no graphics queue");
  }
  std::unique_ptr<Lean> self(new Lean);
  self->d_ = std::make_unique<Impl>();
  Impl& d = *self->d_;
  d.vk = vk;
  d.api = &a;
  d.dev = &dev;
  d.scale = scale;
  d.width = 128 * rgds::half_units(scale);
  d.height = 96 * rgds::half_units(scale);
  VkPhysicalDeviceProperties props{};
  a.vkGetPhysicalDeviceProperties(vk->phys, &props);
  if (d.width > props.limits.maxFramebufferWidth || d.height > props.limits.maxFramebufferHeight ||
      d.width > props.limits.maxImageDimension2D || d.height > props.limits.maxImageDimension2D) {
    return fail_null("internal resolution exceeds GPU limits");
  }
  auto fail = [&](const char* m) {
    if (why) {
      *why = m;
    }
    return nullptr;
  };
  d.msaa = msaa && dev.limits().msaa4 &&
           !(std::getenv("DS_LEAN_MSAA") &&
             std::atoi(std::getenv("DS_LEAN_MSAA")) == 0); // DS_LEAN_MSAA=0: off regardless (debug)
  const VkSampleCountFlagBits samples = d.msaa ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
  // RG DS: single-sample frames resolve straight into the slot's readback
  // buffer. The copy alone cost ~7 ms of GPU time per 5x frame on PanVK.
  d.store_out = !d.msaa && dev.limits().fragment_stores && !std::getenv("DS_LEAN_COPYOUT");
  d.direct = !d.msaa && dev.limits().dual_src && !std::getenv("DS_LEAN_RESOLVE");

  {
    const char* e = std::getenv("DS_LEAN_VFOG");
    d.vfog = d.direct && (e ? std::atoi(e) != 0 : d.scale >= 4);
    e = std::getenv("DS_LEAN_CENTRE");
    d.centre = e ? std::atoi(e) != 0 : d.scale >= 4;
  }

  // Buffers.
  d.host_polys.resize(DS_MAX_POLYS);
  d.host_verts.resize(DS_MAX_VERTS);
  d.nverts.resize(DS_MAX_POLYS);
  d.texels = dev.alloc(sizeof(u32) * kTexelWords, Access::CpuWrite);
  if (!d.texels) {
    return fail("buffer allocation");
  }
  for (u32 i = 0; i < Impl::kSlots; ++i) {
    d.polys[i] = dev.alloc(sizeof(GpuPoly) * DS_MAX_POLYS, Access::CpuWrite);
    d.verts[i] = dev.alloc(sizeof(GpuVert) * DS_MAX_VERTS, Access::CpuWrite);
    d.post[i] = dev.alloc(sizeof(GpuPost), Access::CpuWrite);
    d.out[i] = dev.alloc(sizeof(u32) * d.width * d.height, Access::CpuRead);
    if (!d.polys[i] || !d.verts[i] || !d.post[i] || !d.out[i]) {
      return fail("buffer allocation");
    }
  }
  {
    // The texture atlas: device-local, optimal tiling, sampled by texelFetch.
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UINT;
    ii.extent = {Impl::kAtlas, Impl::kAtlas, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (a.vkCreateImage(vk->dev, &ii, nullptr, &d.atlas.img) != VK_SUCCESS) {
      return fail("texture atlas");
    }
    VkMemoryRequirements mr{};
    a.vkGetImageMemoryRequirements(vk->dev, d.atlas.img, &mr);
    VkPhysicalDeviceMemoryProperties amp{};
    a.vkGetPhysicalDeviceMemoryProperties(vk->phys, &amp);
    u32 type = ~0u;
    for (u32 t = 0; t < amp.memoryTypeCount && type == ~0u; ++t) {
      if ((mr.memoryTypeBits & (1u << t)) && (amp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
        type = t;
      }
    }
    for (u32 t = 0; t < amp.memoryTypeCount && type == ~0u; ++t) {
      if (mr.memoryTypeBits & (1u << t)) {
        type = t;
      }
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = type;
    if (type == ~0u || a.vkAllocateMemory(vk->dev, &ai, nullptr, &d.atlas.mem) != VK_SUCCESS ||
        a.vkBindImageMemory(vk->dev, d.atlas.img, d.atlas.mem, 0) != VK_SUCCESS) {
      return fail("texture atlas memory");
    }
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = d.atlas.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UINT;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (a.vkCreateImageView(vk->dev, &vi, nullptr, &d.atlas.view) != VK_SUCCESS) {
      return fail("texture atlas view");
    }
    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.f;
    if (a.vkCreateSampler(vk->dev, &si, nullptr, &d.atlas_sampler) != VK_SUCCESS) {
      return fail("texture atlas sampler");
    }
  }

  // Shaders.
  auto shader = [&](Spirv s, VkShaderModule* out) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = s.bytes;
    ci.pCode = s.code;
    return a.vkCreateShaderModule(vk->dev, &ci, nullptr, out) == VK_SUCCESS;
  };
  if (!shader(shader_lean_vert(), &d.mod_vert) || !shader(shader_lean_frag(), &d.mod_frag) ||
      !shader(shader_lean_frag_early(), &d.mod_frag_early) || !shader(shader_lean_frag_opq(), &d.mod_frag_opq) ||
      !shader(shader_lean_frag_trans(), &d.mod_frag_trans) ||
      !shader(shader_lean_frag_trans_nd(), &d.mod_frag_trans_nd) ||
      !shader(d.msaa        ? shader_lean_resolve()
              : d.store_out ? shader_lean_resolve_store()
                            : shader_lean_resolve_1x(),
              &d.mod_res) ||
      !shader(shader_tri_fs(), &d.mod_fs) || !shader(shader_lean_frag_d(), &d.mod_frag_d) ||
      !shader(shader_lean_frag_shadow_d(), &d.mod_frag_shadow_d) ||
      !shader(shader_lean_frag_early_d(), &d.mod_frag_early_d) ||
      !shader(shader_lean_frag_opq_d(), &d.mod_frag_opq_d) ||
      !shader(shader_lean_frag_trans_d(), &d.mod_frag_trans_d) ||
      !shader(shader_lean_frag_trans_nd_d(), &d.mod_frag_trans_nd_d)) {
    return fail("lean shaders rejected by the driver");
  }
  d.nostencil = std::getenv("DS_LEAN_NOSTENCIL") && std::atoi(std::getenv("DS_LEAN_NOSTENCIL")) != 0;
  d.halfpx = std::getenv("DS_LEAN_HALFPX") && std::atoi(std::getenv("DS_LEAN_HALFPX")) != 0;
  d.nodiscard = std::getenv("DS_LEAN_NODISCARD") ? static_cast<u32>(std::atoi(std::getenv("DS_LEAN_NODISCARD"))) : 0u;

  // Descriptors: set 0 = polys, verts, texels (texel buffer), post; set 1 = the MS colour as input attachment.
  {
    // Binding 4: the slot's readback buffer, written by the store resolve.
    VkDescriptorSetLayoutBinding b[5]{};
    for (u32 i = 0; i < 5; ++i) {
      b[i].binding = i;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
      b[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    VkDescriptorSetLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = 5;
    ci.pBindings = b;
    if (a.vkCreateDescriptorSetLayout(vk->dev, &ci, nullptr, &d.dsl) != VK_SUCCESS) {
      return fail("descriptor layout");
    }
    VkDescriptorSetLayoutBinding ib[3]{};
    for (u32 i = 0; i < 3; ++i) {
      ib[i].binding = i;
      ib[i].descriptorCount = 1;
      ib[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      ib[i].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    }
    VkDescriptorSetLayoutCreateInfo ci2{};
    ci2.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci2.bindingCount = 3;
    ci2.pBindings = ib;
    if (a.vkCreateDescriptorSetLayout(vk->dev, &ci2, nullptr, &d.dsl_in) != VK_SUCCESS) {
      return fail("input attachment layout");
    }
    VkDescriptorSetLayout sets[2] = {d.dsl, d.dsl_in};
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.size = sizeof(GpuFrame);
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 2;
    pli.pSetLayouts = sets;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (a.vkCreatePipelineLayout(vk->dev, &pli, nullptr, &d.layout) != VK_SUCCESS) {
      return fail("pipeline layout");
    }
    VkDescriptorPoolSize psz[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * Impl::kSlots},
                                   {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, Impl::kSlots},
                                   {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 3}};
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = Impl::kSlots + 1;
    dpi.poolSizeCount = 3;
    dpi.pPoolSizes = psz;
    if (a.vkCreateDescriptorPool(vk->dev, &dpi, nullptr, &d.pool) != VK_SUCCESS) {
      return fail("descriptor pool");
    }
    VkDescriptorSetLayout layouts[Impl::kSlots + 1];
    for (u32 i = 0; i < Impl::kSlots; ++i) {
      layouts[i] = d.dsl;
    }
    layouts[Impl::kSlots] = d.dsl_in;
    VkDescriptorSet got[Impl::kSlots + 1];
    VkDescriptorSetAllocateInfo dsa{};
    dsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsa.descriptorPool = d.pool;
    dsa.descriptorSetCount = Impl::kSlots + 1;
    dsa.pSetLayouts = layouts;
    if (a.vkAllocateDescriptorSets(vk->dev, &dsa, got) != VK_SUCCESS) {
      return fail("descriptor sets");
    }
    for (u32 i = 0; i < Impl::kSlots; ++i) {
      d.set[i] = got[i];
    }
    d.set_in = got[Impl::kSlots];
    for (u32 sl = 0; sl < Impl::kSlots; ++sl) {
      VkDescriptorBufferInfo bi[5]{};
      const Buffer* src[5] = {&d.polys[sl], &d.verts[sl], &d.texels, &d.post[sl], &d.out[sl]};
      VkWriteDescriptorSet w[5]{};
      for (u32 i = 0; i < 5; ++i) {
        bi[i].buffer = vk_buf(*src[i]);
        bi[i].range = VK_WHOLE_SIZE;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = d.set[sl];
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &bi[i];
      }
      VkDescriptorImageInfo atlas_info{};
      atlas_info.sampler = d.atlas_sampler;
      atlas_info.imageView = d.atlas.view;
      atlas_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      w[2].pBufferInfo = nullptr;
      w[2].pImageInfo = &atlas_info;
      a.vkUpdateDescriptorSets(vk->dev, 5, w, 0, nullptr);
    }
  }

  // Images.
  VkPhysicalDeviceMemoryProperties mp{};
  a.vkGetPhysicalDeviceMemoryProperties(vk->phys, &mp);
  auto make_image = [&](VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect, Impl::Img& o,
                        VkSampleCountFlagBits smp) {
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = fmt;
    ii.extent = {d.width, d.height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = smp;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (a.vkCreateImage(vk->dev, &ii, nullptr, &o.img) != VK_SUCCESS) {
      return false;
    }
    VkMemoryRequirements mr{};
    a.vkGetImageMemoryRequirements(vk->dev, o.img, &mr);
    u32 type = ~0u;
    if (usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) {
      for (u32 t = 0; t < mp.memoryTypeCount && type == ~0u; ++t) {
        if ((mr.memoryTypeBits & (1u << t)) &&
            (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)) {
          type = t;
        }
      }
    }
    for (u32 t = 0; t < mp.memoryTypeCount && type == ~0u; ++t) {
      if ((mr.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
        type = t;
      }
    }
    for (u32 t = 0; t < mp.memoryTypeCount && type == ~0u; ++t) {
      if (mr.memoryTypeBits & (1u << t)) {
        type = t;
      }
    }
    if (type == ~0u) {
      return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = type;
    if (a.vkAllocateMemory(vk->dev, &ai, nullptr, &o.mem) != VK_SUCCESS) {
      return false;
    }
    if (a.vkBindImageMemory(vk->dev, o.img, o.mem, 0) != VK_SUCCESS) {
      return false;
    }
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = o.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    return a.vkCreateImageView(vk->dev, &vi, nullptr, &o.view) == VK_SUCCESS;
  };
  {
    VkFormatProperties fp{};
    // Float depth first: W-buffer mode stores 1/w, and at DS depths of tens
    // of thousands neighbouring values are 1e-9 apart, below a 24-bit fixed
    // step (6e-8), so a shadow volume's face and the ground it meets compared
    // equal. A float keeps the relative precision. DS_LEAN_D24=1 forces D24S8.
    a.vkGetPhysicalDeviceFormatProperties(vk->phys, VK_FORMAT_D32_SFLOAT_S8_UINT, &fp);
    const bool d32 = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
                     !(std::getenv("DS_LEAN_D24") && std::atoi(std::getenv("DS_LEAN_D24")) != 0);
    d.ds_format = d32 ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D24_UNORM_S8_UINT;
  }
  const VkImageUsageFlags transient = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
  if (!make_image(VK_FORMAT_R8G8B8A8_UNORM,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | transient,
                  VK_IMAGE_ASPECT_COLOR_BIT, d.col_ms, samples)) {
    return fail("MSAA colour attachment");
  }
  if (!make_image(d.ds_format,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | transient,
                  VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, d.ds_ms, samples)) {
    return fail("MSAA depth/stencil attachment");
  }
  {
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = d.ds_ms.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = d.ds_format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (a.vkCreateImageView(vk->dev, &vi, nullptr, &d.ds_depth_view) != VK_SUCCESS) {
      return fail("depth input view");
    }
  }
  if (!make_image(VK_FORMAT_R8_UNORM,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | transient,
                  VK_IMAGE_ASPECT_COLOR_BIT, d.fog_ms, samples)) {
    return fail("MSAA fog attachment");
  }
  if (!d.store_out &&
      !make_image(VK_FORMAT_R32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                  VK_IMAGE_ASPECT_COLOR_BIT, d.res, VK_SAMPLE_COUNT_1_BIT)) {
    return fail("resolve attachment");
  }
  {
    VkDescriptorImageInfo di[3]{};
    di[0].imageView = d.col_ms.view;
    di[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    di[1].imageView = d.ds_depth_view;
    di[1].imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    di[2].imageView = d.fog_ms.view;
    di[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w[3]{};
    for (u32 i = 0; i < 3; ++i) {
      w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w[i].dstSet = d.set_in;
      w[i].dstBinding = i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
      w[i].pImageInfo = &di[i];
    }
    a.vkUpdateDescriptorSets(vk->dev, 3, w, 0, nullptr);
  }

  // The direct frames' images. Any step the driver refuses just leaves the resolve path, for every frame.
  auto make_linear = [&](Impl::Linear& l) {
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {d.width, d.height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_LINEAR;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (a.vkCreateImage(vk->dev, &ii, nullptr, &l.img) != VK_SUCCESS) {
      return false;
    }
    VkMemoryRequirements mr{};
    a.vkGetImageMemoryRequirements(vk->dev, l.img, &mr);
    const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    u32 type = ~0u;
    for (u32 t = 0; t < mp.memoryTypeCount && type == ~0u; ++t) {
      if ((mr.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & need) == need) {
        type = t;
      }
    }
    if (type == ~0u) {
      return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = type;
    void* ptr = nullptr;
    if (a.vkAllocateMemory(vk->dev, &ai, nullptr, &l.mem) != VK_SUCCESS ||
        a.vkBindImageMemory(vk->dev, l.img, l.mem, 0) != VK_SUCCESS ||
        a.vkMapMemory(vk->dev, l.mem, 0, VK_WHOLE_SIZE, 0, &ptr) != VK_SUCCESS) {
      return false;
    }
    // The reader takes the record row-major at the internal resolution.
    const VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    VkSubresourceLayout lay{};
    a.vkGetImageSubresourceLayout(vk->dev, l.img, &sub, &lay);
    if (lay.offset || lay.rowPitch != VkDeviceSize{d.width} * sizeof(u32)) {
      return false;
    }
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = l.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ii.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (a.vkCreateImageView(vk->dev, &vi, nullptr, &l.view) != VK_SUCCESS) {
      return false;
    }
    l.map.ptr = ptr;
    l.map.size = mr.size;
    l.map.memory = reinterpret_cast<u64>(l.mem);
    return true;
  };
  if (d.direct) {
    VkFormatProperties fp{};
    a.vkGetPhysicalDeviceFormatProperties(vk->phys, VK_FORMAT_R8G8B8A8_UNORM, &fp);
    d.direct = (fp.linearTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) != 0;
  }
  for (u32 i = 0; i < Impl::kSlots && d.direct; ++i) {
    d.direct = make_linear(d.lin[i]);
  }

  // Render pass: subpass 0 draws into the MS colour + depth/stencil, subpass 1 resolves into the 1x record.
  {
    // Attachments: 0 colour, 1 depth/stencil, 2 fog flag (all transient),
    // 3 the 1x record (copy-out mode only; the store resolve has none).
    VkAttachmentDescription at[4]{};
    at[0].format = VK_FORMAT_R8G8B8A8_UNORM;
    at[0].samples = samples;
    at[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    at[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    at[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    at[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    at[1].format = d.ds_format;
    at[1].samples = samples;
    at[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    at[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    at[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    at[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    at[2] = at[0];
    at[2].format = VK_FORMAT_R8_UNORM; // the fog flag: cleared to the rear plane's, never stored
    at[3].format = VK_FORMAT_R32_UINT;
    at[3].samples = VK_SAMPLE_COUNT_1_BIT;
    at[3].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    at[3].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at[3].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    at[3].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at[3].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    at[3].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const u32 nattach = d.store_out ? 3 : 4;
    VkAttachmentReference c0[2] = {{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                   {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}},
                          ds0{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference in1[3] = {{0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                    {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
                                    {2, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}},
                          c1{3, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp[2]{};
    sp[0].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp[0].colorAttachmentCount = 2;
    sp[0].pColorAttachments = c0;
    sp[0].pDepthStencilAttachment = &ds0;
    sp[1].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp[1].inputAttachmentCount = 3;
    sp[1].pInputAttachments = in1;
    sp[1].colorAttachmentCount = d.store_out ? 0 : 1;
    sp[1].pColorAttachments = d.store_out ? nullptr : &c1;
    VkSubpassDependency dep[2]{};
    dep[0].srcSubpass = 0;
    dep[0].dstSubpass = 1;
    dep[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
    dep[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    dep[1].srcSubpass = 1;
    dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = nattach;
    rpi.pAttachments = at;
    rpi.subpassCount = 2;
    rpi.pSubpasses = sp;
    rpi.dependencyCount = d.store_out ? 1 : 2;
    rpi.pDependencies = dep;
    if (a.vkCreateRenderPass(vk->dev, &rpi, nullptr, &d.rp) != VK_SUCCESS) {
      return fail("render pass");
    }
    VkImageView views[4] = {d.col_ms.view, d.ds_ms.view, d.fog_ms.view, d.res.view};
    VkFramebufferCreateInfo fbi{};
    fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbi.renderPass = d.rp;
    fbi.attachmentCount = nattach;
    fbi.pAttachments = views;
    fbi.width = d.width;
    fbi.height = d.height;
    fbi.layers = 1;
    if (a.vkCreateFramebuffer(vk->dev, &fbi, nullptr, &d.fb) != VK_SUCCESS) {
      return fail("framebuffer");
    }
    if (d.direct) {
      // Colour into the linear image, kept; depth/stencil as above. One subpass: nothing follows.
      VkAttachmentDescription dat[2] = {at[0], at[1]};
      dat[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      dat[0].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
      dat[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
      VkAttachmentReference dc{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
      VkSubpassDescription dsp{};
      dsp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
      dsp.colorAttachmentCount = 1;
      dsp.pColorAttachments = &dc;
      dsp.pDepthStencilAttachment = &ds0;
      VkRenderPassCreateInfo drp{};
      drp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
      drp.attachmentCount = 2;
      drp.pAttachments = dat;
      drp.subpassCount = 1;
      drp.pSubpasses = &dsp;
      if (a.vkCreateRenderPass(vk->dev, &drp, nullptr, &d.rp_d) != VK_SUCCESS) {
        return fail("direct render pass");
      }
      for (Impl::Linear& l : d.lin) {
        VkImageView dv[2] = {l.view, d.ds_ms.view};
        VkFramebufferCreateInfo dfb = fbi;
        dfb.renderPass = d.rp_d;
        dfb.attachmentCount = 2;
        dfb.pAttachments = dv;
        if (a.vkCreateFramebuffer(vk->dev, &dfb, nullptr, &l.fb) != VK_SUCCESS) {
          return fail("direct framebuffer");
        }
      }
    }
  }

  // Pipelines: one vertex/fragment pair, the DS rules in depth, stencil and blend state.
  auto pipeline = [&](bool wbuf, bool eq, u32 kind, bool direct, VkPipeline* out, bool fog = false) {
    // Mode 0 uses the original depth, stencil and blend state. Specialize
    // only its fragment shader, keeping mixed runs on the general pipeline.
    const bool early_shadow = kind == P_SHADOW_EARLY;
    if (early_shadow) {
      kind = P_SHADOW;
    }
    const bool modulate = kind == P_MOD_OPAQUE || kind == P_MOD_EARLY;
    if (modulate) {
      kind = kind == P_MOD_EARLY ? P_OPAQUE_EARLY : P_OPAQUE;
    }
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    // The mask clear is a full-screen triangle; it and the shadow prep touch the stencil only (no fragment stage).
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = kind == P_MASK_CLEAR ? d.mod_fs : d.mod_vert;
    st[0].pName = "main";
    const bool nd = kind == P_TRANS_B_ND || kind == P_TRANS_B_DW_ND;
    const bool trans_pass =
        kind == P_TRANS_A || kind == P_TRANS_B || kind == P_TRANS_A_DW || kind == P_TRANS_B_DW || nd;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = early_shadow             ? d.mod_frag_early
                   : kind == P_OPAQUE_EARLY ? (direct ? d.mod_frag_early_d : d.mod_frag_early)
                   : kind == P_TRANS_OPQ    ? (direct ? d.mod_frag_opq_d : d.mod_frag_opq)
                   : nd                     ? (direct ? d.mod_frag_trans_nd_d : d.mod_frag_trans_nd)
                   : trans_pass             ? (direct ? d.mod_frag_trans_d : d.mod_frag_trans)
                   : direct                 ? (kind == P_SHADOW ? d.mod_frag_shadow_d : d.mod_frag_d)
                                            : d.mod_frag;
    st[1].pName = "main";
    // Both stages' constants: DS_HALFPX, DS_MODULATE, DS_FOG, DS_WBUF, DS_CENTRE.
    const VkSpecializationMapEntry sme[] = {{0, 0, sizeof(u32)},
                                            {1, sizeof(u32), sizeof(u32)},
                                            {2, 2 * sizeof(u32), sizeof(u32)},
                                            {3, 3 * sizeof(u32), sizeof(u32)},
                                            {4, 4 * sizeof(u32), sizeof(u32)}};
    const u32 options[] = {d.halfpx ? 1u : 0u, modulate ? 1u : 0u, fog ? 1u : 0u, wbuf ? 1u : 0u, d.centre ? 1u : 0u};
    const VkSpecializationInfo spec{5, sme, sizeof options, options};
    if (kind != P_MASK_CLEAR) {
      st[0].pSpecializationInfo = &spec;
    }
    st[1].pSpecializationInfo = &spec;
    const bool stencil_only = kind == P_MASK_CLEAR || kind == P_SHADOW_PREP;
    // RG DS: a mask polygon keeps its own alpha (shadow mode is a decal), so where none of a run's polygons can fail
    // the alpha test (DS_PF_NO_ATEST) its fragment stage decides nothing: depth and stencil only, no shading. Mask
    // volumes set their bit where the depth test FAILS, so the full stage ran for every covered pixel (measured: the
    // MKDS line-up's kart shadows were ~2.5 ms of GPU a frame at 3x).
    const bool no_fs = stencil_only || kind == P_MASK_FAST;
    VkPipelineVertexInputStateCreateInfo vin{};
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const float vo = d.halfpx ? 0.5f : 0.f; // DS_LEAN_HALFPX: pixel centres land on the DS corner samples
    VkViewport vp{vo, vo, static_cast<float>(d.width), static_cast<float>(d.height), 0.f, 1.f};
    VkRect2D sc{{0, 0}, {d.width, d.height}};
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.pViewports = &vp;
    vps.scissorCount = 1;
    vps.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = samples;
    VkPipelineDepthStencilStateCreateInfo dss{};
    dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    dss.depthTestEnable = stencil_only ? VK_FALSE : VK_TRUE;
    dss.depthCompareOp = wbuf ? (eq ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_GREATER)
                              : (eq ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS);
    dss.depthWriteEnable = (kind == P_OPAQUE || kind == P_OPAQUE_EARLY || kind == P_TRANS_OPQ || kind == P_TRANS_A_DW ||
                            kind == P_TRANS_B_DW || kind == P_TRANS_B_DW_ND)
                               ? VK_TRUE
                               : VK_FALSE;
    dss.stencilTestEnable = VK_TRUE;
    VkStencilOpState so{};
    so.failOp = VK_STENCIL_OP_KEEP;
    so.depthFailOp = VK_STENCIL_OP_KEEP;
    so.passOp = VK_STENCIL_OP_KEEP;
    so.compareOp = VK_COMPARE_OP_ALWAYS;
    so.compareMask = 0;
    so.writeMask = 0;
    so.reference = 0;
    switch (kind) {
    case P_OPAQUE:
    case P_OPAQUE_EARLY:
    case P_TRANS_OPQ: // drawn, not translucent, this code (reference = drawn | code, set per draw)
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_DRAWN | S_T | S_CODE;
      break;
    case P_TRANS_A:
    case P_TRANS_A_DW: // over an undrawn pixel: written as is, now drawn, translucent, this code. The reference
      // (drawn | T | code, set per draw) serves the compare and the replace both, so the "undrawn" test is NOT_EQUAL on the drawn bit.
      so.compareOp = VK_COMPARE_OP_NOT_EQUAL;
      so.compareMask = S_DRAWN;
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_DRAWN | S_T | S_CODE;
      break;
    case P_TRANS_B:
    case P_TRANS_B_DW:
    case P_TRANS_B_ND:
    case P_TRANS_B_DW_ND: // over a drawn pixel that is not a translucent one of the same code: blended
      so.compareOp = d.nostencil ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_NOT_EQUAL;
      so.compareMask = S_DRAWN | S_T | S_CODE;
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_DRAWN | S_T | S_CODE;
      break;
    case P_MASK: // shadow mask: where the depth test fails the mask bit is set; nothing else changes
    case P_MASK_FAST:
      so.depthFailOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_MASK;
      so.reference = S_MASK;
      break;
    case P_MASK_CLEAR: // a new mask set: the mask bit off everywhere (reference 0)
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_MASK;
      break;
    case P_SHADOW_PREP: // the shadow's own id: the mask bit off where the code matches (reference = code, its mask bit 0)
      so.compareOp = VK_COMPARE_OP_EQUAL;
      so.compareMask = S_CODE;
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_MASK;
      break;
    case P_SHADOW: // shadow: drawn (blended) where the mask bit is set (NOT_EQUAL to the reference's clear bit), and the
      // pixel then takes the shadow's id with the mask bit cleared (reference = T | code, replaced into mask | T | code):
      // a face sharing an edge in the same draw finds the bit clear, and a later run of the same id is kept off by
      // the prep pass (code equal). Faces and overlapping volumes darken once, as on the DS.
      so.compareOp = VK_COMPARE_OP_NOT_EQUAL;
      so.compareMask = S_MASK;
      so.passOp = VK_STENCIL_OP_REPLACE;
      so.writeMask = S_MASK | S_T | S_CODE;
      break;
    }
    dss.front = so;
    dss.back = so;
    VkPipelineColorBlendAttachmentState cba[2]{};
    cba[0].colorWriteMask = (kind == P_MASK || no_fs) ? 0u : 0xFu;
    cba[1].colorWriteMask = (kind == P_MASK || no_fs) ? 0u : 0x1u;
    const bool blend = kind == P_TRANS_B || kind == P_TRANS_B_DW || kind == P_SHADOW || nd;
    if (blend) {
      cba[0].blendEnable = VK_TRUE;
      cba[0].srcColorBlendFactor = direct ? VK_BLEND_FACTOR_SRC1_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
      cba[0].dstColorBlendFactor = direct ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      cba[0].colorBlendOp = VK_BLEND_OP_ADD;
      cba[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[0].alphaBlendOp = VK_BLEND_OP_MAX;
      // Fog flag: kept only if both the layer beneath and this polygon carry it.
      cba[1].blendEnable = VK_TRUE;
      cba[1].srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[1].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[1].colorBlendOp = VK_BLEND_OP_MIN;
      cba[1].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[1].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba[1].alphaBlendOp = VK_BLEND_OP_MIN;
    }
    VkPipelineColorBlendStateCreateInfo cbs{};
    cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbs.attachmentCount = direct ? 1 : 2;
    cbs.pAttachments = cba;
    const VkDynamicState dyn = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
    VkPipelineDynamicStateCreateInfo dys{};
    dys.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dys.dynamicStateCount = 1;
    dys.pDynamicStates = &dyn;
    VkGraphicsPipelineCreateInfo gpi{};
    gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpi.stageCount = no_fs ? 1 : 2;
    gpi.pStages = st;
    gpi.pVertexInputState = &vin;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vps;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &dss;
    gpi.pColorBlendState = &cbs;
    gpi.pDynamicState = &dys;
    gpi.layout = d.layout;
    gpi.renderPass = direct ? d.rp_d : d.rp;
    gpi.subpass = 0;
    return a.vkCreateGraphicsPipelines(vk->dev, VK_NULL_HANDLE, 1, &gpi, nullptr, out) == VK_SUCCESS;
  };
  mark("resources");
  for (u32 wb = 0; wb < 2; ++wb) {
    for (u32 eq = 0; eq < 2; ++eq) {
      for (u32 k = 0; k < P_COUNT; ++k) {
        if (!pipeline(wb != 0, eq != 0, k, false, &d.pipe[wb][eq][k]) ||
            (d.direct && k != P_SHADOW_EARLY && !pipeline(wb != 0, eq != 0, k, true, &d.pipe_d[wb][eq][k])) ||
            (d.vfog && k != P_SHADOW_EARLY && !pipeline(wb != 0, eq != 0, k, true, &d.pipe_f[wb][eq][k], true))) {
          return fail("graphics pipeline");
        }
      }
    }
  }
  mark("pipelines");
  {
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = d.mod_fs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = d.mod_res;
    st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{};
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0.f, 0.f, static_cast<float>(d.width), static_cast<float>(d.height), 0.f, 1.f};
    VkRect2D sc{{0, 0}, {d.width, d.height}};
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.pViewports = &vp;
    vps.scissorCount = 1;
    vps.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xFu;
    VkPipelineColorBlendStateCreateInfo cbs{};
    cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbs.attachmentCount = d.store_out ? 0 : 1;
    cbs.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo gpi{};
    gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpi.stageCount = 2;
    gpi.pStages = st;
    gpi.pVertexInputState = &vin;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vps;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pColorBlendState = &cbs;
    gpi.layout = d.layout;
    gpi.renderPass = d.rp;
    gpi.subpass = 1;
    if (a.vkCreateGraphicsPipelines(vk->dev, VK_NULL_HANDLE, 1, &gpi, nullptr, &d.pipe_resolve) != VK_SUCCESS) {
      return fail("resolve pipeline");
    }
  }

  // Commands, fence, timestamps.
  {
    VkCommandPoolCreateInfo cpi{};
    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = vk->qfam;
    if (a.vkCreateCommandPool(vk->dev, &cpi, nullptr, &d.cpool) != VK_SUCCESS) {
      return fail("command pool");
    }
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = d.cpool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = Impl::kSlots;
    if (a.vkAllocateCommandBuffers(vk->dev, &cai, d.cmd) != VK_SUCCESS) {
      return fail("command buffers");
    }
    VkFenceCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    for (u32 i = 0; i < Impl::kSlots; ++i) {
      if (a.vkCreateFence(vk->dev, &fi, nullptr, &d.fence[i]) != VK_SUCCESS) {
        return fail("fence");
      }
    }
    d.timing = std::getenv("DS_VK_TIMING") && dev.limits().timestamp_period_ns > 0 && a.vkCreateQueryPool;
    if (d.timing) {
      VkQueryPoolCreateInfo qi{};
      qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
      qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qi.queryCount = 2 * Impl::kSlots;
      if (a.vkCreateQueryPool(vk->dev, &qi, nullptr, &d.qpool) != VK_SUCCESS) {
        d.timing = false;
      }
      d.tick_ns = dev.limits().timestamp_period_ns;
    }
  }
  self->ready_ = true;
  mark("ready");
  std::fprintf(stderr, "gpu lean: %ux (%ux%u)%s, %s depth/stencil, %s%s\n", d.scale, d.width, d.height,
               d.msaa ? " with 4x MSAA" : " (no MSAA)", d.ds_format == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8",
               d.direct ? "direct frames, else " : "", d.store_out ? "store readback" : "copy readback");
  return self;
}

// The fog density (0 to 127) at place `u` of the table.
static float fog_at(const GpuPost& ps, float u) {
  u = std::clamp(u, 0.f, 32.f);
  const u32 i = static_cast<u32>(u);
  const float a = static_cast<float>(ps.density[i]), b = static_cast<float>(ps.density[i + 1]);
  return a + (b - a) * (u - static_cast<float>(i));
}

// Fog mixed into each polygon's own colour (Impl::vfog): the records' and vertices' fog fields, and the frame's rear
// plane. False when this frame needs the resolve's rules.
static bool fog_polygons(Lean::Impl& d, u32 npoly, GpuFrame& f) {
  const GpuPost& ps = d.host_post;
  // Alpha-only fog, or fog towards a translucent alpha, changes what later polygons blend with. A shift above 10
  // wraps in the table's 32 bits.
  if ((f.dispcnt & 0xC0u) != 0x80u || ((ps.fog_color >> 16) & 31u) != 31u || ps.fog_shift > 10) {
    return false;
  }
  const float per_z = static_cast<float>(1u << ps.fog_shift) / (4.f * 131072.f);
  auto place = [&](s32 z) {
    return (static_cast<float>(std::clamp<s32>(z, 0, 0xFFFFFF)) - static_cast<float>(ps.fog_offset)) * per_z;
  };
  // A pixel's fog flag starts with the rear plane's or an opaque polygon's. Without one no pixel is fogged.
  const bool rear = (f.clear_attr & 0x8000u) && ((f.clear_color >> 24) & 0x1Fu);
  bool any = rear;
  for (u32 k = 0; k < npoly; ++k) {
    GpuPoly& p = d.host_polys[k];
    p.vtop = 0;
    if (!(p.attr & 0x8000u) || (p.flags & DS_PF_SHADOW_MASK)) {
      continue;
    }
    GpuVert* v = d.host_verts.data() + p.first_vert;
    float at[16], lo = 1e30f, hi = -1e30f;
    const u32 n = std::min(p.nverts, 16u);
    for (u32 i = 0; i < n; ++i) {
      at[i] = place(v[i].z);
      lo = std::min(lo, at[i]);
      hi = std::max(hi, at[i]);
    }
    // Straight enough between its nearest and farthest vertex? One step of density is half a step of colour at most.
    const float a = fog_at(ps, lo), b = fog_at(ps, hi);
    bool line = true, none = a == 0.f && b == 0.f;
    for (int k2 = std::max(0, static_cast<int>(std::floor(lo)) + 1); k2 <= 32 && static_cast<float>(k2) < hi; ++k2) {
      const float x = static_cast<float>(k2), y = static_cast<float>(ps.density[k2]);
      none = none && y == 0.f;
      if (std::fabs(a + (b - a) * (x - lo) / (hi - lo) - y) > 1.f) {
        line = false;
        break;
      }
    }
    any = any || !(p.flags & (DS_PF_TRANSLUCENT | DS_PF_SHADOW));
    if (line && none) {
      continue;
    }
    p.vtop = line ? 1 : 2;
    for (u32 i = 0; i < n; ++i) {
      const float value = line ? fog_at(ps, at[i]) : at[i];
      std::memcpy(&v[i].pad_[0], &value, sizeof value);
    }
  }
  if (!any) {
    for (u32 k = 0; k < npoly; ++k) {
      d.host_polys[k].vtop = 0;
    }
  }
  auto six = [](u32 c) {
    return (c & 31u) ? (c & 31u) * 2u + 1u : 0u;
  };
  f.fog_rgb = six(ps.fog_color) | (six(ps.fog_color >> 5) << 8) | (six(ps.fog_color >> 10) << 16);
  if (rear) { // one depth, so one density
    u32 q = static_cast<u32>(fog_at(ps, place(static_cast<s32>(f.clear_depth & 0xFFFFFFu))));
    q = q >= 127 ? 128 : q;
    u32 c = f.clear_color & 0xFF000000u;
    const u32 ca = (c >> 24) & 0x1Fu;
    for (u32 s = 0; s < 24; s += 8) {
      c |= ((((f.fog_rgb >> s) & 63u) * q + ((f.clear_color >> s) & 63u) * (128 - q)) >> 7) << s;
    }
    f.clear_color = (c & 0xFFFFFFu) | (((31u * q + ca * (128 - q)) >> 7) << 24);
  }
  return true;
}

bool Lean::submit(u32 npoly, u32 nvert, u32 ntexels, const GpuFrame& fin) {
  Impl& d = *d_;
  const Api& a = *d.api;
  const DeviceInternal* vk = d.vk;
  if (npoly > DS_MAX_POLYS || nvert > DS_MAX_VERTS || ntexels > kTexelWords) {
    return false;
  }
  const u32 slot = static_cast<u32>(d.gen % Impl::kSlots);
  const double t_in = now_ms();
  // The slot's previous frame must be off the GPU (four back: long done).
  {
    std::lock_guard<std::mutex> lk(d.m);
    if (d.fence_live[slot]) {
      a.vkWaitForFences(vk->dev, 1, &d.fence[slot], VK_TRUE, ~0ull);
      d.fence_live[slot] = false;
    }
    d.valid[slot] = false;
  }
  const double t_prep = now_ms();
  // The arena's new texels (append-only: earlier frames' ranges are unchanged).
  if (ntexels > d.tex_flushed) {
    d.dev->flush(d.texels, sizeof(u32) * d.tex_flushed, sizeof(u32) * (ntexels - d.tex_flushed));
    d.tex_flushed = ntexels;
  }
  // Keep the original table for the host's inert-fog test. The single-sample
  // resolve reads adjacent densities in one load, as an intercept and slope.
  GpuPost post = d.host_post;
  if (!d.msaa) {
    const u32 fc = post.fog_color;
    auto six = [](u32 x) {
      return (x & 31u) ? ((x & 31u) * 2u + 1u) : 0u;
    };
    post.fog_rb = six(fc) | (six(fc >> 10) << 16);
    post.fog_ga = six(fc >> 5) | (fc & 0x1F0000u);
    for (u32 i = 0; i <= 32; ++i) {
      const u32 a = post.density[i], b = post.density[i + 1];
      post.density[i] = (a << 17) | ((b - a) & 0xFFFFu);
    }
  }
  std::memcpy(d.post[slot].ptr, &post, sizeof(GpuPost));
  d.dev->flush(d.post[slot], 0, sizeof(GpuPost));

  GpuFrame f = fin;
  f.scale = d.width; // the store resolve's row length
  const bool wbuf = (f.flags & DS_FF_WBUFFER) != 0;
  GpuPoly* gpw = d.host_polys.data();
  const GpuPoly* gp = gpw;
  const GpuVert* gv = d.host_verts.data();
  // Each polygon's texcoord range for the fragment stage's clamp (row_base / pad_, unused here otherwise).
  for (u32 k = 0; k < npoly; ++k) {
    GpuPoly& p = gpw[k];
    s32 s0 = 0x7FFF, s1 = -0x8000, t0 = 0x7FFF, t1 = -0x8000;
    for (u32 v = 0; v < p.nverts; ++v) {
      const GpuVert& q = gv[p.first_vert + v];
      s0 = std::min(s0, q.s);
      s1 = std::max(s1, q.s);
      t0 = std::min(t0, q.t);
      t1 = std::max(t1, q.t);
    }
    auto pk = [](s32 lo, s32 hi) {
      return static_cast<u32>(std::clamp(lo + 32768, 0, 65535)) |
             (static_cast<u32>(std::clamp(hi + 32768, 0, 65535)) << 16);
    };
    p.row_base = pk(s0, s1);
    p.pad_ = pk(t0, t1);
  }

  // The frame's id codes (see the stencil layout).
  u8 code[64] = {};
  {
    u32 next = 1;
    auto want = [&](u32 id) {
      if (!code[id]) {
        code[id] = static_cast<u8>(next <= 31 ? next++ : (id & 31));
      }
    };
    for (u32 k = 0; k < npoly; ++k) {
      if (gp[k].flags & (DS_PF_TRANSLUCENT | DS_PF_SHADOW)) {
        want((gp[k].attr >> 24) & 0x3F);
      }
    }
  }
  auto code_of = [&](const GpuPoly& p) -> u32 {
    return code[(p.attr >> 24) & 0x3F];
  };
  // A direct frame unless some pixel may carry fog: the rear plane's bit, if it is drawn at all, or a polygon's.
  bool direct = d.direct;
  if (direct && (f.dispcnt & 128u)) {
    direct = !((f.clear_attr & 0x8000u) && ((f.clear_color >> 24) & 0x1F));
    for (u32 k = 0; k < npoly && direct; ++k) {
      direct = !(gp[k].attr & 0x8000u);
    }
    // RG DS: fog that cannot show. A fogged pixel's depth is a fogged layer's (the flag survives only where every layer
    // has it, or the fogged rear plane), so it is no deeper than the deepest fogged vertex: if every density entry the
    // table can be read at up to that depth is 0, fog changes no pixel (density 0 leaves colour and alpha as they are)
    // and the frame goes direct. Mario Kart DS's races fog only the far distance, so the whole Flower Cup line-up took
    // the resolve path for nothing: ~16% more GPU time a frame, and its late frames at 3x (9 December 2026).
    // DS_FOG_INERT=0: off.
    static const bool inert_check = !std::getenv("DS_FOG_INERT") || std::atoi(std::getenv("DS_FOG_INERT")) != 0;
    if (!direct && inert_check) {
      u32 zmax = 0;
      if ((f.clear_attr & 0x8000u) && ((f.clear_color >> 24) & 0x1F)) {
        zmax = f.clear_depth;
      }
      for (u32 k = 0; k < npoly; ++k) {
        if (gp[k].attr & 0x8000u) {
          const GpuVert* v = gv + gp[k].first_vert;
          for (u32 i = 0; i < gp[k].nverts; ++i) {
            zmax = std::max(zmax, static_cast<u32>(std::clamp<s32>(v[i].z, 0, 0xFFFFFF)));
          }
        }
      }
      const GpuPost& ps = d.host_post;
      u32 hi = 32; // the last entry a pixel up to zmax can read (fog_density() in lean_resolve.frag)
      if (zmax < ps.fog_offset) {
        hi = 0;
      } else {
        const u64 z = static_cast<u64>((zmax - ps.fog_offset) >> 2) << (ps.fog_shift & 31u);
        if (z <= 0xFFFFFFFFull) { // the shader's 32-bit shift wraps beyond this: then any entry
          hi = std::min<u32>(static_cast<u32>(z >> 17) + 1, 32);
        }
      }
      bool zero = true;
      for (u32 i = 0; i <= hi && zero; ++i) {
        zero = ps.density[i] == 0;
      }
      direct = zero;
      d.st.fog_inert += zero;
    }
  }
  const bool vfog = d.vfog && !direct && fog_polygons(d, npoly, f);
  if (vfog) {
    direct = true;
    d.st.vfog += 1;
  }
  std::memcpy(d.verts[slot].ptr, d.host_verts.data(), sizeof(GpuVert) * nvert);
  d.dev->flush(d.verts[slot], 0, sizeof(GpuVert) * nvert);
  if (std::getenv("DS_LEAN_LIST") && std::atoi(std::getenv("DS_LEAN_LIST")) != 0) { // id histogram per kind (debug)
    u32 hist[64][4] = {};
    for (u32 k = 0; k < npoly; ++k) {
      const u32 id = (gp[k].attr >> 24) & 0x3F, kind = (gp[k].flags & DS_PF_SHADOW_MASK)   ? 3
                                                       : (gp[k].flags & DS_PF_SHADOW)      ? 2
                                                       : (gp[k].flags & DS_PF_TRANSLUCENT) ? 1
                                                                                           : 0;
      ++hist[id][kind];
    }
    std::fprintf(stderr, "lean ids gen %llu:", (unsigned long long)d.gen);
    for (u32 id = 0; id < 64; ++id) {
      if (hist[id][0] | hist[id][1] | hist[id][2] | hist[id][3]) {
        std::fprintf(stderr, " id%u[o%u t%u s%u m%u]", id, hist[id][0], hist[id][1], hist[id][2], hist[id][3]);
      }
    }
    std::fputc('\n', stderr);
  }

  const double t_rec = now_ms();
  VkCommandBuffer cb = d.cmd[slot];
  a.vkResetCommandBuffer(cb, 0);
  VkCommandBufferBeginInfo bi{};
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (a.vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) {
    return false;
  }
  if (d.timing) {
    a.vkCmdResetQueryPool(cb, d.qpool, 2 * slot, 2);
    a.vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, d.qpool, 2 * slot);
  } // bottom of pipe: after the queue ahead, so the span is this frame's own

  // RG DS: new textures into the atlas (from the arena, already flushed),
  // after earlier frames' reads of it and before this frame's.
  {
    std::vector<VkBufferImageCopy> copies;
    {
      std::lock_guard<std::mutex> lk(d.atlas_m);
      copies.swap(d.atlas_pending);
    }
    if (!copies.empty() || !d.atlas_ready) {
      VkImageMemoryBarrier ib{};
      ib.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      ib.image = d.atlas.img;
      ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      ib.oldLayout = d.atlas_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
      if (!copies.empty()) {
        ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        ib.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        a.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
        a.vkCmdCopyBufferToImage(cb, vk_buf(d.texels), d.atlas.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 static_cast<u32>(copies.size()), copies.data());
        ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      }
      ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      a.vkCmdPipelineBarrier(cb, copies.empty() ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
      d.atlas_ready = true;
    }
  }
  // Clear: the rear plane's colour and alpha; depth; stencil drawn where the rear plane has alpha.
  VkClearValue cv[4]{};
  {
    const u32 c = f.clear_color, ca = (c >> 24) & 0x1F;
    cv[0].color.float32[0] = static_cast<float>(c & 0x3F) / 255.f;
    cv[0].color.float32[1] = static_cast<float>((c >> 8) & 0x3F) / 255.f;
    cv[0].color.float32[2] = static_cast<float>((c >> 16) & 0x3F) / 255.f;
    cv[0].color.float32[3] = ca == 0 ? 0.f : static_cast<float>(std::min(255u, (ca + 1) * 8)) / 255.f;
    const float cz = static_cast<float>(f.clear_depth & 0xFFFFFF);
    cv[1].depthStencil.depth = wbuf ? 1.f / std::max(cz, 1.f) : std::min(1.f, cz / 16777215.f);
    cv[1].depthStencil.stencil = ca ? (S_DRAWN | code[(f.clear_attr >> 24) & 0x3F]) : 0;
    cv[2].color.float32[0] = (f.clear_attr & 0x8000) ? 1.f : 0.f; // the rear plane's fog bit
    if (direct) { // the record itself: alpha as it is, and an undrawn pixel's word is 0
      cv[0].color.float32[3] = static_cast<float>(ca) / 255.f;
      if (!ca) {
        cv[0].color.float32[0] = cv[0].color.float32[1] = cv[0].color.float32[2] = 0.f;
      }
    }
  }
  VkRenderPassBeginInfo rbi{};
  rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rbi.renderPass = direct ? d.rp_d : d.rp;
  rbi.framebuffer = direct ? d.lin[slot].fb : d.fb;
  rbi.renderArea = {{0, 0}, {d.width, d.height}};
  rbi.clearValueCount = direct ? 2 : d.store_out ? 3 : 4;
  rbi.pClearValues = cv;
  a.vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
  a.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d.layout, 0, 1, &d.set[slot], 0, nullptr);
  a.vkCmdPushConstants(cb, d.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GpuFrame),
                       &f);
  u32 draws = 0;
  // DS_LEAN_SKIP (measurement): 1 opaque early runs, 2 opaque cut-out runs,
  // 4 translucent alpha-31 pass, 8 all translucent, 16 shadows and masks.
  static const u32 skip = std::getenv("DS_LEAN_SKIP") ? static_cast<u32>(std::atoi(std::getenv("DS_LEAN_SKIP"))) : 0;
  VkPipeline bound = VK_NULL_HANDLE;
  auto use = [&](VkPipeline p) {
    if (p != bound) {
      a.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
      bound = p;
    }
  };
  // 8 fan triangles at most (10 vertices), but the vertex stage runs for each of them whether the polygon has them or
  // not, so a draw asks for what its polygons need: nearly all of them have 3 or 4 vertices.
  auto fan_vertices = [](u32 nv) -> u32 {
    return nv <= 4 ? 6 : nv <= 6 ? 12 : 24;
  };
  auto draw = [&](u32 first, u32 count) {
    for (u32 k = first, end = first + count; k < end;) {
      const u32 v = fan_vertices(d.nverts[k]);
      u32 j = k + 1;
      while (j < end && fan_vertices(d.nverts[j]) == v) {
        ++j;
      }
      a.vkCmdDraw(cb, v, j - k, 0, k);
      ++draws;
      k = j;
    }
  };
  // A nonempty rear plane sets S_DRAWN on every sample. All stencil
  // operations either preserve or set this bit, so pass A can never pass.
  const bool covered = (cv[1].depthStencil.stencil & S_DRAWN) != 0;
  auto& pipe_set = vfog ? d.pipe_f : direct ? d.pipe_d : d.pipe;

  // Opaque prefix: order is free (a depth test decides), so it is redrawn
  // for the hardware: polygons that cannot fail the alpha test first, front
  // to back with the early depth test, then the cut-out textured ones with
  // the discard. The GpuPoly records themselves are reordered on the way
  // into the slot's buffer (vertices are referenced by index, so nothing
  // else moves).
  const u32 first_ordered = std::min(f.first_ordered, npoly);
  u32 n_early = 0;
  GpuPoly* const out_p = static_cast<GpuPoly*>(d.polys[slot].ptr);
  if (first_ordered) {
    auto nearest =
        [&](const GpuPoly& p) -> s32 { // the polygon's nearest vertex depth (W-buffer: smaller w is nearer too)
      const GpuVert* v = gv + p.first_vert;
      s32 zmin = 0x7FFFFFFF;
      for (u32 k = 0; k < p.nverts; ++k) {
        zmin = std::min(zmin, v[k].z);
      }
      return zmin;
    };
    d.key.clear();
    d.key.reserve(first_ordered);
    // Key: alpha-tested last, then by stencil code (one reference per run; nearly all are code 0), then near to far.
    for (u32 k = 0; k < first_ordered; ++k) {
      const bool at = (gp[k].flags & DS_PF_TEX_ALPHA) != 0, eq = (gp[k].attr & 0x4000u) != 0;
      // The clipped polygons with more vertices apart too, so that they don't split the draws.
      d.key.emplace_back((at ? (s64{1} << 40) : 0) + (eq ? (s64{1} << 38) : 0) + (s64{code_of(gp[k])} << 32) +
                             (s64{fan_vertices(gp[k].nverts) / 12} << 30) + nearest(gp[k]),
                         k);
    }
    std::sort(d.key.begin(), d.key.end());
    for (u32 k = 0; k < first_ordered; ++k) {
      const GpuPoly& p = gp[d.key[k].second];
      out_p[k] = p;
      d.nverts[k] = static_cast<u8>(p.nverts);
      if (!(p.flags & DS_PF_TEX_ALPHA)) {
        ++n_early;
      }
    }
    auto sorted = [&](u32 k) -> const GpuPoly& {
      return gp[d.key[k].second];
    };
    // Full polygon alpha passes a modulated texture's alpha through unchanged.
    // Exclude wireframes and fractional-alpha texture formats. For a binary
    // texture an early run has no holes, and the late test discards every hole.
    auto opaque_modulation = [](const GpuPoly& p) {
      const u32 fmt = (p.texparam >> 26) & 7;
      return (p.attr & 0x1F0030u) == 0x1F0000u && fmt != 1 && fmt != 6;
    };
    for (u32 k = 0; k < first_ordered;) {
      const u32 c = code_of(sorted(k));
      const bool early = k < n_early, eq = (sorted(k).attr & 0x4000u) != 0;
      u32 j = k + 1;
      // Keep the existing order and draw boundaries, including depth ties.
      bool modulate = !(f.flags & DS_FF_DEBUG_FLAT) && opaque_modulation(sorted(k));
      while (j < first_ordered && code_of(sorted(j)) == c && (j < n_early) == early &&
             ((sorted(j).attr & 0x4000u) != 0) == eq) {
        modulate &= opaque_modulation(sorted(j));
        ++j;
      }
      if (!(skip & (early ? 1u : 2u))) {
        const Pipe kind = modulate ? (early ? P_MOD_EARLY : P_MOD_OPAQUE) : (early ? P_OPAQUE_EARLY : P_OPAQUE);
        use(pipe_set[wbuf][eq][kind]);
        a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_DRAWN | c);
        draw(k, j - k);
      }
      k = j;
    }
  }
  // The tail, in list order: runs of polygons that take the same passes.
  for (u32 k = first_ordered; k < npoly; ++k) {
    d.nverts[k] = static_cast<u8>(gp[k].nverts);
  }
  u32 i = first_ordered;
  bool prev_mask = false, any_mask = false;
  while (i < npoly) {
    const GpuPoly& p = gp[i];
    const u32 mode = (p.attr >> 4) & 3, id = (p.attr >> 24) & 0x3F, c = code[id];
    const bool mask = (p.flags & DS_PF_SHADOW_MASK) != 0, shadow = (p.flags & DS_PF_SHADOW) != 0;
    const bool trans = (p.flags & DS_PF_TRANSLUCENT) != 0, dw = (p.attr & (1u << 11)) != 0,
               eq = (p.attr & 0x4000u) != 0;
    VkPipeline* const pipes = pipe_set[wbuf][eq];
    u32 j = i + 1;
    while (j < npoly) {
      const GpuPoly& q = gp[j];
      if (((q.attr >> 4) & 3) != mode || ((q.attr >> 24) & 0x3F) != id || ((q.attr & 0x4000u) != 0) != eq ||
          ((q.flags & (DS_PF_SHADOW_MASK | DS_PF_SHADOW | DS_PF_TRANSLUCENT)) !=
           (p.flags & (DS_PF_SHADOW_MASK | DS_PF_SHADOW | DS_PF_TRANSLUCENT))) ||
          ((q.attr & (1u << 11)) != 0) != dw) {
        break;
      }
      ++j;
    }
    const u32 n = j - i;
    // DS_LEAN_LIST=1: the tail's runs (kind, id, count, depth range) for the frames with shadows, to stderr.
    static const bool list_trace = std::getenv("DS_LEAN_LIST") && std::atoi(std::getenv("DS_LEAN_LIST")) != 0;
    if (list_trace && (mask || shadow)) {
      s32 zlo = 0x7FFFFFFF, zhi = -1;
      for (u32 k = i; k < j; ++k) {
        for (u32 v = 0; v < gp[k].nverts; ++v) {
          const s32 z = gv[gp[k].first_vert + v].z;
          zlo = std::min(zlo, z);
          zhi = std::max(zhi, z);
        }
      }
      std::fprintf(stderr, "lean list gen %llu: %s id %u code %u x%u polys %u..%u z %d..%d attr %08x\n",
                   (unsigned long long)d.gen, mask ? "MASK" : "SHADOW", id, c, n, i, j - 1, zlo, zhi, p.attr);
    }
    if ((skip & 16u) && (mask || shadow)) {
      prev_mask = mask;
      i = j;
      continue;
    }
    if ((skip & 8u) && trans && !mask && !shadow) {
      prev_mask = mask;
      i = j;
      continue;
    }
    if (mask) {
      // A mask polygon after a non-mask one starts a new set: the DS clears the mask stencil (per line; here for the frame).
      static const bool no_clear = std::getenv("DS_LEAN_NOMASKCLEAR") != nullptr; // debug
      if (any_mask && !prev_mask && !no_clear) {
        use(pipes[P_MASK_CLEAR]);
        a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
        a.vkCmdDraw(cb, 3, 1, 0, 0);
        ++draws;
      }
      any_mask = true;
      static const bool mask_fast = !std::getenv("DS_LEAN_MASKFS"); // DS_LEAN_MASKFS=1: always the full stage (debug)
      bool fast = mask_fast;
      for (u32 k = i; k < j && fast; ++k) {
        fast = (gp[k].flags & DS_PF_NO_ATEST) != 0;
      }
      use(pipes[fast ? P_MASK_FAST : P_MASK]);
      a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_MASK);
      draw(i, n);
    } else if (shadow) {
      static const bool no_prep = std::getenv("DS_LEAN_NOPREP") != nullptr; // debug
      if (!no_prep) {
        use(pipes[P_SHADOW_PREP]);
        a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, c);
        draw(i, n);
      }
      // With no possible discard the stencil can reject masked-out fragments
      // before shading. Direct blending needs a dual-source shader instead.
      bool early_shadow = !direct;
      for (u32 k = i; k < j && early_shadow; ++k) {
        early_shadow = (gp[k].flags & DS_PF_NO_ATEST) != 0;
      }
      use(pipes[early_shadow ? P_SHADOW_EARLY : P_SHADOW]);
      a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_T | c);
      draw(i, n);
    } else if (trans) {
      // The run's alpha-31 pixels first, as opaque (depth written, no translucent flag), then the rest.
      // A polygon alpha below 31 caps every pixel's alpha below 31 (modulate
      // and decal alike), so a run of only those has no such pixels to draw.
      // RG DS: a modulated polygon of alpha 31 reaches 31 only through a texel
      // of alpha 31 (a = ((ta + 1) * 32 - 1) >> 5 = ta), so a texture known to
      // have none (DS_PF_TEX_NO31) cannot either; decal keeps the polygon's.
      bool may31 = false;
      for (u32 k = i; k < j && !may31; ++k) {
        if (((gp[k].attr >> 16) & 0x1Fu) != 31u) {
          continue;
        }
        const bool modulated = (gp[k].flags & DS_PF_TEXTURED) && !((gp[k].attr >> 4) & 1u);
        may31 = !modulated || !(gp[k].flags & DS_PF_TEX_NO31);
      }
      if (may31 && !(skip & 4u)) {
        use(pipes[P_TRANS_OPQ]);
        a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_DRAWN | c);
        draw(i, n);
      }
      if (!d.nostencil && !covered) {
        use(pipes[dw ? P_TRANS_A_DW : P_TRANS_A]);
        a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_DRAWN | S_T | c);
        draw(i, n);
      }
      // RG DS: pass B without discard (DS_LEAN_NODISCARD): always (1), or (2) only when no
      // fragment of the run can be discarded: none fails the alpha test (DS_PF_NO_ATEST), and
      // the alpha-31 pixels, drawn opaque above at the same depth, fail pass B's depth test
      // (not under depth-equal, whose test passes at equal depth: those runs keep the discard).
      bool nd = d.nodiscard == 1;
      if (d.nodiscard == 2 && (!may31 || !eq)) {
        nd = true;
        for (u32 k = i; k < j && nd; ++k) {
          nd = (gp[k].flags & DS_PF_NO_ATEST) != 0;
        }
      }
      if (list_trace) { // DS_LEAN_LIST=1: why a translucent run keeps its discard (DS_LEAN_NODISCARD=2)
        u32 atest = 0;
        for (u32 k = i; k < j; ++k) {
          atest += (gp[k].flags & DS_PF_NO_ATEST) == 0;
        }
        std::fprintf(stderr,
                     "lean list gen %llu: TRANS id %u code %u x%u may31 %d eq %d dw %d may_fail_atest %u nd %d\n",
                     (unsigned long long)d.gen, id, c, n, int(may31), int(eq), int(dw), atest, int(nd));
      }
      use(pipes[nd ? (dw ? P_TRANS_B_DW_ND : P_TRANS_B_ND) : (dw ? P_TRANS_B_DW : P_TRANS_B)]);
      a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_DRAWN | S_T | c);
      draw(i, n);
    } else {
      use(pipes[P_OPAQUE]);
      a.vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, S_DRAWN | c);
      draw(i, n);
    }
    prev_mask = mask;
    i = j;
    if (draws > kMaxDraws) {
      break;
    }
  }
  if (npoly > first_ordered) {
    std::memcpy(out_p + first_ordered, gp + first_ordered, sizeof(GpuPoly) * (npoly - first_ordered));
  }
  if (npoly) {
    d.dev->flush(d.polys[slot], 0, sizeof(GpuPoly) * npoly);
  }
  if (!direct) {
    a.vkCmdNextSubpass(cb, VK_SUBPASS_CONTENTS_INLINE);
    a.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d.pipe_resolve);
    a.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d.layout, 1, 1, &d.set_in, 0, nullptr);
    a.vkCmdDraw(cb, 3, 1, 0, 0);
  }
  a.vkCmdEndRenderPass(cb);
  if (direct) {
    VkMemoryBarrier cb_host{};
    cb_host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    cb_host.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    cb_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    a.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                           &cb_host, 0, nullptr, 0, nullptr);
  } else if (d.store_out) {
    VkMemoryBarrier sb{};
    sb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    sb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    sb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    a.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &sb, 0, nullptr,
                           0, nullptr);
  } else {
    // The record to the CPU-readable buffer.
    VkBufferImageCopy rg{};
    rg.bufferRowLength = d.width;
    rg.bufferImageHeight = d.height;
    rg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    rg.imageExtent = {d.width, d.height, 1};
    a.vkCmdCopyImageToBuffer(cb, d.res.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk_buf(d.out[slot]), 1, &rg);
    VkMemoryBarrier mb{};
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    a.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                           nullptr);
  }
  if (d.timing) {
    a.vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, d.qpool, 2 * slot + 1);
  }
  if (a.vkEndCommandBuffer(cb) != VK_SUCCESS) {
    return false;
  }
  const double t_q = now_ms();
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb;
  a.vkResetFences(vk->dev, 1, &d.fence[slot]);
  if (vk->queue2) {
    if (a.vkQueueSubmit(vk->queue2, 1, &si, d.fence[slot]) != VK_SUCCESS) {
      return false; // only this thread submits here
    }
  } else {
    std::lock_guard<std::mutex> lk(d.dev->queue_mutex());
    if (a.vkQueueSubmit(vk->queue, 1, &si, d.fence[slot]) != VK_SUCCESS) {
      return false;
    }
  }
  // DS_LEAN_SYNC=1 (measurement): wait here, so the latency is this frame's GPU time alone, not the queue's.
  static const bool sync = std::getenv("DS_LEAN_SYNC") != nullptr;
  if (sync) {
    const double t0 = now_ms();
    a.vkWaitForFences(vk->dev, 1, &d.fence[slot], VK_TRUE, ~0ull);
    d.sync_ms += now_ms() - t0;
    if (++d.sync_n % 60 == 0) {
      std::fprintf(stderr, "lean sync: %.2f ms a frame, %u draws\n", d.sync_ms / 60, draws);
      d.sync_ms = 0;
    }
  }
  std::lock_guard<std::mutex> lk(d.m);
  d.st.record_ms += t_q - t_rec;
  d.st.queue_ms += now_ms() - t_q;
  d.st.slot_wait_ms += t_prep - t_in;
  d.st.prep_ms += t_rec - t_prep;
  d.st.direct += direct;
  d.slot_direct[slot] = direct;
  d.fence_live[slot] = true;
  d.submit_at[slot] = t_in;
  static const bool early_log = std::getenv("DS_HIRES_DEBUG") != nullptr;
  if (early_log && d.gen < 4) {
    std::fprintf(stderr,
                 "gpu lean: submit %llu (%u polys, %u draws) took %.1f ms (slot wait %.1f, record %.1f, queue %.1f)\n",
                 (unsigned long long)d.gen, npoly, draws, now_ms() - t_in, t_prep - t_in, t_q - t_rec, now_ms() - t_q);
  }
  d.last_draws = draws;
  ++d.gen;
  return true;
}

// Slot `slot` finished (waited or seen signalled): make its record readable.
static void finish_slot(Lean::Impl& d, u32 slot) {
  const Api& a = *d.api;
  static const bool early_log = std::getenv("DS_HIRES_DEBUG") != nullptr;
  static u32 finished = 0;
  if (early_log && finished++ < 4) {
    std::fprintf(stderr, "gpu lean: slot %u done %.1f ms after submit\n", slot, now_ms() - d.submit_at[slot]);
  }
  d.fence_live[slot] = false;
  d.dev->invalidate(d.record(slot), 0, sizeof(u32) * d.width * d.height);
  d.valid[slot] = true;
  if (d.timing) {
    u64 t[2] = {0, 0};
    if (a.vkGetQueryPoolResults(d.vk->dev, d.qpool, 2 * slot, 2, sizeof t, t, sizeof(u64),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS &&
        t[1] > t[0]) {
      d.last_gpu_ns = static_cast<u64>(static_cast<double>(t[1] - t[0]) * d.tick_ns);
      d.st.gpu_ms += static_cast<double>(d.last_gpu_ns) / 1e6;
      ++d.st.timed;
    }
  }
}

static void wait_locked(Lean::Impl& d) {
  if (!d.gen) {
    return;
  }
  const u32 slot = static_cast<u32>((d.gen - 1) % Lean::Impl::kSlots);
  if (!d.fence_live[slot]) {
    return;
  }
  d.api->vkWaitForFences(d.vk->dev, 1, &d.fence[slot], VK_TRUE, ~0ull);
  d.st.lat_ms += now_ms() - d.submit_at[slot];
  ++d.st.lat_n;
  finish_slot(d, slot);
}

void Lean::wait() {
  std::lock_guard<std::mutex> lk(d_->m);
  wait_locked(*d_);
}

void Lean::wait_all() {
  Impl& d = *d_;
  std::lock_guard<std::mutex> lk(d.m);
  for (u32 i = 0; i < Impl::kSlots; ++i) {
    if (d.fence_live[i]) {
      d.api->vkWaitForFences(d.vk->dev, 1, &d.fence[i], VK_TRUE, ~0ull);
      finish_slot(d, i);
    }
  }
  d.tex_flushed = 0;
}

u64 Lean::submitted() const {
  std::lock_guard<std::mutex> lk(d_->m);
  return d_->gen;
}

const u32* Lean::ready(u64 generation) {
  Impl& d = *d_;
  VkFence fence = VK_NULL_HANDLE;
  u32 slot = 0;
  {
    std::lock_guard<std::mutex> lk(d.m);
    if (!generation || generation > d.gen || d.gen - generation >= Impl::kSlots) {
      return nullptr;
    }
    slot = static_cast<u32>((generation - 1) % Impl::kSlots);
    if (!d.fence_live[slot]) {
      return d.valid[slot] ? static_cast<const u32*>(d.record(slot).ptr) : nullptr;
    }
    fence = d.fence[slot];
  }
  // Wait unlocked: the next frame's submit must not queue behind this read.
  // The slot cannot be reused meanwhile (its submit waits on this fence).
  d.api->vkWaitForFences(d.vk->dev, 1, &fence, VK_TRUE, ~0ull);
  std::lock_guard<std::mutex> lk(d.m);
  if (d.gen - generation >= Impl::kSlots) {
    return nullptr;
  }
  if (d.fence_live[slot]) {
    d.st.lat_ms += now_ms() - d.submit_at[slot];
    ++d.st.lat_n;
    finish_slot(d, slot);
  }
  return d.valid[slot] ? static_cast<const u32*>(d.record(slot).ptr) : nullptr;
}

const u32* Lean::newest_ready(bool allow_lag) {
  Impl& d = *d_;
  std::lock_guard<std::mutex> lk(d.m);
  if (!d.gen) {
    return nullptr;
  }
  const Api& a = *d.api;
  const u32 newest = static_cast<u32>((d.gen - 1) % Impl::kSlots);
  if (d.asked_gen != d.gen) {
    d.asked_gen = d.gen;
    d.st.gap_ms += now_ms() - d.submit_at[newest];
    ++d.st.gap_n;
  }
  if (d.fence_live[newest] && a.vkGetFenceStatus(d.vk->dev, d.fence[newest]) == VK_SUCCESS) {
    finish_slot(d, newest);
  }
  if (!d.fence_live[newest]) {
    ++d.st.newest;
    return static_cast<const u32*>(d.record(newest).ptr);
  }
  if (allow_lag && d.gen >= 2) {
    const u32 prev = static_cast<u32>((d.gen - 2) % Impl::kSlots);
    if (d.fence_live[prev] && a.vkGetFenceStatus(d.vk->dev, d.fence[prev]) == VK_SUCCESS) {
      finish_slot(d, prev);
    }
    if (!d.fence_live[prev] && d.valid[prev]) {
      ++d.st.lagged;
      return static_cast<const u32*>(d.record(prev).ptr);
    }
  }
  if (allow_lag) {
    ++d.st.stalled;
  } else {
    ++d.st.nolag;
  }
  wait_locked(d);
  return static_cast<const u32*>(d.record(newest).ptr);
}

} // namespace ds::gpu::vk

#endif // DSPERATE_VULKAN
