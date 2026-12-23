// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Where Paintbox keeps pictures: the owner's drawings in the app's data, the Album's photos to paint on, and the
// copies it puts in the Album.
//
//   $RGDS_APP_DATA/drawings/<id>.png        a drawing (8-bit RGB, 640x480), <id> = YYYYMMDD-HHMMSS[-n]
//   $RGDS_APP_DATA/drawings/<id>.thumb.bmp  its 160x120 thumbnail for the gallery
//   $RGDS_APP_DATA/drawings/<id>.ini        paper=<kind> (what the eraser puts back), modified=<unix time>
//   <player>/screenshots/paintbox/          the Album's folder for drawings saved there (album.ini title=Paintbox)
//
// PNGs and BMPs are written with Flipbook's encoders (apps/flipbook/src/encode.hpp, no zlib needed) and read with
// stb_image (play/src/third_party), so the device build links nothing new.
#include "picture.hpp"

#include "../../flipbook/src/encode.hpp"
#include "third_party/stb_image.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

namespace pb {

namespace fs = std::filesystem;
inline constexpr int thumb_w = 160, thumb_h = 120;

inline bool read_file(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// A temporary file flushed to the card, then renamed over the old one: a power cut leaves the old or the new file.
inline bool write_file(const fs::path& path, const std::vector<uint8_t>& data) {
    const fs::path tmp = path.string() + ".part";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return false;
    }
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
        if (n <= 0) {
            ::close(fd);
            ::unlink(tmp.c_str());
            return false;
        }
        done += size_t(n);
    }
    // A full or failing card can say so only here.
    const bool synced = ::fsync(fd) == 0;
    if (::close(fd) != 0 || !synced) {
        ::unlink(tmp.c_str());
        return false;
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

inline bool write_text(const fs::path& path, const std::string& s) {
    return write_file(path, std::vector<uint8_t>(s.begin(), s.end()));
}

inline std::map<std::string, std::string> read_ini(const fs::path& path) {
    std::map<std::string, std::string> out;
    std::ifstream f(path);
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto eq = line.find('=');
        if (eq != std::string::npos && !line.empty() && line[0] != '#') {
            out[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    return out;
}

inline std::string stamp_now() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}

// Our pixels (R in the low byte) to the encoders' 0xRRGGBB.
inline std::vector<uint32_t> to_rrggbb(const Pixels& px) {
    std::vector<uint32_t> out(px.size());
    for (size_t i = 0; i < px.size(); i++) {
        out[i] = uint32_t(red(px[i])) << 16 | uint32_t(green(px[i])) << 8 | uint32_t(blue(px[i]));
    }
    return out;
}

inline std::vector<uint8_t> encode_png(const Pixels& px, int w, int h) {
    return fb::encode_png_rgb(to_rrggbb(px), w, h);
}

inline std::vector<uint8_t> encode_bmp(const Pixels& px, int w, int h) {
    return fb::encode_bmp(to_rrggbb(px), w, h);
}

// Any picture stb_image reads (PNG, BMP, JPEG, GIF's first frame), opaque, in our byte order.
inline bool decode(const std::vector<uint8_t>& bytes, Pixels& out, int& w, int& h) {
    int comps = 0;
    // The size first, before stb allocates: a picture past 4096x4096 pixels (a 12 MP phone photo fits) would take
    // over 128 MB here, decoded and converted, on a handheld that also holds the game's memory.
    constexpr long long most = 4096LL * 4096;
    if (!stbi_info_from_memory(bytes.data(), int(bytes.size()), &w, &h, &comps) || w <= 0 || h <= 0 || w > 8192 ||
        h > 8192 || (long long)w * h > most) {
        return false;
    }
    stbi_uc* data = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &comps, 4);
    if (!data || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (long long)w * h > most) {
        if (data) {
            stbi_image_free(data);
        }
        return false;
    }
    out.resize(size_t(w) * size_t(h));
    for (size_t i = 0; i < out.size(); i++) {
        const stbi_uc* p = data + i * 4;
        // See-through parts on white paper.
        const int a = p[3];
        out[i] = rgba((p[0] * a + 255 * (255 - a)) / 255, (p[1] * a + 255 * (255 - a)) / 255,
                      (p[2] * a + 255 * (255 - a)) / 255);
    }
    stbi_image_free(data);
    return true;
}

// `src` (sw x sh) scaled to fill w x h, keeping its shape and cropping what overflows: each output pixel averages
// what is under it (smaller) or blends its neighbours (larger).
inline Pixels fit_fill(const Pixels& src, int sw, int sh, int w, int h) {
    Pixels out(size_t(w) * size_t(h));
    if (sw <= 0 || sh <= 0 || src.size() < size_t(sw) * size_t(sh)) {
        std::fill(out.begin(), out.end(), 0xFFFFFFFFu); // nothing to scale: blank paper
        return out;
    }
    const double scale = std::max(double(w) / sw, double(h) / sh);
    const double ox = (sw - w / scale) / 2, oy = (sh - h / scale) / 2;
    for (int y = 0; y < h; y++) {
        const double fy0 = oy + y / scale, fy1 = oy + (y + 1) / scale;
        for (int x = 0; x < w; x++) {
            const double fx0 = ox + x / scale, fx1 = ox + (x + 1) / scale;
            if (scale < 1) {
                const int x0 = std::clamp(int(fx0), 0, sw - 1), x1 = std::clamp(int(std::ceil(fx1)), x0 + 1, sw);
                const int y0 = std::clamp(int(fy0), 0, sh - 1), y1 = std::clamp(int(std::ceil(fy1)), y0 + 1, sh);
                uint32_t r = 0, g = 0, b = 0, n = 0;
                for (int yy = y0; yy < y1; yy++) {
                    for (int xx = x0; xx < x1; xx++) {
                        const uint32_t v = src[size_t(yy) * size_t(sw) + size_t(xx)];
                        r += v & 0xFF, g += v >> 8 & 0xFF, b += v >> 16 & 0xFF, n++;
                    }
                }
                out[size_t(y) * size_t(w) + size_t(x)] = (r / n) | (g / n) << 8 | (b / n) << 16 | 0xFF000000u;
            } else {
                const double cx = (fx0 + fx1) / 2 - .5, cy = (fy0 + fy1) / 2 - .5;
                const int ix = std::clamp(int(std::floor(cx)), 0, sw - 1),
                          iy = std::clamp(int(std::floor(cy)), 0, sh - 1);
                const int jx = std::min(sw - 1, ix + 1), jy = std::min(sh - 1, iy + 1);
                const double tx = std::clamp(cx - ix, 0.0, 1.0), ty = std::clamp(cy - iy, 0.0, 1.0);
                auto at = [&](int xx, int yy) {
                    return src[size_t(yy) * size_t(sw) + size_t(xx)];
                };
                uint32_t v = 0xFF000000u;
                for (int sh8 = 0; sh8 < 24; sh8 += 8) {
                    const double top = (at(ix, iy) >> sh8 & 0xFF) * (1 - tx) + (at(jx, iy) >> sh8 & 0xFF) * tx;
                    const double bottom = (at(ix, jy) >> sh8 & 0xFF) * (1 - tx) + (at(jx, jy) >> sh8 & 0xFF) * tx;
                    v |= uint32_t(std::clamp(int(std::lround(top * (1 - ty) + bottom * ty)), 0, 255)) << sh8;
                }
                out[size_t(y) * size_t(w) + size_t(x)] = v;
            }
        }
    }
    return out;
}

// ---- the owner's places ----------------------------------------------------------------------------------------
// $RGDS_DATA, "" outside RG DS Core.
inline fs::path userdata() {
    const char* d = std::getenv("RGDS_DATA");
    return d && *d ? fs::path(d) : fs::path();
}

// The Album (src/launcher/album_screen.hpp, runtime/screenshots.py): <player>/screenshots/, the player being the
// active profile's folder when profiles are in use. Outside RG DS Core (a Mac, tests) an "album" folder in the app's
// own data stands in.
inline fs::path album_root(const std::string& app_data) {
    const fs::path data = userdata();
    if (data.empty()) {
        return fs::path(app_data) / "album";
    }
    fs::path player = data;
    std::ifstream active(data / "profiles" / "active");
    std::string id;
    if (active && std::getline(active, id) && !id.empty() && id.find('/') == std::string::npos &&
        fs::is_directory(data / "profiles" / id)) {
        player = data / "profiles" / id;
    }
    return player / "screenshots";
}

// ---- drawings --------------------------------------------------------------------------------------------------
struct Drawing {
    std::string id;
    long modified = 0;
    Paper paper = Paper::White;
    // The page under the paint (a colouring page's lines, a photo), for the eraser and Clear: made again from its
    // seed, or read from <id>.page. Drawings from before 2026-12-22 have neither: plain paper.
    uint32_t seed = 0;
    bool flipped = false;
};

class Gallery {
public:
    fs::path root;

    fs::path png(const std::string& id) const { return root / (id + ".png"); }

    fs::path thumb_path(const std::string& id) const { return root / (id + ".thumb.bmp"); }

    fs::path ini(const std::string& id) const { return root / (id + ".ini"); }

    fs::path page(const std::string& id) const { return root / (id + ".page"); }

    // Newest first.
    std::vector<Drawing> list() const {
        std::vector<Drawing> out;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) {
            const auto& p = e.path();
            if (p.extension() != ".png" || p.stem().string().find('.') != std::string::npos) {
                continue;
            }
            Drawing d;
            d.id = p.stem().string();
            meta(d);
            out.push_back(d);
        }
        std::sort(out.begin(), out.end(), [](const Drawing& a, const Drawing& b) {
            return a.modified != b.modified ? a.modified > b.modified : a.id > b.id;
        });
        return out;
    }

    void meta(Drawing& d) const {
        const auto m = read_ini(ini(d.id));
        auto it = m.find("modified");
        d.modified = it != m.end() ? std::atol(it->second.c_str()) : 0;
        if (!d.modified) {
            std::error_code ec;
            const auto t = fs::last_write_time(png(d.id), ec);
            if (!ec) {
                d.modified = long(std::chrono::duration_cast<std::chrono::seconds>(
                                      t.time_since_epoch() - fs::file_time_type::clock::now().time_since_epoch())
                                      .count() +
                                  std::time(nullptr));
            }
        }
        it = m.find("paper");
        d.paper =
            it != m.end() ? Paper(std::clamp(std::atoi(it->second.c_str()), 0, int(Paper::Count) - 1)) : Paper::White;
        it = m.find("seed");
        d.seed = it != m.end() ? uint32_t(std::strtoul(it->second.c_str(), nullptr, 10)) : 0;
        it = m.find("flipped");
        d.flipped = it != m.end() && it->second == "1";
    }

    bool load(const std::string& id, Pixels& out, Paper& paper) const {
        std::vector<uint8_t> bytes;
        int w = 0, h = 0;
        Pixels px;
        if (!read_file(png(id), bytes) || !decode(bytes, px, w, h)) {
            return false;
        }
        out = (w == W && h == H) ? std::move(px) : fit_fill(px, w, h, W, H);
        Drawing d;
        d.id = id;
        meta(d);
        paper = d.paper;
        return true;
    }

    // The gallery's small picture: the thumbnail beside it, else made from the drawing.
    bool thumb(const std::string& id, Pixels& out) const {
        std::vector<uint8_t> bytes;
        int w = 0, h = 0;
        Pixels px;
        if (read_file(thumb_path(id), bytes) && decode(bytes, px, w, h)) {
            out = (w == thumb_w && h == thumb_h) ? std::move(px) : fit_fill(px, w, h, thumb_w, thumb_h);
            return true;
        }
        Paper paper;
        if (!load(id, px, paper)) {
            return false;
        }
        out = shrink(px, thumb_w, thumb_h);
        return true;
    }

    // The drawing, its thumbnail and its ini. Safe on a worker thread (it touches only its own files).
    bool save(const std::string& id, const Pixels& px, Paper paper, long modified, uint32_t seed = 0,
              bool flipped = false) const {
        std::error_code ec;
        fs::create_directories(root, ec);
        return write_file(png(id), encode_png(px, W, H)) &&
               write_file(thumb_path(id), encode_bmp(shrink(px, thumb_w, thumb_h), thumb_w, thumb_h)) &&
               write_text(ini(id), "paper=" + std::to_string(int(paper)) + "\nmodified=" + std::to_string(modified) +
                                       "\nseed=" + std::to_string(seed) + "\nflipped=" + (flipped ? "1" : "0") + "\n");
    }

    // A photo's page, written once when it is taken as paper.
    bool save_page(const std::string& id, const Pixels& px) const {
        std::error_code ec;
        fs::create_directories(root, ec);
        return write_file(page(id), encode_png(px, W, H));
    }

    // The drawing's page unflipped; false when it is plain paper.
    bool load_page(const Drawing& d, Pixels& out) const {
        std::vector<uint8_t> bytes;
        int w = 0, h = 0;
        if (read_file(page(d.id), bytes) && decode(bytes, out, w, h) && w == W && h == H) {
            return true;
        }
        if (d.paper == Paper::Graph || (d.seed && (d.paper == Paper::Mandala || d.paper == Paper::Shapes))) {
            make_paper(out, d.paper, d.seed);
            return true;
        }
        out.clear();
        return false;
    }

    // False when the drawing is still there.
    bool remove(const std::string& id) const {
        std::error_code ec;
        fs::remove(page(id), ec);
        fs::remove(png(id), ec);
        fs::remove(thumb_path(id), ec);
        fs::remove(ini(id), ec);
        return !fs::exists(png(id), ec);
    }

    std::string new_id() const {
        const std::string base = stamp_now();
        std::string id = base;
        for (int n = 2; fs::exists(png(id)); n++) {
            id = base + "-" + std::to_string(n);
        }
        return id;
    }
};

// A copy for the Album: <stem>.png and the 160-wide <stem>.thumb.bmp the Album's grid reads, the folder titled.
// Returns the PNG's path ("" when it could not be written).
inline std::string save_to_album(const fs::path& folder, const Pixels& px) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (!fs::exists(folder / "album.ini")) {
        write_text(folder / "album.ini", "title=Paintbox\n");
    }
    const std::string base = stamp_now();
    std::string stem = base;
    for (int n = 2; fs::exists(folder / (stem + ".png")); n++) {
        stem = base + "-" + std::to_string(n);
    }
    if (!write_file(folder / (stem + ".thumb.bmp"), encode_bmp(shrink(px, thumb_w, thumb_h), thumb_w, thumb_h)) ||
        !write_file(folder / (stem + ".png"), encode_png(px, W, H))) {
        fs::remove(folder / (stem + ".thumb.bmp"), ec);
        return "";
    }
    return (folder / (stem + ".png")).string();
}

