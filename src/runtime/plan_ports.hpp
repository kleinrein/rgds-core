#pragma once
// The portmaster engine's launch plans (docs/ARCHITECTURE.md#game-runner): runtime/portmaster.py launch_plan with
// Folders, ensure and the port environment, runtime/portmaster_compat.py's launch-time parts (current, the armhf layer,
// gl4es) and runtime/apps.py's launch_plan for apps. Installing PortMaster or its compatibility files is network work
// done by runtime/portmaster.py, as a child. Included from plan_impl.hpp inside namespace rgds::run, after
// base_environment and the pads.

namespace ports {

// ---- shlex.split (POSIX mode, no comments) -------------------------------------------------------------------------

inline Strings shlex_split(const std::string& s) {
    Strings out;
    std::string token;
    bool have = false;
    size_t i = 0;
    while (i < s.size()) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (have) {
                out.push_back(token);
            }
            token.clear();
            have = false;
            i++;
        } else if (c == '\\') {
            if (i + 1 >= s.size()) {
                throw LaunchError("No escaped character");
            }
            token += s[i + 1];
            have = true;
            i += 2;
        } else if (c == '\'') {
            auto end = s.find('\'', i + 1);
            if (end == std::string::npos) {
                throw LaunchError("No closing quotation");
            }
            token += s.substr(i + 1, end - i - 1);
            have = true;
            i = end + 1;
        } else if (c == '"') {
            i++;
            have = true;
            while (true) {
                if (i >= s.size()) {
                    throw LaunchError("No closing quotation");
                }
                char d = s[i];
                if (d == '"') {
                    i++;
                    break;
                }
                if (d == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) {
                    token += s[i + 1];
                    i += 2;
                } else if (d == '\\' && i + 1 >= s.size()) {
                    throw LaunchError("No closing quotation");
                } else {
                    token += d;
                    i++;
                }
            }
        } else {
            token += c;
            have = true;
            i++;
        }
    }
    if (have) {
        out.push_back(token);
    }
    return out;
}

// ---- portmaster.py: folders and our files --------------------------------------------------------------------------

inline const std::string ENTRY = "PortMaster.sh";
inline const std::string MARK = "# RG DS Core's control.txt";

// portmaster.ROOT: RGDS_PORTMASTER_ROOT, else /data/portmaster on RG DS OS, /mnt/mmc/portmaster on the stock card.
inline fs::path default_root() {
    return rgds_os() ? "/data/portmaster" : "/mnt/mmc/portmaster";
}

inline fs::path root() {
    auto chosen = getenv_opt("RGDS_PORTMASTER_ROOT").value_or("");
    return chosen.empty() ? default_root() : fs::path(path_text(chosen));
}

struct Folders {
    fs::path root, control, ports, home, autoinstall, download, record;

    explicit Folders(const fs::path& chosen = {}) {
        root = chosen.empty() ? ports::root() : fs::path(path_text(chosen));
        control = root / "PortMaster";
        ports = root / "ports";
        home = root / "home";
        autoinstall = root / "autoinstall";
        download = root / ".download";
        record = root / "rgds.ini";
    }
};

inline fs::path files(const fs::path& app) {
    return app / "runtime/portmaster_files";
}

inline fs::path entry_folder(const fs::path& app) {
    return files(app) / "entry";
}

inline bool is_entry(const fs::path& app, const fs::path& rom) {
    return S(resolve(rom)) == S(resolve(entry_folder(app) / ENTRY));
}

inline bool installed(const Folders& f) {
    return is_file(f.control / "harbourmaster") && is_file(f.control / "version");
}

// portmaster.pocket_kit_title: a game launcher the Pocket Native kit writes beside its `pocket-native` folder, `exec
// "$(dirname "$0")/pocket-native/run.sh" <title id>`, with that game's build there: its title id, else empty. Such a
// port needs nothing from PortMaster, and its engine draws on both panels (docs/3DS.md#pocket-native).
inline std::string pocket_kit_title(const fs::path& script) {
    if (py_suffix_lower(script) != ".sh" || size_of(script) > 4096) {
        return "";
    }
    auto text = read_text(script);
    if (!text) {
        return "";
    }
    static const std::regex launcher(R"(pocket-native/run\.sh"?[ \t]+"?([0-9A-Fa-f]{16})\b)");
    std::smatch found;
    if (!std::regex_search(*text, found, launcher)) {
        return "";
    }
    std::string title = found[1].str();
    const auto kit = py_parent(script) / "pocket-native";
    if (!is_file(kit / "run.sh") || !is_file(kit / "games" / title / "title.so")) {
        return "";
    }
    return title;
}

inline std::string version(const Folders& f) {
    auto text = read_text(f.control / "version");
    return text ? strip(*text) : "";
}

inline std::string pad() {
    return rgds_os() ? RGDS_OS_PAD : STOCK_PAD;
}

inline std::string top_connector() {
    return rgds_os() ? "DSI-2" : "DSI-1";
}

