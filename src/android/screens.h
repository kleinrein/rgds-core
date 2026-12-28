// screens.h: what lies still on the two panels under Android, drawn with RG DS Play's kit (play/src/ui), so it follows
// Theme & display as the menu does. Pixels are 0xRRGGBB, W x H. C, for view.c.
// Built once for each size of panel: the RG DS Plus's, and with -DPANEL_480 the RG DS's.
#pragma once
#include <stdint.h>

enum {
#ifdef PANEL_480
    W = 640,
    H = 480,
#else
    W = 1024,
    H = 768,
#endif
    EDGE = W * 14 / 1024,
    ROW = W * 84 / 1024,
    KEYS = 4,
    VIEW_H = W * 648 / 1024 / 3 * 3,
    VIEW_W = VIEW_H * 4 / 3,
    VIEW_X = (W - VIEW_W) / 2,
    VIEW_Y = EDGE
};

#define PX(n) ((n) * W / 1024) // a length drawn on the Plus's 1024

enum {
    KEY_GO_BACK,
    KEY_DIRECT,
    KEY_BUTTONS,
    KEY_LEAVE
};

enum { // the same row while the buttons get their places
    KEY_REMOVE = 2,
    KEY_DONE = 3
};

enum {
    SPOTS = 13 // A B X Y L R L2 R2 Start Select, D-pad, left and right stick
};

struct spot {
    int on, x, y; // where a button touches, in the game's picture
};

struct words {
    char title[96], text[400], yes[48], no[48];
    int percent; // -1: no bar
};

#ifdef __cplusplus
extern "C" {
#endif
// The menu's fonts and words (APP/assets) and the owner's choices (DATA/preferences.ini); 0 when they are there.
int screens_open(const char* app, const char* data);
// Above: the game's tile as the library shows it, and its name.
void screens_game(uint32_t* to, const char* name);
// Below: a card with what goes on, how far it is, and its buttons; pressed: 0, 1 (yes) or 2 (no).
void screens_words(uint32_t* to, const struct words* say, int pressed);
int screens_button_at(const struct words* say, int x, int y);
// Below while a game runs: the textured surface that is touched, or Flash's pad, and the four buttons.
void screens_surface(uint32_t* to, int direct);
// Below while the buttons get their places: each where it touches, the chosen one lit.
void screens_buttons(uint32_t* to, const struct spot* spots, int chosen);
#ifdef __cplusplus
}
#endif
