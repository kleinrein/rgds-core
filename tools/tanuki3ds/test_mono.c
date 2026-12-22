// Run through test_mono.sh. No worker is present, so any wait is a failure.
#include <assert.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
#define BIT(n) (1u << (n))
#define MASK(n) (BIT(n) - 1)
#define I2F(bits) ((union {u32 i; float f;}){.i = (bits)}.f)
#include "registers.h"
#include "messages.h"

static struct {
    bool on;
    atomic_uint msg_head, msg_tail;
    GWMsg msgs[GW_MSGS];
    GPURegs regs;
    bool hidden[GW_SNAPS];
    u32 snaps[GW_SNAPS], snap_head, pending_draws;
    u64 wait_ns;
} g_w;
static atomic_uint g_worker_sleeping;
static u64 gw_now(void) { return 0; }
static void gw_futex_wake(atomic_uint* addr) { (void)addr; }
static void gw_relax(int* n) { (void)n; assert(false); }
#include "producer.h"
typedef struct GPU GPU;
static void gw_snap_draw(GPU* gpu, GPURegs* regs, bool elements, u32* snap) {
    (void)gpu;
    (void)regs;
    *snap = elements ? 2 : 1;
}
#include "front.h"

enum Scenario {
    MATCH, DISABLED, SAME_EYE, UNKNOWN_LEFT, PRESSURE, SYNC, LIMIT,
    WRONG_RIGHT, BOTTOM, COLOR_CHANGED, DEPTH_CHANGED, SCENARIOS
};

static void clear(u32 target) {
    gw_push(GW_CLEAR, target, target + 240 * 400 * 4, 0, 4, 0, 0, 0, 0);
}

static void test(u32 head, enum Scenario mode) {
    const u32 src = 0x18000080, depth = 0x18300080;
    const u32 left = 0x24000000, right = 0x25000000;
    memset(&eye, 0, sizeof eye);
    g_w.msg_head = g_w.msg_tail = head;
    g_w.on = true;
    eye.enabled = mode != DISABLED;
    gpu_stereo_pair(left, mode == SAME_EYE ? left : right);
    gpu_stereo_left(src, mode == UNKNOWN_LEFT ? left + 1 : left, false, 240, 400);
    clear(src);
    clear(depth);
    gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
    if (mode == MATCH) assert(g_w.msg_head == head);
    if (mode == PRESSURE) eye_cancel();
    if (mode == SYNC) gw_push(GW_SYNC, 0, 0, 0, 0, 0, 0, 0, 0);
    if (mode == LIMIT) {
        for (int i = 0; i < 2048; i++) gw_push(GW_REHASH, 0, 0, 0, 0, 0, 0, 0, 0);
    }
    gw_push(GW_TRANSFER_FB, src, mode == WRONG_RIGHT ? right + 1 : right,
            240, 400, 240, mode == BOTTOM ? 320 : 400, 2, 0);
    clear(mode == COLOR_CHANGED ? src + 4 : src);
    clear(mode == DEPTH_CHANGED ? depth + 4 : depth);
    assert(!eye.held && !eye.stage);
    assert(g_w.msg_head - head == 6u + (mode == SYNC) + (mode == LIMIT) * 2048u);
    GWMsg* cmd = &g_w.msgs[(head + 2) % GW_MSGS];
    assert(cmd->type == GW_CMDS);
    assert(cmd->a[4] == (mode == MATCH ? src : 0));
    assert(cmd->a[5] == (mode == MATCH ? depth : 0));
    u32 transfer = g_w.msgs[(g_w.msg_head - 3) % GW_MSGS].type;
    assert(transfer == (mode == MATCH ? GW_UNUSED_EYE : GW_TRANSFER_FB));
}