// portmaster.panel_size: the top panel's mode, (long side, short side); 640x480 when unknown.
inline std::pair<long long, long long> panel_size(const fs::path& drm = "/sys/class/drm") {
    for (auto name : {"card0-" + top_connector(), "card1-" + top_connector()}) {
        auto text = read_text(drm / name / "modes");
        if (!text) {
            continue;
        }
        std::istringstream words(*text);
        std::string mode;
        if (!(words >> mode)) {
            continue;
        }
        auto parts = split(mode, 'x');
        if (parts.size() < 2) {
            continue;
        }
        auto w = parse_int(parts[0]), h = parse_int(parts[1]);
        if (!w || !h) {
            continue;
        }
        if (0 < *w && *w <= 4096 && 0 < *h && *h <= 4096) {
            return {std::max(*w, *h), std::min(*w, *h)};
        }
    }
    return {640, 480};
}

inline std::string replace_all(std::string text, const std::string& from, const std::string& to) {
    size_t at = 0;
    while ((at = text.find(from, at)) != std::string::npos) {
        text.replace(at, from.size(), to);
        at += to.size();
    }
    return text;
}

inline std::string must_read_text(const fs::path& path) {
    auto content = read_file(path);
    if (!content) {
        throw_errno(S(path));
    }
    if (!valid_utf8(*content)) {
        throw LaunchError("'utf-8' codec can't decode " + S(path));
    }
    return *content;
}

// portmaster.overlay: our files, rendered, in the order Python writes them.
inline std::vector<std::pair<std::string, std::string>> overlay(const fs::path& app, const Folders& f) {
    auto [width, height] = panel_size();
    auto control = must_read_text(files(app) / "control.txt");
    auto directory = S(f.root);
    while (!directory.empty() && directory[0] == '/') {
        directory.erase(0, 1);
    }
    for (auto& [key, value] : std::vector<std::pair<std::string, std::string>>{{"@CONTROL@", S(f.control)},
                                                                               {"@DIRECTORY@", directory},
                                                                               {"@PAD@", pad()},
                                                                               {"@DEVICE@", split(pad(), ',')[0]},
                                                                               {"@WIDTH@", std::to_string(width)},
                                                                               {"@HEIGHT@", std::to_string(height)}}) {
        control = replace_all(control, key, value);
    }
    auto mod = must_read_text(files(app) / "mod_Buildroot.txt");
    return {{"control.txt", control},
            {"mod_Buildroot.txt", mod},
            {"mod_RG DS OS.txt", mod},
            {"libgl_RG DS OS.txt", must_read_text(files(app) / "libgl_rgds_os.txt")},
            {"gamecontrollerdb.rgds.txt", pad() + "\n"}};
}

inline void replace_text(const fs::path& path, const std::string& text) {
    write_then_replace(with_name(path, py_name(path) + ".rgds-pending"), path, text);
}

// portmaster.ensure: our files back in PortMaster's folder if an update replaced them. True when it wrote.
inline bool ensure(const fs::path& app, const Folders& f) {
    if (!installed(f)) {
        throw LaunchError("PortMaster is not installed.");
    }
    for (auto& folder : {f.ports, f.home, f.autoinstall}) {
        make_dirs(folder);
    }
    bool wrote = false;
    for (auto& [name, text] : overlay(app, f)) {
        auto path = f.control / name;
        std::optional<std::string> current;
        if (auto bytes = read_file(path)) {
            if (!valid_utf8(*bytes)) {
                throw LaunchError("'utf-8' codec can't decode " + S(path));
            }
            current = *bytes;
        }
        if (current == text) {
            continue;
        }
        // A PortMaster install or update put upstream's own back: keep it for reference.
        if (name == "control.txt" && current && current->find(MARK) == std::string::npos) {
            replace_text(f.control / "control.upstream.txt", *current);
        }
        replace_text(path, text);
        wrote = true;
    }
    auto record = read_fields(f.record);
    if (wrote || get(record, "version", "\x01") != version(f)) {
        write_fields(f.record, OrderedFields{{"schema", "1"},
                                             {"version", version(f)},
                                             {"applied", std::to_string((long long)wall_time())}});
    }
    return wrote;
}

// portmaster.hm_environment: what harbourmaster and the port scripts need to find our folders.
inline void hm_environment(Env& env, const Folders& f) {
    env["XDG_DATA_HOME"] = S(f.root);
    env["HOME"] = S(f.home);
    env["HM_TOOLS_DIR"] = S(f.root);
    env["HM_PORTS_DIR"] = S(f.ports);
    env["HM_SCRIPTS_DIR"] = S(f.ports);
    env["PYTHONDONTWRITEBYTECODE"] = "1";
}

// ---- portmaster_compat.py's launch-time parts --------------------------------------------------------------------

