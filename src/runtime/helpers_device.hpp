#pragma once
// rgds-run device: runtime/device_services.py's local operations (the ones the launcher runs without the player
// asking for network work). Ported: info, startup-info, clear-cache, storage, usb-on, usb-off, bt-on, bt-off, and
// update-auto's early answers (update_auto below).
// Everything else, and any handheld with NetworkManager (stock firmware), runs device_services.py.
//
// What it publishes (device/status.ini) is what Python publishes, key for key and in the same order: the launcher
// reads the same file either way.
#include "common.hpp"

namespace rgds::run::helpers {

// ---- SHA-256 (file_sharing.Sharing's runtime folder is named after the data folder's digest) -----------------------
inline std::string sha256_hex(const std::string& data) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::string m = data;
    uint64_t bits = uint64_t(data.size()) * 8;
    m += char(0x80);
    while (m.size() % 64 != 56) {
        m += char(0);
    }
    for (int i = 7; i >= 0; i--) {
        m += char((bits >> (i * 8)) & 0xff);
    }
    auto rotr = [](uint32_t x, int n) {
        return (x >> n) | (x << (32 - n));
    };
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++) {
            w[i] = uint32_t(uint8_t(m[off + i * 4])) << 24 | uint32_t(uint8_t(m[off + i * 4 + 1])) << 16 |
                   uint32_t(uint8_t(m[off + i * 4 + 2])) << 8 | uint32_t(uint8_t(m[off + i * 4 + 3]));
        }
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }
    char out[65];
    for (int i = 0; i < 8; i++) {
        std::snprintf(out + i * 8, 9, "%08x", h[i]);
    }
    return std::string(out, 64);
}

namespace device {

// ValueError: its words reach the player (status message).
struct ValueError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline const char* GENERIC = "Request failed. Check the connection or device log and try again.";

inline std::string str_int(long long v) {
    return std::to_string(v);
}

inline std::string flag(bool v) {
    return v ? "1" : "0";
}

// linux_platform.rgds_os, on the tests' root
inline bool os_is_rgds() {
    auto text = read_file(sys("/etc/os-release"));
    if (!text) {
        return false;
    }
    for (auto& line : split_lines(*text)) {
        if (line == "ID=rgds") {
            return true;
        }
    }
    return false;
}

// emulators.core_running
inline bool core_running(const fs::path& data) {
    auto marker = data / "session/core.json";
    if (!is_file(marker)) {
        return false;
    }
    try {
        auto record = read_record(marker);
        if (!record) {
            return false;
        }
        auto start = record->find("start");
        if (!start || !start->is_string() || start->str().empty()) {
            return false;
        }
        return process_identity(long(record->find("pid")->integer())) == start->str();
    } catch (const LaunchError&) {
        throw ValueError("Unreadable core activity record; inspect it before deploying.");
    }
}

struct Statvfs {
    unsigned long long total = 0, free = 0, used = 0;
};

inline Statvfs disk_usage(const fs::path& path) {
    struct statvfs st{};
    if (::statvfs(path.c_str(), &st) != 0) {
        throw_errno(path.string());
    }
    Statvfs u;
    u.total = (unsigned long long)st.f_blocks * st.f_frsize;
    u.free = (unsigned long long)st.f_bavail * st.f_frsize;
    u.used = ((unsigned long long)st.f_blocks - st.f_bfree) * st.f_frsize;
    return u;
}

// ---- wpa_wifi -----------------------------------------------------------------------------------------------------

// wpa_supplicant's printf_encode undone: \xNN, \e, \n, \r, \t, \\ and \" around raw UTF-8 bytes; invalid UTF-8
// becomes U+FFFD as Python's decode("utf-8", "replace") does.
inline std::string utf8_replace(const std::string& bytes) {
    std::string out;
    size_t i = 0;
    while (i < bytes.size()) {
        unsigned char c = static_cast<unsigned char>(bytes[i]);
        int n = c < 0x80                   ? 0
                : (c >= 0xc2 && c <= 0xdf) ? 1
                : (c >= 0xe0 && c <= 0xef) ? 2
                : (c >= 0xf0 && c <= 0xf4) ? 3
                                           : -1;
        bool ok = n >= 0 && i + size_t(n) < bytes.size() + (n == 0 ? 1 : 0);
        if (ok) {
            for (int k = 1; k <= n; k++) {
                if (i + k >= bytes.size() || (static_cast<unsigned char>(bytes[i + k]) >> 6) != 2) {
                    ok = false;
                }
            }
        }
        if (ok && n == 2) {
            unsigned char c1 = static_cast<unsigned char>(bytes[i + 1]);
            if ((c == 0xe0 && c1 < 0xa0) || (c == 0xed && c1 >= 0xa0)) {
                ok = false;
            }
        }
        if (ok && n == 3) {
            unsigned char c1 = static_cast<unsigned char>(bytes[i + 1]);
            if ((c == 0xf0 && c1 < 0x90) || (c == 0xf4 && c1 >= 0x90)) {
                ok = false;
            }
        }
        if (ok) {
            out.append(bytes, i, size_t(n) + 1);
            i += size_t(n) + 1;
        } else {
            out += "\xef\xbf\xbd";
            // Python replaces the longest valid prefix of a broken sequence as one character
            size_t skip = 1;
            if (n > 0) {
                while (skip <= size_t(n) && i + skip < bytes.size() &&
                       (static_cast<unsigned char>(bytes[i + skip]) >> 6) == 2) {
                    skip++;
                }
            }
            i += skip;
        }
    }
    return out;
}

inline std::string wpa_decode(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];
        if (c != '\\') {
            out += c;
            continue;
        }
        if (i + 1 >= text.size()) {
            break; // a trailing backslash: next(chars, "") gives "" and nothing is added
        }
        char escape = text[++i];
        if (escape == 'x') {
            std::string digits = text.substr(i + 1, 2);
            i += digits.size();
            auto hex = [](char h) {
                return std::isxdigit(static_cast<unsigned char>(h));
            };
            if (digits.size() == 2 && hex(digits[0]) && hex(digits[1])) {
                out += char(std::stoi(digits, nullptr, 16));
            } else if (digits.size() == 1 && hex(digits[0])) {
                out += char(std::stoi(digits, nullptr, 16)); // int("a", 16) works too
            } else {
                out += "\\x" + digits;
            }
        } else if (escape == 'e') {
            out += '\x1b';
        } else if (escape == 'n') {
            out += '\n';
        } else if (escape == 'r') {
            out += '\r';
        } else if (escape == 't') {
            out += '\t';
        } else {
            out += escape;
        }
    }
    return utf8_replace(out);
}

inline long long percent(long long dbm) {
    return std::max(0LL, std::min(100LL, 2 * (dbm + 100)));
}