static void kart(u32 head, enum Scenario mode) {
    const u32 src = 0x180f8000, left = 0x18000000;
    const u32 offset = 16 * 256 * 2, right = left + 256 * 416 * 2;
    memset(&eye, 0, sizeof eye);
    g_w.msg_head = g_w.msg_tail = head;
    g_w.on = true;
    eye.enabled = mode != DISABLED;
    eye.layout = KART;
    gpu_stereo_pair(left + offset, mode == SAME_EYE ? left + offset : right + offset);
    gpu_stereo_left(src, mode == UNKNOWN_LEFT ? left + offset : left, true, 256, 416);
    gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
    if (mode == MATCH) assert(g_w.msg_head == head);
    if (mode == PRESSURE) eye_cancel();
    if (mode == SYNC) gw_push(GW_SYNC, 0, 0, 0, 0, 0, 0, 0, 0);
    if (mode == LIMIT) {
        for (int i = 0; i < 2048; i++) gw_push(GW_REHASH, 0, 0, 0, 0, 0, 0, 0, 0);
    }
    gw_push(GW_TRANSFER_FB, mode == COLOR_CHANGED ? src + 4 : src,
            mode == WRONG_RIGHT ? right + 4 : right, 256, 416, 256,
            mode == BOTTOM ? 320 : 416, 2, mode == DEPTH_CHANGED ? 4 : 0);
    assert(!eye.held && !eye.stage);
    GWMsg* cmd = &g_w.msgs[head % GW_MSGS];
    assert(cmd->type == GW_CMDS);
    assert(cmd->a[4] == (mode == MATCH ? src : 0));
    assert(g_w.msg_head - head == 1u + (mode != MATCH) + (mode == SYNC) + (mode == LIMIT) * 2048u);
    if (mode != MATCH) assert(g_w.msgs[(g_w.msg_head - 1) % GW_MSGS].type == GW_TRANSFER_FB);
}

// New Super Mario Bros. 2 sends Kart's transfers with its views apart.
static void apart(u32 head, u32 gap, bool allowed) {
    const u32 src = 0x180b8000, left = 0x18000000, offset = 16 * 256 * 2;
    memset(&eye, 0, sizeof eye);
    g_w.msg_head = g_w.msg_tail = head;
    g_w.on = eye.enabled = true;
    eye.layout = KART;
    eye.apart = allowed;
    gpu_stereo_pair(left + offset, left + offset + gap);
    gpu_stereo_left(src, left, true, 256, 416);
    gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
    gw_push(GW_TRANSFER_FB, src, left + gap, 256, 416, 256, 416, 2, 0);
    const bool match = allowed && gap >= 256 * 416 * 2;
    assert(!eye.held && !eye.stage);
    assert(g_w.msgs[head % GW_MSGS].a[4] == (match ? src : 0));
    assert(g_w.msg_head - head == 1u + !match);
}

// Both layouts must leave previously queued commands untouched.
static void copy_only(u32 head, bool stacked, bool mismatch) {
    const u32 source = 0x18200000, left = 0x24000000, right = 0x24100000;
    const u32 width = stacked ? 240 : 256, height = stacked ? 800 : 416;
    memset(&eye, 0, sizeof eye);
    g_w.msg_head = g_w.msg_tail = head;
    g_w.on = eye.enabled = true;
    eye.layout = stacked ? STACKED : AWAKENING;
    gpu_stereo_pair(left, right);
    gpu_stereo_left(source, left, false, width, height);
    if (!stacked) gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
    gw_push(GW_TRANSFER_FB, stacked ? source - 240 * 400 * 4 : source,
            right + mismatch, width, height, 240, 400, 1, stacked ? 0 : 4);
    assert(!eye.held && !eye.stage);
    assert(g_w.msg_head - head == (unsigned)!stacked + mismatch);
    if (stacked) {
        gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
        assert(g_w.msgs[(head + mismatch) % GW_MSGS].a[6] ==
               (mismatch ? 0 : source - 240 * 400 * 4));
        gw_push(GW_TRANSFER, source, 0, 0, 0, 0, 0, 0, 0);
        gpu_stereo_left(source, left, false, width, height);
        // The old test fixture assumed a vertical flip. Pass it through.
        gw_push(GW_TRANSFER_FB, source - 240 * 400 * 4, right, width, height, 240, 400, 1, 4);
        assert(g_w.msg_head - head == 3u + mismatch);
        gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
        assert(!g_w.msgs[(head + mismatch + 3) % GW_MSGS].a[6]);
    } else {
        GWMsg* cmd = &g_w.msgs[head % GW_MSGS];
        assert(cmd->type == GW_CMDS && !cmd->a[4]);
    }
}

