// rgds-run display-recover [--force]: a panel left black by a stuck display controller, put right without a reboot.
//
// When the VOP's IOMMU takes one read fault (an engine handing the panels back, 15 Nov and 7 Dec 2026), the kernel's
// rk_iommu stays stalled and the VOP raises POST_BUF_EMPTY ~155,000 times a second at that port until a reboot: the
// panel stays black while every program believes it draws (healthy: ~120 a second, two panels at 60 Hz). New frames
// and the launcher's own mode set do not clear it. Switching every CRTC off does, at once, so the next mode set
// starts clean (both reproduced on the Plus by pointing Smart0 at an unmapped address, 7 Dec 2026).
//
// Runs where nobody holds the panels: after every game, app or port (launch_impl.hpp), before every launcher start
// (usr/libexec/rgds/session), and from the launcher when its watch sees a storm (it closes its windows first).
#pragma once
#include "common.hpp"

#ifdef __linux__
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include <chrono>
#include <thread>

namespace rgds::run::display {

// The VOP line's count in /proc/interrupts, all CPUs; nullopt without one (not an RK3568, or the Mac).
inline std::optional<unsigned long long> vop_interrupts() {
    auto text = read_file("/proc/interrupts");
    if (!text) {
        return std::nullopt;
    }
    std::istringstream lines(*text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find(".vop") == std::string::npos) {
            continue;
        }
        std::istringstream fields(line);
        std::string field;
        fields >> field; // "30:"
        unsigned long long total = 0;
        while (fields >> field && !field.empty() && std::isdigit(static_cast<unsigned char>(field[0]))) {
            total += std::stoull(field);
        }
        return total;
    }
    return std::nullopt;
}

// Interrupts a second over `ms`; nullopt when there is no VOP line.
inline std::optional<double> vop_rate(int ms = 50) {
    auto before = vop_interrupts();
    if (!before) {
        return std::nullopt;
    }
    auto t0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    auto after = vop_interrupts();
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!after || seconds <= 0) {
        return std::nullopt;
    }
    return double(*after - *before) / seconds;
}

// Far above two 60 Hz panels (~120) and far below a storm (~155,000).
constexpr double STORM_PER_SECOND = 5000;

// As DRM master, every CRTC off (SETCRTC with no framebuffer). False with the reason when it could not.
inline bool switch_off_crtcs(std::string& why) {
#ifdef __linux__
    struct CardRes {
        uint64_t fb_ptr, crtc_ptr, connector_ptr, encoder_ptr;
        uint32_t fbs, crtcs, connectors, encoders, min_w, max_w, min_h, max_h;
    };

    struct ModeCrtc {
        uint64_t connectors_ptr;
        uint32_t connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
        uint8_t mode[68];
    };

    static_assert(sizeof(CardRes) == 64 && sizeof(ModeCrtc) == 104, "DRM uapi layout");
    constexpr unsigned long SET_MASTER = 0x641e, GET_RESOURCES = 0xC04064A0, SET_CRTC = 0xC06864A2;
    int fd = ::open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        why = std::string("/dev/dri/card0: ") + std::strerror(errno);
        return false;
    }
    auto fail = [&](const char* what) {
        why = std::string(what) + ": " + std::strerror(errno);
        ::close(fd);
        return false;
    };
    if (::ioctl(fd, SET_MASTER, 0) != 0) {
        return fail("the panels are held by another program");
    }
    CardRes res{};
    if (::ioctl(fd, GET_RESOURCES, &res) != 0) {
        return fail("GETRESOURCES");
    }
    std::vector<uint32_t> crtcs(res.crtcs);
    CardRes again{};
    again.crtc_ptr = reinterpret_cast<uintptr_t>(crtcs.data());
    again.crtcs = res.crtcs;
    if (!crtcs.empty() && ::ioctl(fd, GET_RESOURCES, &again) != 0) {
        return fail("GETRESOURCES");
    }
    for (uint32_t crtc : crtcs) {
        ModeCrtc off{};
        off.crtc_id = crtc;
        if (::ioctl(fd, SET_CRTC, &off) != 0) {
            return fail("SETCRTC");
        }
    }
    ::close(fd);
    return true;
#else
    why = "no DRM here";
    return false;
#endif
}

// 0: healthy, or put right; 1: storming and not put right. Quiet when there was nothing to do.
inline int recover(bool force) {
    auto rate = vop_rate();
    if (!rate || (!force && *rate < STORM_PER_SECOND)) {
        return 0;
    }
    std::cerr << "display: " << static_cast<long long>(*rate)
              << " VOP interrupts a second (a stuck IOMMU after a read fault): switching the panels off" << std::endl;
    std::string why;
    if (!switch_off_crtcs(why)) {
        std::cerr << "display: could not switch the panels off: " << why << std::endl;
        return 1;
    }
    auto after = vop_rate();
    std::cerr << "display: " << (after ? static_cast<long long>(*after) : -1) << " a second after" << std::endl;
    return after && *after >= STORM_PER_SECOND ? 1 : 0;
}

inline int main(int argc, char** argv) {
    bool force = false;
    for (int i = 2; i < argc; i++) {
        if (std::string(argv[i]) == "--force") {
            force = true;
        } else {
            std::cerr << "usage: rgds-run display-recover [--force]" << std::endl;
            return 2;
        }
    }
    return recover(force);
}

} // namespace rgds::run::display