// wpa_wifi.Control: one control connection, a datagram socket pair as in wpa_ctrl.c.
class Control {
    int sock = -1;
    fs::path local;

public:
    Control(const std::string& interface, const fs::path& sockets) {
        static int clients = 0;
        local = sys("/run/rgds") / ("wpa-" + std::to_string(::getpid()) + "-" + std::to_string(clients++));
        ::unlink(local.c_str());
        sock = ::socket(AF_UNIX, SOCK_DGRAM, 0);
        struct sockaddr_un me{}, them{};
        me.sun_family = them.sun_family = AF_UNIX;
        auto peer = (sockets / interface).string();
        bool ok = sock >= 0 && local.string().size() < sizeof me.sun_path && peer.size() < sizeof them.sun_path;
        if (ok) {
            std::strncpy(me.sun_path, local.c_str(), sizeof me.sun_path - 1);
            std::strncpy(them.sun_path, peer.c_str(), sizeof them.sun_path - 1);
            ok = ::bind(sock, (struct sockaddr*)&me, sizeof me) == 0 &&
                 ::connect(sock, (struct sockaddr*)&them, sizeof them) == 0;
        }
        if (!ok) {
            close();
            throw ValueError("Wi-Fi service is not running. Turn Wi-Fi on to retry.");
        }
    }

    ~Control() { close(); }

    void close() {
        if (sock >= 0) {
            ::close(sock);
        }
        sock = -1;
        if (!local.empty()) {
            ::unlink(local.c_str());
        }
    }

    std::string request(const std::string& command, double timeout = 5) {
        if (::send(sock, command.data(), command.size(), 0) < 0) {
            throw ValueError("Wi-Fi service did not answer. Try again.");
        }
        char buffer[16384];
        while (true) {
            // socket.settimeout(timeout) applies to each recv
            struct pollfd p = {sock, POLLIN, 0};
            int r = ::poll(&p, 1, int(timeout * 1000));
            if (r < 0 && errno == EINTR) {
                continue;
            }
            if (r <= 0) {
                throw ValueError("Wi-Fi service did not answer. Try again.");
            }
            auto n = ::recv(sock, buffer, sizeof buffer, 0);
            if (n < 0) {
                throw ValueError("Wi-Fi service did not answer. Try again.");
            }
            auto reply = utf8_replace(std::string(buffer, size_t(n)));
            if (!starts_with(reply, "<")) {
                return reply; // attached connections also get "<level>EVENT" messages
            }
        }
    }
};

// WpaWifi.fields: "key=value" lines, split at the first "=".
inline Fields wpa_fields(const std::string& reply) {
    Fields f;
    for (auto& line : split_lines(reply)) {
        auto at = line.find('=');
        if (at != std::string::npos) {
            f[line.substr(0, at)] = line.substr(at + 1);
        }
    }
    return f;
}

// ---- the services -------------------------------------------------------------------------------------------------

class Services {
public:
    fs::path app, data;
    bool preview;
    fs::path status_file;
    OrderedMap fields;
    bool wpa = false;

    // bluetooth.Bluetooth
    struct BtDevice {
        std::string address, name;
        bool paired = false, connected = false;
        std::optional<std::string> codec;
    };

    std::vector<BtDevice> bt_devices;
    bool bt_radio = true;

    Services(fs::path app_, fs::path data_, bool preview_)
        : app(std::move(app_)), data(std::move(data_)), preview(preview_) {
        status_file = data / "device/status.ini";
        fields = read_ordered(status_file);
        if (!preview && !which("nmcli")) {
            wpa = is_file(sys("/usr/libexec/rgds/net"));
        }
        if (preview) {
            bt_devices = {{"8C:0A:11:22:33:44", "Pro Controller", true, true, std::nullopt},
                          {"AC:C1:22:33:44:55", "Living room speaker", false, false, std::nullopt}};
        }
    }

    void publish(const OrderedFields& values) {
        for (auto& [k, v] : values) {
            fields.set(k, v);
        }
        write_fields(status_file, fields.items, true);
    }

    // Services.run_command for the commands ported here (the USB helper).
    std::string run_command(const std::vector<std::string>& args, const std::string& failure) {
        auto env = current_environment();
        env["LC_ALL"] = "C";
        env["NO_COLOR"] = "1";
        env["PATH"] = "/usr/sbin:/usr/bin:/sbin:/bin";
        env.erase("LD_PRELOAD");
        env.erase("LD_LIBRARY_PATH");
        for (auto it = env.begin(); it != env.end();) {
            it = starts_with(it->first, "RGDS_") ? env.erase(it) : std::next(it);
        }
        Ran ran;
        try {
            ran = run_capture(args, 10, &env);
        } catch (const Timeout&) {
            throw ValueError("Wi-Fi request timed out. Check signal and try again.");
        }
        if (ran.code) {
            throw ValueError(failure);
        }
        return ran.out;
    }

    // -- Wi-Fi --
    std::optional<std::string> network_status() {
        if (preview) {
            bool enabled = fields.get("wifi", "1") != "0";
            publish({{"wifi_supported", "1"},
                     {"wifi", flag(enabled)},
                     {"wifi_radio", flag(enabled)},
                     {"wifi_reason", enabled ? "" : "Turn Wi-Fi on to find networks."},
                     {"connection", enabled ? fields.get("connection", "Preview Wi-Fi") : "Not connected"},
                     {"ip", enabled ? "192.168.1.42" : ""},
                     {"wifi_signal", enabled ? "90" : "-1"},
                     {"wifi_connected", flag(enabled)}});
            return std::string("wlan0");
        }
        if (wpa) {
            return wpa_network_status();
        }
        // no NetworkManager (Services() fell back to Python where there is one) and no wpa_supplicant helper
        publish({{"wifi_supported", "0"},
                 {"wifi", "0"},
                 {"wifi_radio", "0"},
                 {"wifi_reason", "Wi-Fi service is unavailable."},
                 {"interface", ""},
                 {"connection", "Wi-Fi unavailable"},
                 {"ip", ""},
                 {"wifi_signal", "-1"},
                 {"wifi_connected", "0"}});
        return std::nullopt;
    }