namespace compat {

inline fs::path folder(const fs::path& root) {
    return root / "rgds";
}

inline std::vector<fs::path> manifests(const fs::path& app) {
    auto base = files(app);
    std::vector<fs::path> names =
        rgds_os() ? std::vector<fs::path>{base / "compat-rgds-os.json", base / "compat-rgds-os-armhf.json"}
                  : std::vector<fs::path>{base / "compat.json", base / "compat-armhf.json"};
    std::vector<fs::path> found;
    for (auto& p : names) {
        if (is_file(p)) {
            found.push_back(p);
        }
    }
    return found;
}

inline std::string manifest_hash(const fs::path& app) {
    Sha256 digest;
    for (auto& item : manifests(app)) {
        auto bytes = read_file(item);
        if (!bytes) {
            throw_errno(S(item));
        }
        digest.update(bytes->data(), bytes->size());
    }
    return digest.hexdigest().substr(0, 16);
}

// portmaster_compat.current: the compat folder matches the manifests.
inline bool current(const fs::path& app, const fs::path& root) {
    auto record = read_fields(folder(root) / "compat.ini");
    return get(record, "manifest", "\x01") == manifest_hash(app) && is_dir(folder(root) / "bin");
}

// portmaster.compat: an install or update of the compatibility files (network work, in runtime/portmaster.py). Ports
// still start when it fails, some of them without what they need.
inline void install(const fs::path& app, const fs::path& status) {
    auto env = current_environment();
    env["RGDS_PORT_STATUS"] = S(status);
    SpawnOptions options;
    options.env = &env;
    try {
        Child::spawn({"python3", "-B", S(app / "runtime/portmaster.py"), "compat", "--app", S(app)}, options).wait();
    } catch (const OsError& error) {
        std::cerr << "PortMaster compat: " << error.what() << std::endl;
    }
}

inline const std::string ARMHF_INTERP = "/lib/ld-linux-armhf.so.3";
inline const std::string ARMHF_LOADER = "/tmp/rgds-ld-armhf.so.3";

inline uint32_t u32(const unsigned char* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

inline uint16_t u16(const unsigned char* p) {
    return uint16_t(p[0] | p[1] << 8);
}

inline uint64_t u64(const unsigned char* p) {
    return uint64_t(u32(p)) | uint64_t(u32(p + 4)) << 32;
}

// portmaster_compat.patch_interp: a 32-bit ARM program's PT_INTERP pointed at our loader. True when it changed.
inline bool patch_interp(const fs::path& path, const std::string& replacement = ARMHF_LOADER) {
    int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    auto at = [&](off_t offset, size_t n) {
        std::string buffer(n, '\0');
        auto got = ::pread(fd, buffer.data(), n, offset);
        buffer.resize(got > 0 ? size_t(got) : 0);
        return buffer;
    };
    bool changed = false;
    auto head = at(0, 52);
    auto h = reinterpret_cast<const unsigned char*>(head.data());
    if (head.size() == 52 &&
        head.compare(0, 4,
                     "\x7f"
                     "ELF") == 0 &&
        h[4] == 1 && h[5] == 1 && u16(h + 18) == 40) {
        uint32_t phoff = u32(h + 28);
        uint16_t phentsize = u16(h + 42), phnum = u16(h + 44);
        for (uint16_t i = 0; i < phnum; i++) {
            auto entry = at(off_t(phoff) + off_t(i) * phentsize, 20);
            if (entry.size() < 20) {
                break;
            }
            auto e = reinterpret_cast<const unsigned char*>(entry.data());
            if (u32(e) != 3) {
                continue; // PT_INTERP
            }
            uint32_t offset = u32(e + 4), filesz = u32(e + 16);
            auto current = at(offset, filesz);
            while (!current.empty() && current.back() == '\0') {
                current.pop_back();
            }
            if (current == replacement || current != ARMHF_INTERP || replacement.size() >= filesz) {
                break;
            }
            std::string fresh = replacement + std::string(filesz - replacement.size(), '\0');
            changed = ::pwrite(fd, fresh.data(), fresh.size(), offset) == ssize_t(fresh.size());
            break;
        }
    }
    ::close(fd);
    return changed;
}

// Path.rglob('*') files, not following links (Python 3.13+), regular files only.
inline std::vector<fs::path> plain_files(const fs::path& top) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(top, fs::directory_options::skip_permission_denied, ec), end; it != end;
         it.increment(ec)) {
        if (ec) {
            break;
        }
        if (it->is_symlink(ec)) {
            continue;
        }
        if (it->is_regular_file(ec)) {
            out.push_back(it->path());
        }
    }
    return out;
}