static void ridge(u32 head, bool mismatch) {
    const u32 base = 0x18000000, depth = 0x18489c00;
    const u32 src = base + 112 * 256 * 4;
    memset(&eye, 0, sizeof eye);
    g_w.msg_head = g_w.msg_tail = head;
    g_w.on = eye.enabled = true;
    eye.layout = RIDGE;
    gpu_stereo_pair(0x18300000, 0x183fd200);
    gpu_stereo_left(src, 0x18300000, false, 256, 512);
    gw_push(GW_CLEAR, base, base + 256 * 512 * 4, 0, 4, 0, 0, 0, 0);
    clear(depth);
    gw_push(GW_CMDS, 0, 0, 0, 0, 0, 0, 0, 0);
    gw_push(GW_TRANSFER_FB, src, 0x183fd200, 256, 512, 240, 400, 1, 4);
    gw_push(GW_CLEAR, base, base + 256 * 512 * 4, 0, 4, 0, 0, 0, 0);
    clear(depth + mismatch);
    assert(!eye.held && !eye.stage && g_w.msg_head - head == 6);
    assert(g_w.msgs[(head + 2) % GW_MSGS].a[4] == (mismatch ? 0 : base));
    assert(g_w.msgs[(head + 3) % GW_MSGS].type == (mismatch ? GW_TRANSFER_FB : GW_UNUSED_EYE));
}

static void stacked_bounds(void) {
    const u32 color = 0x18119400;
    GPURegs regs = {0};
    regs.fb.colorbuf_loc = color >> 3;
    regs.fb.dim.width = 240;
    regs.fb.dim.height = 799;
    regs.fb.colorbuf_fmt.size = 2;
    regs.raster.view_w = 0x45e000; // 120 as f24
    regs.raster.view_h = 0x469000; // 200 as f24
    regs.raster.view_y = 400;
    regs.raster.scissortest.enable = 3;
    regs.raster.scissortest.y1 = 400;
    regs.raster.scissortest.y2 = 799;
    assert(stacked_right(&regs, color));
    // A skipped indexed draw and a visible draw straddle a ring wrap.
    // Only the latter may write to its snapshot.
    int jump = -1;
    eye.stacked = color;
    g_w.regs = regs;
    g_w.snap_head = UINT32_MAX;
    gw_front_write(NULL, GPUREG(geom.drawelements), 1, UINT32_MAX, &jump);
    assert(g_w.hidden[GW_SNAPS - 1] && !g_w.snaps[GW_SNAPS - 1]);
    gw_front_write(NULL, GPUREG(raster.view_x), 0, UINT32_MAX, &jump);
    gw_front_write(NULL, GPUREG(geom.drawarrays), 1, UINT32_MAX, &jump);
    assert(!g_w.hidden[0] && g_w.snaps[0] == 1);
    assert(g_w.snap_head == 1 && g_w.pending_draws == 2 && jump == -1);
    eye.stacked = 0;
    assert(!stacked_right(&regs, color + 8));
    regs.raster.scissortest.y1 = 399;
    assert(!stacked_right(&regs, color));
    regs.raster.scissortest.y1 = 556;
    assert(stacked_right(&regs, color));
    regs.raster.scissortest.enable = 0;
    assert(!stacked_right(&regs, color));
    regs.raster.scissortest.enable = 3;
    regs.raster.view_y = 0;
    assert(!stacked_right(&regs, color));
    regs.raster.view_y = 400;
    regs.fb.dim.height = 399;
    assert(!stacked_right(&regs, color));
}

int main(void) {
    stacked_bounds();
    const u32 positions[] = {0, GW_MSGS - 1, UINT32_MAX};
    for (int i = 0; i < 3; i++) {
        for (int mismatch = 0; mismatch <= 1; mismatch++) {
            copy_only(positions[i], true, mismatch);
            copy_only(positions[i], false, mismatch);
            ridge(positions[i], mismatch);
        }
    }
    for (int i = 0; i < 3; i++) {
        apart(positions[i], 0xec000, true);
        apart(positions[i], 0x90000, true);
        apart(positions[i], 0x33ffe, true); // overlapping
        apart(positions[i], 0xec000, false); // Kart itself stays strict
    }
    for (int i = 0; i < SCENARIOS; i++) {
        kart(0, i);
        kart(GW_MSGS - 1, i);
        kart(UINT32_MAX, i);
        test(0, i);
        test(GW_MSGS - 3, i);
        test(UINT32_MAX - 3, i);
    }
    printf("%d queue cases passed\n", 6 * SCENARIOS + 30);
}
