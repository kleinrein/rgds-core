// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS: what Automatic 3D resolution (auto_scale.h) reads from the handheld and keeps for the game's next start.
//   RGDS_DS_AUTO=1        on; "log" only writes down what it would do
//   RGDS_DS_AUTO_FILE     the resolution the game settled on: schema=1, halves=<4, 5, 6 or 8>
#pragma once
#include "auto_scale.h"
#include "core/gpu/rgds_sample_plan.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

namespace ds::sdl {

class AutoScaleHost {
public:
  // One 3D scale of the engine for a ladder step.
  static int scale_of(int halves) { return halves == 5 ? int(rgds::kPanelScale) : halves / 2; }

  static bool wanted() {
    const char* e = std::getenv("RGDS_DS_AUTO");
    return e && (!std::strcmp(e, "1") || !std::strcmp(e, "log"));
  }

  // Before the renderer reads RGDS_VK_SCALE: a step of the ladder the power mode allows.
  static void prepare() {
    const char* e = std::getenv("RGDS_VK_SCALE");
    if (!wanted() || !e || std::atoi(e) <= 1) {
      return;
    }
    const int asked = int(rgds::half_units(unsigned(rgds::scale_or_nearest(std::atoi(e)))));
    const int start = std::min(AutoScale::on_ladder(asked), ceiling());
    setenv("RGDS_VK_SCALE", std::to_string(scale_of(start)).c_str(), 1);
  }

  // Battery saver holds the GPU at 600 of its 800 MHz: 2.5x, the RG DS's own panel.
  static int ceiling() {
    long clock = 0;
    if (DIR* d = opendir("/sys/class/devfreq")) {
      while (const dirent* e = readdir(d)) {
        if (std::strstr(e->d_name, "gpu")) {
          clock = number(std::string("/sys/class/devfreq/") + e->d_name + "/max_freq", "");
        }
      }
      closedir(d);
    }
    return clock > 0 && clock <= 600000000 ? 5 : AutoScale::kTop;
  }

  static bool room() { return number("/proc/meminfo", "MemAvailable:") >= 200 * 1024; }

  // The GPU's load since the last call, below 0 without a signal.
  GpuUse::Load load(double now_s, bool losing) {
    GpuUse use;
    for (const int fd : fds_) {
      read(use, fd);
    }
    // Vulkan and GL open the GPU before the first frames. Without counters in the first looks there are none.
    if (fds_.empty() && looks_++ < 10) {
      if (DIR* d = opendir("/proc/self/fdinfo")) {
        while (const dirent* e = readdir(d)) {
          if (e->d_name[0] != '.' && read(use, std::atoi(e->d_name))) {
            fds_.push_back(std::atoi(e->d_name));
          }
        }
        closedir(d);
      }
    }
    const GpuUse::Load load = use.load(use_, now_s - at_, losing);
    use_ = use;
    at_ = now_s;
    return load;
  }

  void look_again() {
    fds_.clear();
    looks_ = 0;
  }

  static int stored() {
    const char* path = std::getenv("RGDS_DS_AUTO_FILE");
    const long halves = path && *path ? number(path, "halves=") : 0;
    return halves && AutoScale::on_ladder(int(halves)) == halves ? int(halves) : 0;
  }

  static void store(const AutoScale& rules) {
    const char* path = std::getenv("RGDS_DS_AUTO_FILE");
    const int halves = path && *path ? rules.learned(stored()) : 0;
    if (!halves || halves == stored()) {
      return;
    }
    const std::string pending = std::string(path) + ".pending";
    std::FILE* f = std::fopen(pending.c_str(), "w");
    if (!f) {
      return;
    }
    const bool written = std::fprintf(f, "schema=1\nhalves=%d\n", halves) > 0;
    if (std::fclose(f) != 0 || !written || std::rename(pending.c_str(), path) != 0) {
      std::remove(pending.c_str());
    }
  }

private:
  static long number(const std::string& path, const char* key) {
    long value = 0;
    if (std::FILE* f = std::fopen(path.c_str(), "r")) {
      char line[256];
      while (!value && std::fgets(line, sizeof line, f)) {
        if (!std::strncmp(line, key, std::strlen(key))) {
          value = std::atol(line + std::strlen(key));
        }
      }
      std::fclose(f);
    }
    return value;
  }

  static bool read(GpuUse& use, int fd) {
    char text[4096];
    std::FILE* f = std::fopen(("/proc/self/fdinfo/" + std::to_string(fd)).c_str(), "r");
    if (!f) {
      return false;
    }
    text[std::fread(text, 1, sizeof text - 1, f)] = 0;
    std::fclose(f);
    return use.add(text);
  }

  std::vector<int> fds_;
  int looks_ = 0;
  GpuUse use_;
  double at_ = 0;
};

} // namespace ds::sdl