// portmaster_compat.prepare_armhf: before an armhf-only port starts, the loader in /tmp and the port's programs
// pointed at it. Raises OsError (the caller prints it and starts the port anyway).
inline int prepare_armhf(const fs::path& root, const fs::path& port_folder) {
    auto source = folder(root) / "armhf/ld-linux-armhf.so.3";
    if (!is_file(source)) {
        return 0;
    }
    auto bytes = read_file(source);
    if (!bytes) {
        throw_errno(S(source));
    }
    fs::path loader(ARMHF_LOADER);
    auto present = read_file(loader);
    if (!is_file(loader) || !present || *present != *bytes) {
        auto pending = with_name(loader, py_name(loader) + ".pending");
        {
            std::ofstream out(pending, std::ios::binary | std::ios::trunc);
            if (!out) {
                throw_errno(S(pending));
            }
            out << *bytes;
            if (!out) {
                throw_errno(S(pending));
            }
        }
        ::chmod(pending.c_str(), 0755);
        replace_file(pending, loader);
    }
    int changed = 0;
    for (auto& path : plain_files(port_folder)) {
        if (size_of(path) > 1024) {
            changed += patch_interp(path);
        }
    }
    return changed;
}

// portmaster_compat.armhf_environment: an armhf port's GL is the layer's 32-bit Mesa.
inline void armhf_environment(Env& env, const fs::path& root) {
    auto base = folder(root) / "armhf";
    if (!is_file(base / "dri/panfrost_dri.so")) {
        return;
    }
    for (auto key : {"LIBGL_DRIVERS_PATH", "GBM_DRIVERS_PATH"}) {
        Strings parts;
        for (auto& p : Strings{S(base / "dri"), env_get(env, key), "/usr/lib/dri"}) {
            if (!p.empty()) {
                parts.push_back(p);
            }
        }
        env[key] = join(parts, ":");
    }
    env["__EGL_VENDOR_LIBRARY_DIRS"] = S(base / "glvnd");
}

// portmaster_compat.elf_needs: a 64-bit ARM ELF naming one of names as DT_NEEDED.
inline bool elf_needs(const fs::path& path, const std::set<std::string>& names) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    size_t size = size_t(st.st_size);
    void* map = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (map == MAP_FAILED) {
        return false;
    }
    auto d = static_cast<const unsigned char*>(map);
    bool found = false;
    auto in = [&](uint64_t offset, uint64_t n) {
        return offset <= size && n <= size - offset;
    };
    do {
        if (size < 64 ||
            std::memcmp(d,
                        "\x7f"
                        "ELF",
                        4) != 0 ||
            d[4] != 2 || d[5] != 1 || u16(d + 18) != 183) {
            break;
        }
        uint64_t phoff = u64(d + 32);
        uint16_t phentsize = u16(d + 54), phnum = u16(d + 56);
        std::vector<std::tuple<uint64_t, uint64_t, uint64_t>> loads;
        std::optional<std::pair<uint64_t, uint64_t>> dynamic;
        bool bad = false;
        for (uint16_t i = 0; i < phnum; i++) {
            uint64_t at = phoff + uint64_t(i) * phentsize;
            if (!in(at, 40)) {
                bad = true;
                break;
            }
            uint32_t kind = u32(d + at);
            uint64_t offset = u64(d + at + 8), vaddr = u64(d + at + 16), filesz = u64(d + at + 32);
            if (kind == 1) {
                loads.emplace_back(vaddr, offset, filesz);
            } else if (kind == 2) {
                dynamic = std::make_pair(offset, filesz);
            }
        }
        if (bad || !dynamic) {
            break;
        }
        std::vector<std::pair<int64_t, uint64_t>> entries;
        for (uint64_t i = 0; i < dynamic->second / 16; i++) {
            uint64_t at = dynamic->first + i * 16;
            if (!in(at, 16)) {
                bad = true;
                break;
            }
            entries.emplace_back(int64_t(u64(d + at)), u64(d + at + 8));
        }
        if (bad) {
            break;
        }
        std::optional<uint64_t> strtab;
        for (auto& [tag, value] : entries) {
            if (tag == 5) {
                strtab = value;
                break;
            }
        }
        std::optional<uint64_t> base;
        if (strtab) {
            for (auto& [va, offset, filesz] : loads) {
                if (va <= *strtab && *strtab < va + filesz) {
                    base = offset + *strtab - va;
                    break;
                }
            }
        }
        if (!base) {
            break;
        }
        for (auto& [tag, value] : entries) {
            if (tag == 0) {
                break;
            }
            if (tag != 1) {
                continue;
            }
            uint64_t start = *base + value;
            if (start > size) {
                continue;
            }
            auto end = static_cast<const unsigned char*>(std::memchr(d + start, 0, size - start));
            // Python's data.find(b'\0') == -1 slices to the second-to-last byte; such a name never matches.
            if (!end) {
                continue;
            }
            if (names.count(std::string(reinterpret_cast<const char*>(d + start), size_t(end - (d + start))))) {
                found = true;
                break;
            }
        }
    } while (false);
    ::munmap(map, size);
    return found;
}

