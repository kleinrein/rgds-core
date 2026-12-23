// The rule that finds holes in the taller 3D view (rgds_fill.h, rgds-fill.patch)
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rgds_fill.h"
enum { N = 1000 };
static uint8_t edge[N * 4], inner[N * 4];
static void paint(uint8_t* line, int from, int to, int v) {
    for (int i = from; i < to; i++) memset(line + 4 * i, v, 3), line[4 * i + 3] = 255;
}
static const uint8_t BLACK[4], BLUE[4] = {20, 20, 220};
static void lit(void) { paint(edge, 0, N, 90); paint(inner, 0, N, 90); }
static void blue(uint8_t* line, int from, int to) { for (int i = from; i < to; i++) memcpy(line + 4 * i, BLUE, 4); }
static bool hole(const uint8_t* clear) { return fill_hole(edge, inner, N, clear); }
int main(void) {
    lit(); assert(!hole(BLACK)); // scenery to the edge
    lit(); paint(edge, 400, 480, 0); assert(hole(BLACK)); // Donkey Kong's map: a wedge
    assert(!hole(BLUE)); // black that was drawn
    lit(); paint(edge, 970, N, 0); assert(hole(BLACK)); // in the corner, just wide enough
    lit(); paint(edge, 400, 420, 0); assert(!hole(BLACK)); // a black thing of the game's
    lit(); for (int i = 0; i < N; i += 20) paint(edge, i, i + 10, 0); assert(!hole(BLACK)); // a pattern
    lit(); paint(edge, 0, N, 0); assert(!hole(BLACK)); // a bar over the whole width
    lit(); blue(edge, 0, N); assert(hole(BLUE)); // 3D Land's level select: the clear color over the whole width
    blue(inner, 0, 300); assert(!hole(BLUE)); // the clear color is the sky, in the game's own picture too
    lit(); paint(edge, 400, 480, 6); assert(!hole(BLACK)); // nearly black is drawn
    int s = 0;
    for (int i = 0; i < 3; i++) assert(!fill_lasting(&s, true)); // a wipe
    for (int i = 0; i < 9; i++) assert(!fill_lasting(&s, false));
    for (int i = 0; i < 3; i++) assert(!fill_lasting(&s, true));
    assert(fill_lasting(&s, true));
    assert(fill_camera(1.5f, -1.0002f, -.2f) == fill_camera(1.5001f, -1.0002f, -.2f));
    assert(fill_camera(1.5f, -1.0002f, -.2f) != fill_camera(1.2f, -1.0002f, -.2f));
    assert(fill_camera(1.5f, -1.0002f, -.2f) != fill_camera(1.5f, -1.0002f, -2));
    puts("fill ok");
}
