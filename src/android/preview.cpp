// preview.cpp: Android's still screens into one picture each, on the Mac: preview APP DATA OUT_PREFIX
#include "screens.h"

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 4 || screens_open(argv[1], argv[2])) {
        return 1;
    }
    std::vector<uint32_t> px(size_t(W) * H);
    auto save = [&](const char* name) {
        FILE* f = std::fopen((std::string(argv[3]) + name + ".ppm").c_str(), "wb");
        if (!f) {
            return;
        }
        std::fprintf(f, "P6 %d %d 255\n", W, H);
        for (uint32_t v : px) {
            const unsigned char rgb[3] = {(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    };
    screens_game(px.data(), "Endless Tunnel");
    save("game");
    const words starting{"Starting Android", "This takes about half a minute.", "", "Cancel", 42};
    screens_words(px.data(), &starting, 0);
    save("starting");
    const words ask{"Get Android?", "729 MB to download, 4 GB on the card. Then your APK files play from here.",
                    "Download", "Cancel", -1};
    screens_words(px.data(), &ask, 1);
    save("ask");
    screens_surface(px.data(), 1);
    save("surface");
    screens_surface(px.data(), 0);
    save("pad");
    spot spots[SPOTS] = {{1, PX(860), PX(560)}, {1, PX(700), PX(640)}};
    spots[11] = {1, PX(180), PX(560)}, spots[10] = {1, PX(180), PX(200)}, spots[8] = {1, PX(512), PX(80)};
    screens_buttons(px.data(), spots, 0);
    save("buttons");
    screens_buttons(px.data(), spots, -1);
    save("buttons-none");
    return 0;
}