// portmaster_compat.gl_port: a port that needs desktop GL from the system and does not bring gl4es.
inline bool gl_port(const fs::path& port_folder, const Json& attr) {
    std::string runtime;
    if (auto r = attr.find("runtime"); r && r->is_array()) {
        Strings parts;
        for (auto& v : r->array()) {
            if (v.is_string()) {
                parts.push_back(v.str());
            }
        }
        runtime = join(parts, " ");
    }
    if (runtime.find("weston") != std::string::npos) {
        return false;
    }
    if (runtime.find("renpy") != std::string::npos) {
        return true;
    }
    auto list = plain_files(port_folder);
    for (auto& path : list) {
        if (py_name(path) == "libGL.so.1") {
            return false;
        }
    }
    static const std::regex binary(R"((\.so(\.[0-9.]+)?$|\.aarch64$|^[^.]+$))");
    static const std::set<std::string> GL_NAMES = {"libGL.so.1", "libOpenGL.so.0", "libGLX.so.0"};
    for (auto& path : list) {
        if (std::regex_search(py_name(path), binary) && size_of(path) > 1024 && elf_needs(path, GL_NAMES)) {
            return true;
        }
    }
    return false;
}

// portmaster_compat.gl_environment: gl4es after a GL port's other libraries, and its usual settings.
inline void gl_environment(Env& env, const fs::path& root) {
    auto gl4es = folder(root) / "gl4es";
    if (!is_file(gl4es / "libGL.so.1")) {
        return;
    }
    {
        Strings parts;
        for (auto& p : Strings{env_get(env, "LD_LIBRARY_PATH"), S(gl4es)}) {
            if (!p.empty()) {
                parts.push_back(p);
            }
        }
        env["LD_LIBRARY_PATH"] = join(parts, ":");
    }
    auto attrs = gl4es / "librgds-gl-attrs.so";
    if (is_file(attrs)) {
        Strings parts;
        for (auto& p : Strings{S(attrs), env_get(env, "LD_PRELOAD")}) {
            if (!p.empty()) {
                parts.push_back(p);
            }
        }
        env["LD_PRELOAD"] = join(parts, ":");
    }
    if (!env_has(env, "LIBGL_ES")) {
        env["LIBGL_ES"] = "2";
    }
    if (!env_has(env, "LIBGL_GL")) {
        env["LIBGL_GL"] = "21";
    }
}

// portmaster_compat.environment: our GNU tools first, our libraries (64-bit, then 32-bit) last.
inline void environment(Env& env, const fs::path& root) {
    auto base = folder(root);
    if (is_dir(base / "bin")) {
        env["PATH"] = S(base / "bin") + ":" + env_get(env, "PATH", "/usr/bin:/bin");
    }
    Strings libraries;
    for (auto name : {"lib", "armhf/lib"}) {
        if (is_dir(base / name)) {
            libraries.push_back(S(base / name));
        }
    }
    if (!libraries.empty()) {
        Strings parts;
        auto current = env_get(env, "LD_LIBRARY_PATH");
        if (!current.empty()) {
            parts.push_back(current);
        }
        for (auto& l : libraries) {
            parts.push_back(l);
        }
        env["LD_LIBRARY_PATH"] = join(parts, ":");
    }
}

} // namespace compat

// portmaster.port_environment: the session's display and sound, our folders, no engine hooks.
inline void port_environment(Env& env, const fs::path& app, const Folders& f) {
    hm_environment(env, f);
    env["SDL_VIDEODRIVER"] = "wayland";
    env["SDL_AUDIODRIVER"] = "alsa";
    env["SDL_VIDEO_WAYLAND_WMCLASS"] = "org.rgds.top";
    env["SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"] = "1";
    env["PM_CUR_TTY"] = "/dev/null";
    env["RGDS_APP"] = S(app);
    if (rgds_os()) {
        // No compositor: the port draws on KMS, in the top panel's DRM lease (port_runner.PanelLeases).
        env["SDL_VIDEODRIVER"] = "kmsdrm";
        for (auto key : {"SDL_VIDEO_WAYLAND_WMCLASS", "WAYLAND_DISPLAY", "SDL_KMSDRM_FIRST"}) {
            env.erase(key);
        }
    }
    compat::environment(env, f.root);
}