    std::optional<std::string> wpa_network_status() {
        static const std::vector<std::string> joining = {"AUTHENTICATING", "ASSOCIATING", "ASSOCIATED",
                                                         "4WAY_HANDSHAKE", "GROUP_HANDSHAKE"};
        static const std::vector<std::string> looking = {"SCANNING", "DISCONNECTED"};
        auto in = [](const std::vector<std::string>& set, const std::string& v) {
            return std::find(set.begin(), set.end(), v) != set.end();
        };
        auto sockets = sys("/run/wpa_supplicant");
        bool radio = !path_exists(sys("/data/rgds/wifi-off"));
        std::optional<std::string> device;
        if (radio && is_dir(sockets)) {
            std::vector<std::string> names;
            if (DIR* d = ::opendir(sockets.c_str())) {
                while (auto* e = ::readdir(d)) {
                    std::string name = e->d_name;
                    if (name == "." || name == ".." || starts_with(name, "p2p")) {
                        continue;
                    }
                    names.push_back(name);
                }
                ::closedir(d);
            }
            std::sort(names.begin(), names.end());
            if (!names.empty()) {
                device = names[0];
            }
        }
        Fields status, signal_fields;
        long long saved = 0;
        if (device) {
            std::unique_ptr<Control> ctrl;
            try {
                ctrl = std::make_unique<Control>(*device, sockets);
            } catch (const ValueError&) {
                device.reset();
            }
            if (ctrl) {
                status = wpa_fields(ctrl->request("STATUS"));
                auto state = get(status, "wpa_state");
                if (state == "COMPLETED") {
                    signal_fields = wpa_fields(ctrl->request("SIGNAL_POLL"));
                }
                if (in(joining, state) || in(looking, state)) {
                    auto lines = split_lines(ctrl->request("LIST_NETWORKS"));
                    for (size_t i = 1; i < lines.size(); i++) {
                        if (lines[i].find("[DISABLED]") == std::string::npos && is_digits(split(lines[i], '\t')[0])) {
                            saved++;
                        }
                    }
                }
            }
        }
        if (!device) {
            publish({{"wifi_supported", "1"},
                     {"wifi", "0"},
                     {"wifi_radio", flag(radio)},
                     {"wifi_reason", !radio ? "Turn Wi-Fi on to find networks."
                                            : "Wi-Fi adapter is not ready. Turn Wi-Fi on to retry."},
                     {"interface", ""},
                     {"connection", "Not connected"},
                     {"ip", ""},
                     {"wifi_signal", "-1"},
                     {"wifi_connected", "0"},
                     {"wifi_joining", ""},
                     {"wifi_looking", "0"}});
            return std::nullopt;
        }
        auto state = get(status, "wpa_state");
        bool connected = state == "COMPLETED";
        bool is_joining = in(joining, state) && saved > 0;
        long long strength = -1;
        if (connected) {
            if (auto rssi = parse_int(get(signal_fields, "RSSI"))) {
                strength = percent(*rssi);
            }
        }
        auto ssid = wpa_decode(get(status, "ssid"));
        publish({{"wifi_supported", "1"},
                 {"wifi", "1"},
                 {"wifi_radio", "1"},
                 {"wifi_reason", ""},
                 {"wifi_signal", str_int(strength)},
                 {"wifi_connected", flag(connected)},
                 {"connection", connected ? ssid : "Not connected"},
                 {"ip", connected ? get(status, "ip_address") : ""},
                 {"interface", *device},
                 {"wifi_joining", is_joining ? (ssid.empty() ? "Wi-Fi" : ssid) : ""},
                 {"wifi_looking", flag(in(looking, state) && saved > 0)}});
        return device;
    }

    // -- file sharing (file_sharing.Sharing's status and stop) --
    std::string usb_address() { return path_exists(sys("/sys/class/net/usb0")) ? "10.55.0.1" : ""; }

    std::string sharing_ip() {
        if (fields.get("wifi_connected") == "1" && !fields.get("ip").empty()) {
            return fields.get("ip");
        }
        return usb_address();
    }

    struct Sharing {
        Services& s;
        fs::path folder, record_path, bundle;
        std::optional<fs::path> compat_login, avahi_service;

        explicit Sharing(Services& services) : s(services) {
            if (host_linux()) {
                folder = sys("/run/rgds-samba") / sha256_hex(resolve(s.data).string()).substr(0, 16);
            } else {
                folder = s.data / "device/sharing";
            }
            record_path = folder / "process.json";
            bundle = s.app / "services/samba";
            bool legacy = false;
            if (auto text = read_text(s.app / "manifest.json")) {
                try {
                    auto manifest = json_parse(*text);
                    if (auto update = manifest.find("service_update")) {
                        if (auto value = update->find("legacy_sharing_details")) {
                            legacy = !(value->is_null() || (value->is_bool() && !value->boolean()) ||
                                       (value->is_int() && value->integer() == 0) ||
                                       (value->is_string() && value->str().empty()) ||
                                       (value->is_array() && value->array().empty()) ||
                                       (value->is_object() && value->object().empty()));
                        }
                    }
                } catch (const std::exception&) {}
            }
            if (legacy) {
                compat_login = s.data / "device/sharing/login.ini";
            }
            if (host_linux()) {
                avahi_service = sys("/etc/avahi/services/rgds-smb.service");
            }
        }

        static std::string boot_id() {
            auto text = read_file(sys("/proc/sys/kernel/random/boot_id"));
            if (!text) {
                throw_errno("/proc/sys/kernel/random/boot_id", ENOENT);
            }
            return strip(*text);
        }

        static std::optional<std::string> process_state(long pid) {
            auto text = read_file(fs::path("/proc") / std::to_string(pid) / "stat");
            if (!text) {
                return std::nullopt;
            }
            auto close = text->rfind(')');
            if (close == std::string::npos) {
                return std::nullopt;
            }
            std::istringstream rest(text->substr(close + 1));
            std::string state;
            if (!(rest >> state)) {
                return std::nullopt;
            }
            return state;
        }

        bool alive(const std::optional<Json>& record) {
            if (!record) {
                return false;
            }
            if (record->string_or("boot", "\x01") != boot_id()) {
                return false;
            }
            long pid = long(record->find("pid")->integer());
            if (process_identity(pid) != record->string_or("start")) {
                return false;
            }
            auto state = process_state(pid);
            if (!state || *state == "Z") {
                return false;
            }
            pid_t group = ::getpgid(pid);
            if (group < 0) {
                if (errno == ESRCH) {
                    return false;
                }
                throw_errno("getpgid");
            }
            return group == pid;
        }

