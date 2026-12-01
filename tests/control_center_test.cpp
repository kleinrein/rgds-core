// The Control Center's model (src/launcher/control_center.hpp), under sanitizers: tests/test_control_center.py.
#include "launcher/control_center.hpp"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int settle(cc::Shade& shade, double& peak) {
    int frames = 0;
    peak = shade.shown;
    while (shade.step(16) && frames < 400) {
        peak = std::max(peak, shade.shown);
        frames++;
    }
    return frames;
}

int main() {
    // Opening on release: far enough, or thrown; a finger heading back up cancels.
    CHECK(cc::Shade::opens(.5, 0));
    CHECK(!cc::Shade::opens(.2, 0));
    CHECK(cc::Shade::opens(.1, .8));
    CHECK(!cc::Shade::opens(.5, -.6));
    CHECK(!cc::Shade::opens(.02, 2)); // a twitch at the edge is not a pull
    CHECK(cc::Shade::closes(.5, 0));
    CHECK(!cc::Shade::closes(.9, 0));
    CHECK(cc::Shade::closes(.9, -.8));
    CHECK(!cc::Shade::closes(.5, .6)); // pushed up, then pulled back down

    // The finger leads; past the bottom it barely gives.
    cc::Shade shade;
    CHECK(!shade.visible());
    shade.hold(.4);
    CHECK(shade.held && shade.visible() && std::abs(shade.shown - .4) < 1e-9);
    shade.hold(1.5);
    CHECK(shade.shown > 1 && shade.shown < 1.03);
    CHECK(shade.position() == 1);

    // Let go halfway: it lands, with no more than a whisker of give, within about half a second.
    shade.hold(.5);
    shade.release(true, .3, 480);
    double peak = 0;
    int frames = settle(shade, peak);
    CHECK(shade.down());
    CHECK(frames < 40);
    CHECK(peak < 1.03);

    // Put away: it leaves without swinging back into sight.
    shade.close();
    frames = settle(shade, peak);
    CHECK(!shade.visible());
    CHECK(shade.shown == 0);
    CHECK(frames < 40);

    // A big frame gap does not throw it about.
    shade.release(true, 0, 480);
    shade.step(1000);
    CHECK(shade.shown > 0 && shade.shown < 1.05);
    shade.snap(false);
    CHECK(!shade.visible());

    // The D-pad over the grid: wide tiles, two rows of six symbols (Settings and Power closing the second), then
    // full-width sliders and the music card.
    cc::Focus focus;
    CHECK(focus.item == cc::Wifi);
    CHECK(focus.move(1, 0) && focus.item == cc::Bluetooth);
    CHECK(focus.move(1, 0) && focus.item == cc::Beam);
    CHECK(!focus.move(1, 0));
    CHECK(focus.move(0, 1) && focus.item == cc::Tile0 + 6); // under Beam's left edge: the fifth symbol, Vibration
    CHECK(focus.move(1, 0) && focus.item == cc::Tile0 + 7);
    CHECK(focus.move(0, 1) && focus.item == cc::Power);
    CHECK(focus.move(0, 1) && focus.item == cc::Brightness);
    CHECK(focus.move(0, 1) && focus.item == cc::Volume);
    CHECK(focus.move(0, 1) && focus.item == cc::Music);
    CHECK(!focus.move(0, 1));
    for (int i = 0; i < 3; i++) {
        CHECK(focus.move(0, -1));
    }
    CHECK(focus.item == cc::Power); // back up through the sliders, in the column it came down
    CHECK(focus.move(-1, 0) && focus.item == cc::Settings);
    CHECK(focus.move(0, -1) && focus.item == cc::Tile0 + 6);
    CHECK(focus.move(0, -1) && focus.item == cc::Beam);
    CHECK(!focus.move(0, -1));
    CHECK(focus.move(-1, 0) && focus.item == cc::Bluetooth);
    CHECK(focus.move(-1, 0) && focus.item == cc::Wifi);
    CHECK(!focus.move(-1, 0));
    focus.to(cc::Bluetooth);
    CHECK(focus.column == 4);
    CHECK(focus.move(0, 1) && focus.item == cc::Tile0 + 2); // under Bluetooth: the third symbol, Power mode
    CHECK(cc::grid_slot(cc::Settings) == 10 && cc::grid_slot(cc::Tile0 + 9) == 9 && cc::grid_slot(cc::Music) == -1);

    // Restart and Power off ask for a second press within a few seconds.
    cc::Arm arm;
    CHECK(!arm.press(2, 1000));
    CHECK(arm.armed(2, 1500));
    CHECK(!arm.armed(1, 1500));
    CHECK(arm.press(2, 2000));
    CHECK(!arm.armed(2, 2100));
    CHECK(!arm.press(1, 3000));
    CHECK(!arm.press(1, 3000 + cc::Arm::window)); // too late: armed again, not fired
    CHECK(arm.press(1, 3100 + cc::Arm::window));

    // A tile's colour slides instead of snapping; the first look takes the value as it is.
    cc::Lit lit;
    CHECK(!lit.set(true, 5000, true));
    CHECK(lit.at_time(5000, true) == 1);
    CHECK(lit.set(false, 6000, true));
    CHECK(lit.at_time(6000, true) == 1);
    const float middle = lit.at_time(6080, true);
    CHECK(middle > 0 && middle < 1);
    CHECK(lit.at_time(6200, true) == 0);
    CHECK(lit.set(true, 7000, false) && lit.at_time(7000, false) == 1);

    if (failures) {
        return 1;
    }
    std::printf("control center: ok\n");
    return 0;
}