// portmaster.port_folder: a port's own folder, named by its script's "# PORTMASTER: name.zip, ..." line.
inline std::optional<fs::path> port_folder(const fs::path& script, const Folders& f) {
    std::ifstream in(script, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    for (int n = 0; n < 3; n++) {
        std::string line;
        if (!std::getline(in, line)) {
            break;
        }
        if (!starts_with(line, "# PORTMASTER:")) {
            continue;
        }
        auto name = strip(split(line.substr(line.find(':') + 1), ',')[0]);
        auto folder = f.ports / py_stem(name);
        if (ends_with(name, ".zip") && name.find('/') == std::string::npos && is_dir(folder)) {
            return folder;
        }
    }
    return std::nullopt;
}

// portmaster.port_json: the port.json harbourmaster keeps; {} when missing or unreadable.
inline Json port_json(const fs::path& folder) {
    auto text = read_file(folder / "port.json");
    if (!text) {
        return Json::Object{};
    }
    try {
        auto value = json_parse(*text);
        return value.is_object() ? value : Json(Json::Object{});
    } catch (const std::exception&) {
        return Json::Object{};
    }
}

inline Json port_attr(const fs::path& folder) {
    auto j = port_json(folder);
    auto attr = j.find("attr");
    // (port_json(folder).get('attr') or {}): a falsy attr is {}
    if (!attr || attr->is_null() || (attr->is_object() && attr->object().empty())) {
        return Json::Object{};
    }
    return *attr;
}

inline bool contains_string(const Json& list, const std::string& s) {
    if (list.is_array()) {
        for (auto& v : list.array()) {
            if (v.is_string() && v.str() == s) {
                return true;
            }
        }
        return false;
    }
    if (list.is_string()) {
        return list.str().find(s) != std::string::npos; // `in` on a string
    }
    if (list.is_object()) {
        return list.find(s) != nullptr;
    }
    return false;
}

// portmaster.armhf_only: port.json's arch lists armhf and not aarch64.
inline bool armhf_only(const fs::path& folder) {
    auto attr = port_attr(folder);
    const Json* arch = attr.is_object() ? attr.find("arch") : nullptr;
    Json list = arch ? *arch : Json(Json::Array{});
    return contains_string(list, "armhf") && !contains_string(list, "aarch64");
}

// ---- apps.py -----------------------------------------------------------------------------------------------------

namespace apps {

inline const std::string MANIFEST = "app.ini";

inline bool is_app(const fs::path& rom) {
    return py_name(rom) == MANIFEST;
}

// apps.manifest: app.ini with its defaults filled in; {} when the folder has none.
inline Fields manifest(const fs::path& folder) {
    auto raw = read_fields(folder / MANIFEST);
    if (raw.empty()) {
        return {};
    }
    Fields fields;
    for (auto& [key, value] : raw) {
        auto k = strip(key);
        while (starts_with(k, "\xef\xbb\xbf")) {
            k = k.substr(3);
        }
        fields[strip(k)] = strip(value);
    }
    fields.emplace("name", py_name(folder));
    fields.emplace("arch", "aarch64");
    fields.emplace("gl", "");
    fields["id"] = py_name(folder);
    return fields;
}

inline std::vector<long long> version_of(const std::string& text) {
    std::vector<long long> parts;
    static const std::regex digits("\\d+");
    for (auto it = std::sregex_iterator(text.begin(), text.end(), digits);
         it != std::sregex_iterator() && parts.size() < 3; ++it) {
        parts.push_back(std::stoll(it->str()));
    }
    return parts;
}

inline std::string core_version(const fs::path& app) {
    auto text = read_text(app / "VERSION");
    return text ? strip(*text) : "";
}

// apps._inside: folder/relative when it stays inside folder.
inline std::optional<fs::path> inside(const fs::path& folder, const std::string& relative) {
    if (!relative.empty() && relative[0] == '/') {
        return std::nullopt;
    }
    Strings parts;
    for (auto& part : split(relative, '/')) {
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == "..") {
            return std::nullopt;
        }
        parts.push_back(part);
    }
    if (parts.empty()) {
        return std::nullopt;
    }
    return fs::path(S(folder)) / join(parts, "/");
}

// apps.blockers: what stops this app from starting here.
inline Strings blockers(const fs::path& folder, const fs::path& app) {
    if (!is_file(folder / MANIFEST)) {
        return {"There is no app.ini in " + S(folder) + "."};
    }
    auto fields = manifest(folder);
    Strings problems;
    if (get(fields, "schema", "1") != "1") {
        problems.push_back("schema=" + get(fields, "schema") + " is not known; this RG DS Core reads schema=1.");
    }
    auto program = get(fields, "exec");
    if (program.empty()) {
        problems.push_back("exec= is missing: name the program or script to start.");
    } else {
        auto target = inside(folder, program);
        if (!target) {
            problems.push_back("exec=" + program + " must be a path inside the app folder.");
        } else if (!is_file(*target)) {
            problems.push_back("exec=" + program + " is not in the folder.");
        } else if (py_suffix(*target) != ".sh" && ::access(target->c_str(), X_OK) != 0) {
            problems.push_back("exec=" + program + " is not executable (chmod +x, or make it a .sh script).");
        }
    }
    try {
        shlex_split(get(fields, "args"));
    } catch (const LaunchError&) {
        problems.push_back("args= has an unclosed quote.");
    }
    if (fields["arch"] != "aarch64" && fields["arch"] != "armhf") {
        problems.push_back("arch= must be aarch64 or armhf.");
    }
    if (fields["gl"] != "" && fields["gl"] != "gles" && fields["gl"] != "gl4es") {
        problems.push_back("gl= must be gles or gl4es, or left out.");
    }
    auto wanted = get(fields, "min_core");
    auto have = version_of(core_version(app));
    if (!wanted.empty() && !have.empty() && have < version_of(wanted)) {
        problems.push_back("Needs RG DS Core " + wanted + " or later; this is " + core_version(app) + ".");
    }
    return problems;
}

inline fs::path data_folder(const fs::path& data, const std::string& id) {
    return data / "apps" / id;
}

// apps.split_shared_data: once, when app data became each profile's own (2026-12-03). Until then every profile used
// the owner's apps/<id>, so each profile that exists now gets a copy of what is there (caches left out). Profiles
// made later start empty: nothing the owner writes from now on reaches them. A Kid profile (restricted=1 in its
// profile.ini) gets nothing: the owner's notes and drawings are not a child's to read.
inline void split_shared_data(const fs::path& data) {
    const auto device = device_root(data);
    const auto shared = device / "apps";
    const auto marker = shared / ".per-profile";
    if (path_exists(marker)) {
        return;
    }
    std::error_code ec;
    std::vector<fs::path> apps_there, profiles;
    for (const auto& e : fs::directory_iterator(shared, ec)) {
        if (e.is_directory(ec) && e.path().filename().string().rfind('.', 0) != 0) {
            apps_there.push_back(e.path());
        }
    }
    ec.clear();
    for (const auto& e : fs::directory_iterator(device / "profiles", ec)) {
        if (e.is_directory(ec) && profile_id(e.path().filename().string()) &&
            get(read_fields(e.path() / "profile.ini"), "restricted") != "1") {
            profiles.push_back(e.path());
        }
    }
    std::sort(apps_there.begin(), apps_there.end());
    std::sort(profiles.begin(), profiles.end());
    bool complete = true;
    for (const auto& profile : profiles) {
        for (const auto& source : apps_there) {
            const auto target = profile / "apps" / source.filename();
            if (path_exists(target)) {
                continue;
            }
            // Copied under a temporary name and renamed: a power cut never leaves half a folder taken for the whole.
            const auto temp = target.parent_path() / ("." + source.filename().string() + ".copying");
            // A copy that fails (a full card, an unreadable file) never stops the app starting: the owner's folder is
            // left as it was, and the copy is tried again at the next launch (no marker until every one is in).
            try {
                fs::remove_all(temp, ec);
                make_dirs(temp);
                const auto follow = fs::directory_options::follow_directory_symlink; // as shutil.copytree
                for (auto it = fs::recursive_directory_iterator(source, follow);
                     it != fs::recursive_directory_iterator(); ++it) {
                    const auto rel = it->path().lexically_relative(source);
                    if (it.depth() == 0 && rel == "cache") {
                        it.disable_recursion_pending();
                        continue;
                    }
                    if (it->is_directory()) {
                        make_dirs(temp / rel);
                    } else if (it->is_regular_file()) {
                        // exFAT keeps no permissions to copy
                        fs::copy_file(it->path(), temp / rel, fs::copy_options::overwrite_existing);
                    }
                }
                fs::rename(temp, target);
            } catch (const std::exception& error) {
                std::cerr << "RGDS apps: could not copy " << source.string() << " to " << target.string() << ": "
                          << error.what() << std::endl;
                fs::remove_all(temp, ec);
                complete = false;
            }
        }
    }
    if (!complete) {
        return;
    }
    make_dirs(shared);
    atomic_write(marker, "Each profile keeps its own app data since this was written.\n");
}

// apps.launch_plan: an app's program, in the environment docs/APPS.md promises.
inline Plan launch_plan(const fs::path& app, const fs::path& data, const fs::path& rom, Env env, bool prepare) {
    auto folder = py_parent(rom);
    auto fields = manifest(folder);
    auto problems = blockers(folder, app);
    if (!problems.empty()) {
        throw LaunchError(problems[0]);
    }
    auto program = *inside(folder, fields["exec"]);
    const auto player = player_root(data); // ProfileError when the active profile is unclear: nothing starts
    auto own = data_folder(player, fields["id"]);
    if (prepare) {
        split_shared_data(data);
        for (auto name : {"", "config", "share", "cache"}) {
            make_dirs(std::string(name).empty() ? own : own / name);
        }
    }
    auto [width, height] = panel_size();
    env["HOME"] = S(own);
    env["XDG_CONFIG_HOME"] = S(own / "config");
    env["XDG_DATA_HOME"] = S(own / "share");
    env["XDG_CACHE_HOME"] = S(own / "cache");
    env["RGDS_APP"] = S(app);
    env["RGDS_APP_ID"] = fields["id"];
    env["RGDS_APP_DIR"] = S(folder);
    env["RGDS_APP_DATA"] = S(own);
    env["RGDS_PANEL_WIDTH"] = std::to_string(width);
    env["RGDS_PANEL_HEIGHT"] = std::to_string(height);
    env["RGDS_CORE_VERSION"] = core_version(app);
    env["SDL_AUDIODRIVER"] = "alsa";
    env["SDL_GAMECONTROLLERCONFIG"] = pad();
    env["SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"] = "1";
    env["PYTHONDONTWRITEBYTECODE"] = "1";
    // The launcher's userdata (device settings: system.ini, the profiles), and the active profile's folder, whose
    // preferences.ini holds that player's look and language (the same folder for the owner).
    env["RGDS_DATA"] = S(data);
    env["RGDS_PLAYER_DATA"] = S(player);
    env["RGDS_SCREENS"] = get(fields, "screens") == "both" && rgds_os() ? "both" : "top";
    if (rgds_os()) {
        // The DRM lease (port_runner.PortMenu.port_leases) is the only display the app's SDL sees.
        env["SDL_VIDEODRIVER"] = "kmsdrm";
        for (auto key : {"SDL_VIDEO_WAYLAND_WMCLASS", "WAYLAND_DISPLAY", "SDL_KMSDRM_FIRST"}) {
            env.erase(key);
        }
    } else {
        env["SDL_VIDEODRIVER"] = "wayland";
        env["SDL_VIDEO_WAYLAND_WMCLASS"] = "org.rgds.top";
    }
    for (auto [name, key] :
         std::vector<std::pair<std::string, std::string>>{{"bin", "PATH"}, {"lib", "LD_LIBRARY_PATH"}}) {
        if (!is_dir(folder / name)) {
            continue;
        }
        Strings parts;
        for (auto& p :
             Strings{S(folder / name), env_has(env, key) ? env[key] : (key == "PATH" ? "/usr/bin:/bin" : "")}) {
            if (!p.empty()) {
                parts.push_back(p);
            }
        }
        env[key] = join(parts, ":");
    }
    if (fields["arch"] == "armhf" || fields["gl"] == "gl4es") {
        // PortMaster's compat layer has the 32-bit loader and gl4es: an app may use it.
        auto compat_root = Folders().root;
        if (!compat::current(app, compat_root)) {
            throw LaunchError(
                "This app needs the PortMaster libraries. Open PortMaster in Ports once, then try again.");
        }
        if (fields["arch"] == "armhf") {
            if (prepare) {
                compat::prepare_armhf(compat_root, folder);
            }
            compat::armhf_environment(env, compat_root);
        }
        if (fields["gl"] == "gl4es") {
            compat::gl_environment(env, compat_root);
        }
    }
    Plan plan;
    if (py_suffix(program) == ".sh") {
        plan.command.push_back("bash");
    }
    plan.command.push_back(S(program));
    for (auto& a : shlex_split(get(fields, "args"))) {
        plan.command.push_back(a);
    }
    plan.cwd = S(folder);
    plan.env = env;
    return plan;
}

} // namespace apps