        static bool reachable(const std::string& ip) {
            if (ip.empty()) {
                return false;
            }
            struct addrinfo hints{}, *found = nullptr;
            hints.ai_socktype = SOCK_STREAM;
            if (::getaddrinfo(ip.c_str(), "445", &hints, &found) != 0) {
                return false;
            }
            bool ok = false;
            for (auto* a = found; a && !ok; a = a->ai_next) {
                int fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
                if (fd < 0) {
                    continue;
                }
                ::fcntl(fd, F_SETFL, O_NONBLOCK);
                if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) {
                    ok = true;
                } else if (errno == EINPROGRESS) {
                    struct pollfd p = {fd, POLLOUT, 0};
                    if (::poll(&p, 1, 200) == 1) {
                        int error = 0;
                        socklen_t len = sizeof error;
                        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len);
                        ok = error == 0;
                    }
                }
                ::close(fd);
            }
            ::freeaddrinfo(found);
            return ok;
        }

        bool supported() {
            if (::geteuid() != 0) {
                return false;
            }
            for (auto name :
                 {"smbd", "smbpasswd", "smbclient", "samba-dcerpcd", "rpcd_classic", "rpcd_winreg", "rpcd_lsad"}) {
                if (!is_file(bundle / "bin" / name)) {
                    return false;
                }
            }
            return true;
        }

        void advertise_off() {
            if (!avahi_service) {
                return;
            }
            try {
                if (path_exists(*avahi_service)) {
                    if (::unlink(avahi_service->c_str()) != 0) {
                        return;
                    }
                } else {
                    return;
                }
                if (auto daemon = which("avahi-daemon", std::string("/usr/sbin:/usr/bin:/sbin:/bin"))) {
                    run_capture({*daemon, "--reload"}, 3, nullptr, std::string(), false);
                }
            } catch (const std::exception&) {}
        }

        void stop_locked(const std::optional<Json>& record) {
            advertise_off();
            if (alive(record)) {
                long pid = long(record->find("pid")->integer());
                ::killpg(pid, SIGTERM);
                double deadline = monotonic() + 5;
                while (alive(record)) {
                    if (monotonic() >= deadline) {
                        throw ValueError("File sharing did not stop. Try again.");
                    }
                    sleep_seconds(.05);
                }
            }
            ::unlink(record_path.c_str());
            ::unlink((folder / "login.ini").c_str());
            if (compat_login) {
                ::unlink(compat_login->c_str());
            }
        }

        OrderedFields status(const std::string& ip) {
            make_dirs(folder.parent_path());
            if (::mkdir(folder.c_str(), 0700) != 0 && errno != EEXIST) {
                throw_errno(folder.string());
            }
            if (::chmod(folder.c_str(), 0700) != 0) {
                throw_errno(folder.string());
            }
            FileLock lock(folder / "lock");
            std::optional<Json> record;
            try {
                record = read_record(record_path);
            } catch (const LaunchError& e) {
                throw ValueError(e.what());
            }
            if (alive(record) && record->string_or("ip", "\x01") != ip) {
                stop_locked(record);
                record.reset();
            }
            bool live = alive(record);
            bool on = live && reachable(ip);
            if (!alive(record)) {
                ::unlink((folder / "login.ini").c_str());
                if (compat_login) {
                    ::unlink(compat_login->c_str());
                }
            } else if (on && compat_login) {
                write_fields(*compat_login, read_ordered(folder / "login.ini").items);
                ::chmod(compat_login->c_str(), 0600);
            }
            bool open_mode = false;
            if (on && record) {
                if (auto guest = record->find("guest")) {
                    open_mode = guest->is_bool() && guest->boolean();
                }
            }
            return {{"sharing_supported", flag(supported())},
                    {"sharing", flag(on)},
                    {"sharing_address", on ? "smb://" + ip : ""},
                    {"sharing_mode", on ? (open_mode ? "open" : "password") : ""},
                    {"sharing_name", on && avahi_service ? "RG DS" : ""},
                    {"sharing_login", on ? (folder / "login.ini").string() : ""}};
        }
    };

    void sharing_status() {
        if (preview) {
            bool enabled = fields.get("sharing") == "1" && fields.get("wifi_connected") == "1";
            publish({{"sharing_supported", "1"},
                     {"sharing", flag(enabled)},
                     {"sharing_mode", enabled ? fields.get("sharing_mode", "password") : ""},
                     {"sharing_name", enabled ? "RG DS" : ""},
                     {"sharing_address", enabled ? "smb://" + fields.get("ip") : ""},
                     {"sharing_login", enabled ? path_text(data / "device/sharing/login.ini") : ""}});
            return;
        }
        Sharing sharing(*this);
        auto values = sharing.status(sharing_ip());
        publish(values);
    }

    // -- USB --
    void usb_status() {
        if (preview) {
            bool enabled = fields.get("usb", "1") != "0";
            publish({{"usb_supported", "1"}, {"usb", flag(enabled)}, {"usb_connected", "0"}});
            return;
        }
        bool supported = is_file(sys("/usr/libexec/rgds/usb"));
        bool enabled = supported && !path_exists(sys("/data/rgds/usb-off"));
        bool attached = false;
        for (auto& state : glob_paths(sys("/sys/class/udc").string() + "/*/state")) {
            if (auto text = read_text(state)) {
                attached = attached || strip(*text) == "configured";
            }
        }
        publish(
            {{"usb_supported", flag(supported)}, {"usb", flag(enabled)}, {"usb_connected", flag(enabled && attached)}});
    }

    void usb(bool enabled) {
        if (!preview) {
            run_command({sys("/usr/libexec/rgds/usb").string(), enabled ? "on" : "off"},
                        "Could not change USB data transfer.");
        } else {
            publish({{"usb", flag(enabled)}});
        }
        usb_status();
        sharing_status(); // the cable's address may have been the one sharing was on
        publish({{"state", "ready"}, {"message", enabled ? "USB data transfer on." : "USB data transfer off."}});
    }

    // -- Bluetooth (bluetooth.Bluetooth) --
    static std::string bluetoothctl(const std::vector<std::string>& args, double timeout = 15) {
        std::vector<std::string> argv = {"bluetoothctl"};
        argv.insert(argv.end(), args.begin(), args.end());
        try {
            return utf8_replace(run_capture(argv, timeout + 5).out);
        } catch (const Timeout&) {
            throw OsError(ETIMEDOUT, "bluetoothctl timed out"); // subprocess.TimeoutExpired: the generic message
        }
    }

    static bool bt_address(const std::string& a) {
        if (a.size() != 17) {
            return false;
        }
        for (size_t i = 0; i < 17; i++) {
            if (i % 3 == 2) {
                if (a[i] != ':') {
                    return false;
                }
            } else if (!((a[i] >= '0' && a[i] <= '9') || (a[i] >= 'A' && a[i] <= 'F'))) {
                return false;
            }
        }
        return true;
    }

    static std::string upper(std::string s) {
        for (auto& c : s) {
            c = char(std::toupper(static_cast<unsigned char>(c)));
        }
        return s;
    }

    static std::map<std::string, std::string> codecs() {
        auto ctl = which("bluealsactl");
        if (!ctl) {
            ctl = which("bluealsa-cli");
        }
        if (!ctl) {
            return {};
        }
        auto run = [&](const std::vector<std::string>& args) -> std::string {
            std::vector<std::string> argv = {*ctl};
            argv.insert(argv.end(), args.begin(), args.end());
            try {
                return utf8_replace(run_capture(argv, 5).out);
            } catch (const std::exception&) {
                return "";
            }
        };
        std::map<std::string, std::string> out;
        for (auto& raw : split_lines(run({"list-pcms"}))) {
            auto line = strip(raw);
            // ^/org/bluealsa/hci\d+/dev_([0-9A-Fa-f_]{17})/a2dpsrc/sink$
            const std::string head = "/org/bluealsa/hci";
            if (!starts_with(line, head)) {
                continue;
            }
            size_t i = head.size(), digits = i;
            while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) {
                i++;
            }
            if (i == digits || line.compare(i, 5, "/dev_") != 0) {
                continue;
            }
            i += 5;
            auto address = line.substr(i, 17);
            if (address.size() != 17 || !std::all_of(address.begin(), address.end(),
                                                     [](unsigned char c) { return std::isxdigit(c) || c == '_'; })) {
                continue;
            }
            if (line.substr(i + 17) != "/a2dpsrc/sink") {
                continue;
            }
            for (auto& info : split_lines(run({"info", line}))) {
                if (!starts_with(info, "Selected codec:")) {
                    continue;
                }
                size_t j = 15;
                while (j < info.size() && std::isspace(static_cast<unsigned char>(info[j]))) {
                    j++;
                }
                size_t k = j;
                while (k < info.size() && !std::isspace(static_cast<unsigned char>(info[k])) && info[k] != ':') {
                    k++;
                }
                if (k == j) {
                    continue;
                }
                auto codec = info.substr(j, k - j);
                if (codec == "aptX-HD") {
                    codec = "aptX HD";
                }
                auto key = address;
                std::replace(key.begin(), key.end(), '_', ':');
                out[upper(key)] = codec;
                break;
            }
        }
        return out;
    }

    std::vector<BtDevice> bt_listed() {
        auto names = [&](const std::vector<std::string>& extra) {
            OrderedMap out;
            std::vector<std::string> args = {"devices"};
            args.insert(args.end(), extra.begin(), extra.end());
            for (auto& line : split_lines(bluetoothctl(args))) {
                // line.split(' ', 2)
                std::vector<std::string> parts;
                size_t start = 0;
                for (int n = 0; n < 2; n++) {
                    auto at = line.find(' ', start);
                    if (at == std::string::npos) {
                        break;
                    }
                    parts.push_back(line.substr(start, at - start));
                    start = at + 1;
                }
                parts.push_back(line.substr(start));
                if (parts.size() >= 2 && parts[0] == "Device" && bt_address(upper(parts[1]))) {
                    out.set(upper(parts[1]), parts.size() == 3 ? parts[2] : parts[1]);
                }
            }
            return out;
        };
        auto every = names({}), paired = names({"Paired"}), connected = names({"Connected"});
        std::vector<BtDevice> devices;
        for (auto& [a, n] : every.items) {
            auto alias = upper(n);
            std::replace(alias.begin(), alias.end(), '-', ':');
            if (alias == a) {
                continue; // a bare address: a device that has not told its name yet
            }
            devices.push_back({a, n, paired.has(a), connected.has(a), std::nullopt});
        }
        auto playing = connected.items.empty() ? std::map<std::string, std::string>{} : codecs();
        for (auto& d : devices) {
            if (d.connected && playing.count(d.address)) {
                d.codec = playing[d.address];
            }
        }
        std::stable_sort(devices.begin(), devices.end(), [](const BtDevice& x, const BtDevice& y) {
            auto kx = std::make_tuple(!x.connected, !x.paired, lower(x.name));
            auto ky = std::make_tuple(!y.connected, !y.paired, lower(y.name));
            return kx < ky;
        });
        return devices;
    }

    bool bt_up() {
        if (preview) {
            return bt_radio;
        }
        return is_dir(sys("/sys/class/bluetooth/hci0")) && run_capture({"pidof", "bluetoothd"}).code == 0;
    }

    void bt_status() {
        std::vector<std::string> old;
        for (auto& [k, v] : fields.items) {
            if (starts_with(k, "bt_")) {
                old.push_back(k);
            }
        }
        for (auto& k : old) {
            fields.erase(k);
        }
        if (!preview && !is_file(sys("/usr/libexec/rgds/bt"))) {
            publish({{"bt_supported", "0"}, {"bt", "0"}, {"bt_count", "0"}});
            return;
        }
        bool up = bt_up();
        auto devices = (preview || !up) ? bt_devices : bt_listed();
        if (up || preview) {
            bt_devices = devices;
        }
        for (size_t i = 0; i < devices.size(); i++) {
            auto p = "bt_" + std::to_string(i) + "_";
            fields.set(p + "address", devices[i].address);
            fields.set(p + "name", devices[i].name);
            fields.set(p + "paired", flag(devices[i].paired));
            fields.set(p + "connected", flag(devices[i].connected));
            if (devices[i].codec) {
                fields.set(p + "codec", *devices[i].codec);
            }
        }
        publish({{"bt_supported", "1"}, {"bt", flag(up)}, {"bt_count", std::to_string(devices.size())}});
    }

    void bt_on() {
        publish({{"state", "busy"}, {"message", "Turning Bluetooth on…"}});
        if (preview) {
            bt_radio = true;
        } else {
            Ran ran;
            try {
                ran = run_capture({sys("/usr/libexec/rgds/bt").string(), "on"}, 40);
            } catch (const Timeout&) {
                throw OsError(ETIMEDOUT, "bt on timed out");
            }
            if (ran.code != 0) {
                throw ValueError("Bluetooth could not start. Restart the handheld and try again.");
            }
        }
        bt_status();
        publish({{"state", "ready"}, {"message", ""}});
    }

    void bt_off() {
        publish({{"state", "busy"}, {"message", "Turning Bluetooth off…"}});
        if (preview) {
            bt_radio = false;
        } else {
            try {
                run_capture({sys("/usr/libexec/rgds/bt").string(), "off"}, 30);
            } catch (const Timeout&) {
                throw OsError(ETIMEDOUT, "bt off timed out");
            }
        }
        bt_status();
        publish({{"state", "ready"}, {"message", ""}});
    }

    // -- the previous build (os_update.OsUpdater.previous): None as nullopt --
    std::optional<std::pair<std::string, std::string>> previous_release() {
        auto run_dir = sys("/run/rgds"), boot = sys("/boot");
        auto root = fs::path(path_text(data)).parent_path();
        make_dirs(data / "update"); // Updater.__init__
        std::string running, other;
        fs::path device;
        {
            auto slot = read_text(run_dir / "slot"), disk = read_text(run_dir / "disk");
            if (!slot || !disk) {
                return std::nullopt;
            }
            running = strip(*slot);
            auto d = strip(*disk);
            if ((running != "a" && running != "b") || !starts_with(d, "/dev/")) {
                return std::nullopt;
            }
            other = running == "a" ? "b" : "a";
            device = d + "p" + (other == "a" ? "2" : "3");
        }
        auto conf = read_text(boot / "extlinux/extlinux.conf");
        if (!conf) {
            return std::nullopt;
        }
        bool labelled = false; // re.M ^LABEL x$: a whole line
        for (auto& line : split(*conf, '\n')) {
            labelled = labelled || line == "LABEL " + other;
        }
        if (!labelled || !is_file(boot / other / "Image.lz4")) {
            return std::nullopt;
        }
        auto guard = app / "os/update_guard.py";
        if (!is_file(guard) || is_link(guard)) {
            return std::nullopt; // load_guard's ValueError: info shows none
        }
        auto pending = root / "state/update-pending.json";
        if (path_exists(pending) || is_link(pending)) {
            auto text = read_text(pending);
            if (!text) {
                return std::nullopt;
            }
            try {
                auto record = json_parse(*text);
                if (!record.is_object()) {
                    return std::nullopt;
                }
                if (auto phase = record.find("phase")) {
                    if (phase->is_string() && phase->str() == "staged") {
                        return std::nullopt;
                    }
                }
            } catch (const std::exception&) {
                return std::nullopt;
            }
        }
        auto state = read_ordered(data / "update/status.ini").get("state");
        if (state == "staging" || state == "restarting") {
            return std::nullopt;
        }
        // slot_release: the other root, mounted read-only for the moment it takes
        auto mount = run_dir / ("slot-" + other);
        if (::mkdir(mount.c_str(), 0777) != 0 && errno != EEXIST) {
            return std::nullopt;
        }
        if (run_capture({"mount", "-t", "squashfs", "-o", "ro", device.string(), mount.string()}, -1, nullptr,
                        std::nullopt, false)
                .code) {
            return std::nullopt;
        }
        std::optional<std::pair<std::string, std::string>> release;
        auto active = read_text(mount / "usr/share/rgds/active");
        auto os_release = read_text(mount / "usr/lib/os-release");
        if (active && os_release) {
            std::string version;
            for (auto& line : split_lines(*os_release)) {
                if (starts_with(line, "VERSION=")) {
                    version = line.substr(8);
                    while (!version.empty() && version.front() == '"') {
                        version.erase(version.begin());
                    }
                    while (!version.empty() && version.back() == '"') {
                        version.pop_back();
                    }
                    break;
                }
            }
            release = std::make_pair(strip(*active), version);
        }
        try {
            run_capture({"umount", mount.string()}, -1, nullptr, std::nullopt, false);
        } catch (const std::exception&) {}
        if (!release || release->first.empty() || release->first == app.filename().string()) {
            return std::nullopt;
        }
        return release;
    }

    // -- the operations --
    void info() {
        std::string build = preview ? "Desktop preview" : "Development build";
        if (auto text = read_text(app / "manifest.json")) {
            try {
                auto manifest = json_parse(*text);
                if (!manifest.is_object()) {
                    throw Fallback("manifest is not an object");
                }
                build = "Development build";
                if (auto b = manifest.find("build")) {
                    if (!b->is_string()) {
                        throw Fallback("manifest build is not text");
                    }
                    build = b->str();
                }
            } catch (const std::invalid_argument&) {}
        }
        std::string firmware = "Linux";
        auto os_release = sys("/etc/os-release");
        if (!path_exists(os_release)) {
            if (!preview) {
                throw Fallback("platform.platform()");
            }
        } else {
            auto text = read_text(os_release);
            if (!text) {
                throw Fallback("unreadable os-release");
            }
            for (auto& line : split_lines(*text)) {
                if (starts_with(line, "PRETTY_NAME=")) {
                    firmware = line.substr(line.find('=') + 1);
                    while (!firmware.empty() && firmware.front() == '"') {
                        firmware.erase(firmware.begin());
                    }
                    while (!firmware.empty() && firmware.back() == '"') {
                        firmware.pop_back();
                    }
                    break;
                }
            }
        }
        struct utsname un{};
        ::uname(&un);
        auto usage = disk_usage(path_exists(data) ? data : fs::path(path_text(data)).parent_path());
        auto root = fs::path(path_text(data)).parent_path();
        std::string previous, previous_version;
        if (auto text = read_file(root / "state/previous")) {
            previous = strip(*text);
        }
        if (!preview && os_is_rgds()) {
            previous = "";
            try {
                if (auto release = previous_release()) {
                    previous = release->first;
                    previous_version = release->second;
                }
            } catch (const std::exception&) {}
        }
        publish({{"build", build},
                 {"firmware", preview ? "Simulated handheld" : firmware},
                 {"kernel", preview ? "Preview" : un.release},
                 {"free_gb", fixed1(double(usage.free) / (1024.0 * 1024 * 1024))},
                 {"total_gb", fixed1(double(usage.total) / (1024.0 * 1024 * 1024))},
                 {"previous", previous},
                 {"previous_version", previous_version},
                 {"state", "ready"},
                 {"message", ""}});
        network_status();
        sharing_status();
        usb_status();
        bt_status();
    }

    void startup_info() {
        auto f = read_ordered(data / "boot.ini");
        if (preview) {
            publish({{"boot_installed", "1"},
                     {"boot_mode", "rgds"},
                     {"boot_warning", f.get("warning", "1")},
                     {"state", "ready"},
                     {"message", ""}});
            return;
        }
        publish({{"boot_installed", "1"},
                 {"boot_mode", "rgds"},
                 {"boot_warning", flag(f.get("warning", "0") == "1")},
                 {"state", "ready"},
                 {"message", "Startup is managed by RGDS OS."}});
    }

    void clear_cache() {
        if (core_running(data)) {
            throw ValueError("Return home from your game first.");
        }
        auto folder = data / "cache";
        if (is_link(folder)) {
            throw ValueError("Cache location is invalid.");
        }
        if (path_exists(folder)) {
            std::error_code ec;
            fs::remove_all(folder, ec);
            if (ec) {
                throw OsError(ec.value(), ec.message());
            }
        }
        publish({{"state", "ready"}, {"message", "Temporary game cache cleared. Saves and artwork are kept."}});
    }

    // storage_usage
    static fs::path mount_root(const fs::path& path) {
        auto resolved = resolve(path);
        auto ismount = [](const fs::path& p) {
            struct stat a{}, b{};
            if (::lstat(p.c_str(), &a) != 0 || S_ISLNK(a.st_mode)) {
                return false;
            }
            if (::lstat((p / "..").c_str(), &b) != 0) {
                return false;
            }
            return a.st_dev != b.st_dev || a.st_ino == b.st_ino;
        };
        for (auto folder = resolved;; folder = folder.parent_path()) {
            if (ismount(folder)) {
                return folder;
            }
            if (folder == folder.parent_path()) {
                break;
            }
        }
        return resolved;
    }

    static const std::vector<std::string>& categories() {
        static const std::vector<std::string> c = {"games", "saves", "artwork", "music", "cache", "system", "other"};
        return c;
    }

    static std::string classify(const std::vector<std::string>& parts, const std::vector<std::string>& dr) {
        if (parts.empty()) {
            return "other";
        }
        auto& first = parts[0];
        if (first == "roms" || first == "ports" || first == "apps" || first == "homebrew") {
            return "games";
        }
        if (first == "music") {
            return "music";
        }
        // parts[:n] == of, with Python's slicing (a shorter parts is simply not equal)
        auto prefix = [&](size_t n, const std::vector<std::string>& of) {
            return std::vector<std::string>(parts.begin(), parts.begin() + std::min(n, parts.size())) == of;
        };
        bool inside = !dr.empty() && prefix(dr.size(), dr);
        if (inside) {
            std::string name = parts.size() > dr.size() ? parts[dr.size()] : "";
            if (name == "cache") {
                return "cache";
            }
            if (name == "library") {
                return "artwork";
            }
            if (starts_with(name, "save") || starts_with(name, "state") || starts_with(name, "resume")) {
                return "saves";
            }
            return "system";
        }
        if (!dr.empty() && prefix(dr.size() - 1, std::vector<std::string>(dr.begin(), dr.end() - 1)) && dr.size() > 1) {
            return "system";
        }
        return "other";
    }

    void storage() {
        std::optional<unsigned long long> used;
        if (!preview) {
            try {
                auto usage = disk_usage(mount_root(data));
                used = usage.used;
                publish({{"storage_total", std::to_string(usage.total)}, {"storage_free", std::to_string(usage.free)}});
            } catch (const OsError&) {}
        }
        auto report = [&](const std::map<std::string, unsigned long long>& totals, bool done) {
            auto rest = totals;
            if (used) {
                long long others = 0;
                for (auto& [k, v] : rest) {
                    if (k != "other") {
                        others += (long long)v;
                    }
                }
                rest["other"] = (unsigned long long)std::max((long long)rest["other"], (long long)*used - others);
            }
            OrderedFields values = {{"storage_state", done ? "done" : "scanning"}};
            for (auto& c : categories()) {
                values.emplace_back("storage_" + c, std::to_string(rest.at(c)));
            }
            publish(values);
        };
        publish({{"storage_state", "scanning"}});
        try {
            scan(report);
        } catch (const Cancelled&) {
            publish({{"storage_state", "stopped"}});
        }
    }

    void scan(const std::function<void(const std::map<std::string, unsigned long long>&, bool)>& report) {
        auto resolved = resolve(data);
        auto root = preview ? resolved.parent_path() : mount_root(data);
        std::vector<std::string> dr;
        {
            auto r = path_text(root), d = path_text(resolved);
            if (d == r) {
                dr = {};
            } else if (starts_with(d, r == "/" ? "/" : r + "/")) {
                for (auto& part : split(d.substr(r == "/" ? 1 : r.size() + 1), '/')) {
                    dr.push_back(part);
                }
            }
        }
        std::map<std::string, unsigned long long> totals;
        for (auto& c : categories()) {
            totals[c] = 0;
        }
        struct stat rs{};
        if (::stat(root.c_str(), &rs) != 0) {
            report(totals, true);
            return;
        }
        double last = monotonic();
        std::vector<std::pair<fs::path, std::vector<std::string>>> stack = {{root, {}}};
        while (!stack.empty()) {
            check_cancelled();
            auto [folder, relative] = stack.back();
            stack.pop_back();
            std::vector<std::string> entries;
            DIR* d = ::opendir(folder.c_str());
            if (!d) {
                continue;
            }
            while (auto* e = ::readdir(d)) {
                std::string name = e->d_name;
                if (name != "." && name != "..") {
                    entries.push_back(name);
                }
            }
            ::closedir(d);
            for (auto& name : entries) {
                check_cancelled();
                auto here = relative;
                here.push_back(name);
                auto path = folder / name;
                struct stat st{};
                if (::lstat(path.c_str(), &st) != 0) {
                    continue;
                }
                if (S_ISLNK(st.st_mode)) {
                    continue;
                }
                auto kind = classify(here, dr);
                if (S_ISDIR(st.st_mode) && st.st_dev == rs.st_dev) {
                    stack.emplace_back(path, here);
                }
                unsigned long long blocks = (unsigned long long)st.st_blocks;
                totals[kind] +=
                    blocks ? std::max((unsigned long long)st.st_size, blocks * 512) : (unsigned long long)st.st_size;
                if (monotonic() - last >= 0.25) {
                    report(totals, false);
                    last = monotonic();
                }
            }
        }
        report(totals, true);
    }
};