// ---- the Album's photos, to paint on -----------------------------------------------------------------------------
struct Photo {
    fs::path path;
    std::string title; // the folder's album.ini title (the game's name)
    std::string stem;  // the picture's name: when it was taken
};

// Every picture in the Album, newest first (names are when they were taken), at most `limit`.
inline std::vector<Photo> list_photos(const fs::path& root, size_t limit = 240) {
    std::vector<Photo> out;
    std::error_code ec;
    for (const auto& folder : fs::directory_iterator(root, ec)) {
        if (!folder.is_directory(ec) || folder.path().filename().string().rfind('.', 0) == 0) {
            continue;
        }
        const auto info = read_ini(folder.path() / "album.ini");
        const auto title = info.count("title") ? info.at("title") : folder.path().filename().string();
        std::error_code ec2;
        for (const auto& e : fs::directory_iterator(folder.path(), ec2)) {
            const auto& p = e.path();
            if (p.extension() == ".png" && p.stem().string().find('.') == std::string::npos) {
                out.push_back({p, title, p.stem().string()});
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Photo& a, const Photo& b) { return a.stem > b.stem; });
    if (out.size() > limit) {
        out.resize(limit);
    }
    return out;
}

// Whether a picture holds both screens (the upper above the lower, as the Album keeps them): two 4:3 panels, so
// half again as tall as wide (640x960, 1024x1536 on the Plus). A portrait shot (a vertical arcade game's 224x288) or
// a square picture is one picture, not two halves.
inline bool stacked(int w, int h) {
    return w >= 4 && h >= 4 && std::abs(2 * h - 3 * w) <= w / 25;
}

// A photo as a fresh picture: one screen of a two-screen shot (`lower` picks which), filling 640x480.
inline bool load_photo(const fs::path& path, bool lower, Pixels& out) {
    std::vector<uint8_t> bytes;
    Pixels px;
    int w = 0, h = 0;
    if (!read_file(path, bytes) || !decode(bytes, px, w, h)) {
        return false;
    }
    if (stacked(w, h)) {
        const int half = h / 2;
        Pixels part(px.begin() + long(size_t(lower ? h - half : 0) * size_t(w)),
                    px.begin() + long(size_t(lower ? h : half) * size_t(w)));
        out = fit_fill(part, w, half, W, H);
    } else {
        out = fit_fill(px, w, h, W, H);
    }
    return true;
}

// A photo's small picture: its .thumb.bmp beside it, else the photo itself, shrunk.
inline bool photo_thumb(const Photo& p, Pixels& out) {
    std::vector<uint8_t> bytes;
    Pixels px;
    int w = 0, h = 0;
    const fs::path t = p.path.parent_path() / (p.stem + ".thumb.bmp");
    if (!(read_file(t, bytes) && decode(bytes, px, w, h)) && !(read_file(p.path, bytes) && decode(bytes, px, w, h))) {
        return false;
    }
    if (stacked(w, h)) { // the upper screen
        px.resize(size_t(w) * size_t(h / 2));
        h /= 2;
    }
    out = fit_fill(px, w, h, thumb_w, thumb_h);
    return true;
}

} // namespace pb