// portmaster.launch_plan: a port script, an app, or the PortMaster entry.
inline Plan launch_plan(const fs::path& app, const fs::path& data, const fs::path& rom, Env env, bool prepare) {
    Folders f;
    if (apps::is_app(rom)) {
        return apps::launch_plan(app, data, rom, env, prepare);
    }
    if (is_android_suffix(py_suffix_lower(rom))) { // Android, in its container (runtime/android.py)
        if (!rgds_os()) {
            throw LaunchError("Android runs on RG DS OS only.");
        }
        Plan plan;
        plan.command = {python_executable(),
                        "-B",
                        S(app / "runtime/android.py"),
                        "play",
                        "--app",
                        S(app),
                        "--data",
                        S(data),
                        S(rom)};
        plan.cwd = S(app);
        plan.env = env;
        return plan;
    }
    auto status_path = data / "session/port-status.ini";
    std::optional<fs::path> folder;
    bool entry = is_entry(app, rom);
    // a Pocket Native kit's launcher runs the kit's own engine: no PortMaster files, no compatibility layer
    const bool kit = !entry && !pocket_kit_title(rom).empty();
    if (prepare && !entry && !kit && py_suffix_lower(rom) == ".sh" && installed(f)) {
        if (!compat::current(app, f.root)) {
            compat::install(app, status_path);
        }
        unlink_missing_ok(status_path); // the companion shows the info screen, not a finished step
        folder = port_folder(rom, f);
        if (folder && armhf_only(*folder)) {
            try {
                compat::prepare_armhf(f.root, *folder);
            } catch (const OsError& error) { // the port then fails as it would have without the layer
                std::cerr << "PortMaster armhf: " << error.what() << std::endl;
            }
        }
    }
    port_environment(env, app, f);
    if (folder && armhf_only(*folder)) {
        compat::armhf_environment(env, f.root);
    }
    if (folder && compat::gl_port(*folder, port_attr(*folder))) {
        compat::gl_environment(env, f.root);
    }
    env["RGDS_PORT_STATUS"] = S(status_path);
    Plan plan;
    if (entry) {
        plan.command = {python_executable(), "-B", S(app / "runtime/portmaster.py"), "open", "--app", S(app)};
        plan.cwd = S(app);
        plan.env = env;
        return plan;
    }
    if (py_suffix_lower(rom) != ".sh") {
        throw LaunchError("A port is started from its .sh script.");
    }
    if (prepare && !kit) {
        if (!installed(f)) {
            throw LaunchError("PortMaster is not installed. Open PortMaster in Ports first.");
        }
        ensure(app, f);
    }
    plan.command = {"bash", S(rom)};
    plan.cwd = S(py_parent(rom));
    plan.env = env;
    return plan;
}

} // namespace ports