// ---- update-auto: the launcher's minute check (os_update.OsUpdater.auto) ------------------------------------------
// The launcher starts it every 60 s at Home. Almost always it ends at one of auto()'s early returns (switched off, a
// game running, an update already pending, or checked less than 6 h ago), which Python reached only after ~0.5-1 s
// of imports. Those answers are given here, with nothing written but data/update (Updater.__init__ makes it). Whatever
// would do work or raise (a trial to commit, a check that is due, an unreadable record, another firmware) goes to
// device_services.py before anything is written, so the network, the trial and the error handling stay Python's.
namespace update_auto {

// update_guard.read: {} for a missing file, the object otherwise; anything Python would raise on hands over.
inline Json record(const fs::path& path) {
    if (!path_exists(path)) {
        return Json(Json::Object{});
    }
    auto text = read_file(path);
    if (!text) {
        throw Fallback("unreadable " + path.string());
    }
    try {
        auto value = json_parse(*text);
        if (value.is_object()) {
            return value;
        }
    } catch (const std::exception&) {}
    throw Fallback("invalid " + path.string());
}

inline bool empty(const Json& value) {
    return value.is_object() && value.object().empty();
}

// Python truthiness of a JSON value (config.get('feed'), config.get('keys')).
inline bool truthy(const Json* value) {
    if (!value || value->is_null()) {
        return false;
    }
    if (value->is_bool()) {
        return value->boolean();
    }
    if (value->is_number()) {
        return value->number() != 0;
    }
    if (value->is_string()) {
        return !value->str().empty();
    }
    if (value->is_array()) {
        return !value->array().empty();
    }
    return !value->object().empty();
}

// Updater.load_guard on RG DS OS: the image's update_guard.py, a regular file.
inline void guard(const fs::path& app) {
    auto path = app / "os/update_guard.py";
    std::error_code ec;
    if (!is_file(path) || fs::is_symlink(fs::symlink_status(path, ec))) {
        throw Fallback("no update guard");
    }
}

// OsUpdater.config: the owner's trust file in state/, else the image's. {} when neither exists.
inline Json config(const fs::path& app, const fs::path& root) {
    auto owner = root / "state/update-trust.json";
    auto path = is_file(owner) ? owner : app / "os/update-trust.json";
    auto value = record(path);
    if (empty(value) && !path_exists(path)) {
        return value;
    }
    auto schema = value.find("schema");
    if (!schema || !schema->is_int() || schema->integer() != 1) {
        throw Fallback("update configuration");
    }
    auto feed = value.find("feed");
    if (truthy(feed) && !feed->is_string()) {
        throw Fallback("feed is not text");
    }
    return value;
}

// ota.https_url, for the plain form only (scheme written in lower case, a host, no user, no fragment).
inline void https(const std::string& url) {
    if (url.size() > 4096 || !starts_with(url, "https://") || url.find('#') != std::string::npos) {
        throw Fallback("feed address");
    }
    auto end = url.find_first_of("/?", 8);
    auto netloc = url.substr(8, end == std::string::npos ? std::string::npos : end - 8);
    auto host = netloc.substr(0, netloc.find(':'));
    if (host.empty() || netloc.find_first_of("@[]\\") != std::string::npos) {
        throw Fallback("feed address");
    }
}

// True: OsUpdater.auto would return without doing anything. Throws Fallback for everything else.
inline bool idle(const fs::path& app, const fs::path& data, bool preview, long long now) {
    if (!os_is_rgds()) {
        throw Fallback("update-auto: not RG DS OS");
    }
    const auto root = data.parent_path();
    make_dirs(data / "update");
    // commit_trial: a trial boot to commit, or its pending record, is Python's
    auto trial = sys("/usr/libexec/rgds/trial");
    if (is_file(trial)) {
        Ran ran;
        try {
            ran = run_capture({trial.string(), "status"});
        } catch (const std::exception&) {
            throw Fallback("trial status");
        }
        if (starts_with(strip(ran.out), "trial")) {
            throw Fallback("trial to commit");
        }
        guard(app);
        auto pending = record(root / "state/update-pending.json");
        auto phase = pending.find("phase");
        if (phase && phase->is_string() && phase->str() == "trial") {
            throw Fallback("trial record");
        }
    }
    auto mode = read_fields(data / "experience.ini");
    auto it = mode.find("auto_update");
    if ((it == mode.end() ? std::string("1") : it->second) == "0" || preview) {
        return true;
    }
    auto settings = config(app, root);
    if (!truthy(settings.find("feed"))) {
        return true;
    }
    try {
        if (core_running(data)) {
            return true;
        }
    } catch (const ValueError&) {
        throw Fallback("core record");
    }
    // setup()
    if (!truthy(settings.find("keys"))) {
        throw Fallback("no keys");
    }
    https(settings.find("feed")->str());
    guard(app);
    if (!empty(record(root / "state/update-pending.json"))) {
        return true;
    }
    auto last = record(root / "state/update-auto.json");
    auto checked = last.find("checked");
    if (checked && !checked->is_int()) {
        throw Fallback("checked is not a number");
    }
    long long since = now - (checked ? checked->integer() : 0);
    if (since >= 0 && since < 6 * 3600) {
        return true;
    }
    throw Fallback("check due");
}

} // namespace update_auto

// Which actions are answered here; the rest run device_services.py.
inline bool ported(const std::string& action) {
    static const std::vector<std::string> list = {"info",    "startup-info", "clear-cache", "storage",    "usb-on",
                                                  "usb-off", "bt-on",        "bt-off",      "update-auto"};
    return std::find(list.begin(), list.end(), action) != list.end();
}

inline int main(int argc, char** argv) {
    std::string action;
    std::optional<fs::path> app, data;
    bool preview = false;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&]() -> std::optional<std::string> {
            auto at = arg.find('=');
            if (at != std::string::npos) {
                return arg.substr(at + 1);
            }
            if (i + 1 < argc) {
                return std::string(argv[++i]);
            }
            return std::nullopt;
        };
        if (arg == "--app" || starts_with(arg, "--app=")) {
            auto v = value();
            if (!v) {
                throw Fallback("--app");
            }
            app = *v;
        } else if (arg == "--data" || starts_with(arg, "--data=")) {
            auto v = value();
            if (!v) {
                throw Fallback("--data");
            }
            data = *v;
        } else if (arg == "--preview") {
            preview = true;
        } else if (!starts_with(arg, "-") && action.empty()) {
            action = arg;
        } else {
            throw Fallback("argument " + arg);
        }
    }
    if (!app || !data || !ported(action)) {
        throw Fallback("not ported: " + action);
    }
    // NetworkManager (stock firmware) and a desktop without /etc/os-release outside the preview: Python's ground.
    if (!preview && which("nmcli")) {
        throw Fallback("nmcli");
    }
    if (action == "info" && !preview && !path_exists(sys("/etc/os-release"))) {
        throw Fallback("platform.platform()");
    }

    ::signal(SIGTERM, on_cancel);
    ::signal(SIGINT, on_cancel);
    Services service(*app, *data, preview);
    // decided before anything is published: a Fallback here hands the whole request to Python
    if (action == "update-auto") {
        update_auto::idle(*app, *data, preview, (long long)::time(nullptr));
        if (cancelled_flag()) {
            service.publish({{"state", "cancelled"}, {"message", "Request cancelled."}});
            return 130;
        }
        service.publish({{"state", "ready"}, {"message", ""}});
        return 0;
    }
    auto fail = [&](const std::string& message) {
        try {
            service.publish({{"state", "error"}, {"message", message}});
        } catch (const std::exception& e) {
            std::cerr << "device: " << e.what() << std::endl;
        }
        return 1;
    };
    try {
        if (action == "info") {
            service.info();
        } else if (action == "startup-info") {
            service.startup_info();
        } else if (action == "clear-cache") {
            service.clear_cache();
        } else if (action == "storage") {
            service.storage();
        } else if (action == "usb-on" || action == "usb-off") {
            service.usb(action == "usb-on");
        } else if (action == "bt-on") {
            service.bt_on();
        } else if (action == "bt-off") {
            service.bt_off();
        }
        check_cancelled();
    } catch (const Cancelled&) {
        service.publish({{"state", "cancelled"}, {"message", "Request cancelled."}});
        return 130;
    } catch (const ValueError& error) {
        return fail(error.what());
    } catch (const OsError&) {
        return fail(GENERIC);
    } catch (const Timeout&) {
        return fail(GENERIC);
    }
    return 0;
}

} // namespace device
} // namespace rgds::run::helpers
