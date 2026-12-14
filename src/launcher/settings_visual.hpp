#pragma once
#include "launcher/model.hpp"
#include "launcher/panel_scale.hpp"
#include "platform/sdl_dynamic.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace rgds {
enum class SettingsIcon {
    Display,
    Power,
    Cartridge,
    Volume,
    Wifi,
    System,
    Controller,
    Sun,
    Moon,
    Type,
    Spark,
    Shader,
    Heart,
    Save,
    Load,
    Play,
    Home,
    Refresh,
    Back,
    Chevron,
    Clock,
    Info,
    Key,
    Art,
    Check,
    Touch,
    Battery,
    Sleep,
    Trash,
    Logout,
    Fast,
    Sliders,
    Shutdown,
    Library,
    Restart,
    Contrast,
    Palette,
    Chat,
    Vibrate,
    Music,
    Folder,
    Book,
    Camera, // Screenshot
    People  // Nearby: friends' handhelds around
};

inline SettingsIcon settings_icon_for(const std::string& title) {
    if (title == "Vibration" || title == "Menu haptics" || title == "Haptic strength") {
        return SettingsIcon::Vibrate;
    }
    if (title == "Music player" || title == "Play with the lid closed") {
        return SettingsIcon::Music;
    }
    if (title == "Visible to" || title == "Nearby") {
        return SettingsIcon::Wifi;
    }
    if (title == "Befriend a handheld") {
        return SettingsIcon::Heart;
    }
    if (title == "Mute" || title == "Unmute" || title == "Sound toy") {
        return SettingsIcon::Volume;
    }
    if (title == "Sounds & music") {
        return SettingsIcon::Spark;
    }
    if (title == "Game rumble" || title == "Rumble strength") {
        return SettingsIcon::Controller;
    }
    if (title == "Try a pattern") {
        return SettingsIcon::Play;
    }
    if (title == "Updates") {
        return SettingsIcon::Load;
    }
    if (title == "Stick calibration") {
        return SettingsIcon::Controller;
    }
    if (title == "Run setup again") {
        return SettingsIcon::Refresh;
    }
    if (title == "Network file sharing") {
        return SettingsIcon::Wifi;
    }
    if (title == "Play") {
        return SettingsIcon::Play;
    }
    if (title == "How to get the files") {
        return SettingsIcon::Info;
    }
    if (title == "Back") {
        return SettingsIcon::Back;
    }
    if (title == "High contrast") {
        return SettingsIcon::Contrast;
    }
    if (title == "Home layout") {
        return SettingsIcon::Home;
    }
    if (title == "Files") {
        return SettingsIcon::Folder;
    }
    if (title == "Background") {
        return SettingsIcon::Shader;
    }
    if (title == "Touch gestures") {
        return SettingsIcon::Touch;
    }
    if (title == "Time of day") {
        return SettingsIcon::Clock;
    }
    if (title == "Birthday") {
        return SettingsIcon::Spark;
    }
    if (title == "Accent colour" || title == "Screen colours") {
        return SettingsIcon::Palette;
    }
    if (title == "Icon style") {
        return SettingsIcon::Art;
    }
    if (title == "Sharing details") {
        return SettingsIcon::Info;
    }
    if (title == "Game info") {
        return SettingsIcon::Info;
    }
    if (title == "RetroAchievements") {
        return SettingsIcon::Spark;
    }
    if (title == "Account") {
        return SettingsIcon::Key;
    }
    if (title == "Genre") {
        return SettingsIcon::Spark;
    }
    if (title == "Players") {
        return SettingsIcon::Controller;
    }
    if (title == "Rating") {
        return SettingsIcon::Info;
    }
    if (title == "Released") {
        return SettingsIcon::Clock;
    }
    if (title == "Online") {
        return SettingsIcon::Wifi;
    }
    if (title == "Show games") {
        return SettingsIcon::Play;
    }
    if (title == "Reset filters") {
        return SettingsIcon::Refresh;
    }
    if (title == "Extra pictures") {
        return SettingsIcon::Art;
    }
    if (title == "Reset state") {
        return SettingsIcon::Restart;
    }
    if (title == "Save gallery" || title == "Back up all saves") {
        return SettingsIcon::Save;
    }
    if (title == "Blow into microphone" || title == "Real microphone" || title == "Test microphone") {
        return SettingsIcon::Volume;
    }
    if (title == "DS controls" || title == "Close and open DS lid") {
        return SettingsIcon::Controller;
    }
    if (title == "DS language" || title == "Filter" || title == "Automatic updates") {
        return SettingsIcon::Sliders;
    }
    if (title == "Search games") {
        return SettingsIcon::Library;
    }
    if (title == "Scan for games") {
        return SettingsIcon::Cartridge;
    }
    if (title == "Library") {
        return SettingsIcon::Library;
    }
    if (title == "Statistics" || title == "Time format" || title == "Date format" || title == "Daylight saving") {
        return SettingsIcon::Clock;
    }
    if (title == "Power off") {
        return SettingsIcon::Shutdown;
    }
    if (title == "Profiles") {
        return SettingsIcon::Heart;
    }
    if (title == "Who it's for" || title == "Age limit" || title == "Games with no rating") {
        return SettingsIcon::Key;
    }
    if (title == "Name" || title == "DS name") {
        return SettingsIcon::Type;
    }
    if (title == "Picture") {
        return SettingsIcon::Art;
    }
    if (title == "Colour") {
        return SettingsIcon::Spark;
    }
    if (title == "Games" || title == "Ports" || title == "Homebrew") {
        return SettingsIcon::Cartridge;
    }
    if (title == "Set a PIN" || title == "Change the PIN" || title == "Remove the PIN") {
        return SettingsIcon::Key;
    }
    if (title == "Erase removed profiles") {
        return SettingsIcon::Shutdown;
    }
    if (title == "Cheats" || title == "Local wireless") {
        return SettingsIcon::Spark;
    }
    if (title == "Online play" || title == "Play together") {
        return SettingsIcon::Wifi;
    }
    if (title == "Leave session") {
        return SettingsIcon::Back;
    }
    if (title == "Play now") {
        return SettingsIcon::Play;
    }
    if (title == "Hide this game" || title == "Visible to…") {
        return SettingsIcon::Key;
    }
    if (title == "Remove game" || title == "Remove app") {
        return SettingsIcon::Trash;
    }
    if (title == "Dim when idle") {
        return SettingsIcon::Sun;
    }
    if (title == "Sleep timer in games") {
        return SettingsIcon::Moon;
    }
    if (title == "Profile" || title == "Shortcut action" || title == "Use default controls") {
        return SettingsIcon::Controller;
    }
    if (title == "Restore defaults") {
        return SettingsIcon::Refresh;
    }
    if (title == "DS rounded" || title == "Pixel classic") {
        return SettingsIcon::Type;
    }
    if (title.find("brightness") != std::string::npos || title == "Both screens" || title == "Light") {
        return SettingsIcon::Sun;
    }
    if (title == "Dark") {
        return SettingsIcon::Moon;
    }
    if (title.find("Theme") != std::string::npos || title.find("display") != std::string::npos) {
        return SettingsIcon::Display;
    }
    if (title.find("Controls") != std::string::npos || title.find("Button") != std::string::npos ||
        title.find("shortcut") != std::string::npos || title.find("Remap") != std::string::npos ||
        title.find(" stick ") != std::string::npos) {
        return SettingsIcon::Controller;
    }
    if (title.find("Power") != std::string::npos || title.find("power") != std::string::npos) {
        return SettingsIcon::Power;
    }
    if (title.find("Battery") != std::string::npos) {
        return SettingsIcon::Battery;
    }
    if (title.find("Sleep") != std::string::npos || title.find("sleep") != std::string::npos) {
        return SettingsIcon::Sleep;
    }
    if (title == "Preview sound") {
        return SettingsIcon::Play;
    }
    if (title == "Menu effects" || title == "Effects volume") {
        return SettingsIcon::Volume;
    }
    if (title.find("Sound") != std::string::npos || title.find("Volume") != std::string::npos ||
        title.find("Mute") != std::string::npos || title.find("mute") != std::string::npos) {
        return SettingsIcon::Volume;
    }
    if (title.find("Shader") != std::string::npos || title.find("shader") != std::string::npos) {
        return SettingsIcon::Shader;
    }
    if (title.find("Library") != std::string::npos || title.find("Emulator") != std::string::npos ||
        title.find("emulator") != std::string::npos || title == "Game options") {
        return SettingsIcon::Cartridge;
    }
    if (title.find("Wi-Fi") != std::string::npos || title.find("network") != std::string::npos ||
        title.find("Connectivity") != std::string::npos) {
        return SettingsIcon::Wifi;
    }
    if (title.find("Timezone") != std::string::npos || title.find("clock") != std::string::npos) {
        return SettingsIcon::Clock;
    }
    if (title.find("Password") != std::string::npos || title.find("Sign in") != std::string::npos) {
        return SettingsIcon::Key;
    }
    if (title.find("Username") != std::string::npos || title.find("information") != std::string::npos ||
        title.find("address") != std::string::npos || title.find("report") != std::string::npos ||
        title.find("firmware") != std::string::npos || title.find("Kernel") != std::string::npos ||
        title.find("build") != std::string::npos) {
        return SettingsIcon::Info;
    }
    if (title.find("artwork") != std::string::npos || title.find("Artwork") != std::string::npos ||
        title.find("ScreenScraper") != std::string::npos) {
        return SettingsIcon::Art;
    }
    if (title.find("load") != std::string::npos || title.find("Load") != std::string::npos) {
        return SettingsIcon::Load;
    }
    if (title.find("save") != std::string::npos || title.find("Save") != std::string::npos) {
        return SettingsIcon::Save;
    }
    if (title.find("Favourite") != std::string::npos) {
        return SettingsIcon::Heart;
    }
    if (title.find("Restart") != std::string::npos || title.find("Refresh") != std::string::npos ||
        title.find("previous") != std::string::npos || title.find("recovery") != std::string::npos) {
        return SettingsIcon::Refresh;
    }
    if (title.find("Return") != std::string::npos || title.find("home") != std::string::npos ||
        title.find("Boot") != std::string::npos || title == "Touch to continue") {
        return SettingsIcon::Home;
    }
    if (title.find("Resume") != std::string::npos || title.find("playing") != std::string::npos) {
        return SettingsIcon::Play;
    }
    if (title.find("Typeface") != std::string::npos) {
        return SettingsIcon::Type;
    }
    if (title.find("Animations") != std::string::npos) {
        return SettingsIcon::Spark;
    }
    if (title.find("Touch") != std::string::npos) {
        return SettingsIcon::Touch;
    }
    if (title.find("Clear") != std::string::npos || title.find("space") != std::string::npos) {
        return SettingsIcon::Trash;
    }
    if (title.find("Sign out") != std::string::npos) {
        return SettingsIcon::Logout;
    }
    if (title.find("Fast") != std::string::npos) {
        return SettingsIcon::Fast;
    }
    if (title.find("3D") != std::string::npos || title.find("Frameskip") != std::string::npos) {
        return SettingsIcon::Sliders;
    }
    return SettingsIcon::System;
}

inline std::string settings_row_hint(const std::string& title) {
    if (title == "Profile") {
        return "Where this layout applies";
    }
    if (title == "Button layout") {
        return "Start with a familiar layout";
    }
    if (title == "Home shortcut") {
        return "Your menu shortcut";
    }
    if (title == "Shortcut action") {
        return "What the shortcut opens";
    }
    if (title == "Use default controls") {
        return "Follow your default button layout";
    }
    if (title == "Restore defaults") {
        return "Return to the original button layout";
    }
    if (title.rfind("Left stick ", 0) == 0 || title.rfind("Right stick ", 0) == 0) {
        return "For games without a stick: N64 and PSP keep it";
    }
    if (title == "Power mode") {
        return "Balance battery life and speed";
    }
    if (title == "Menu idle sleep") {
        return "Rest after a period of inactivity";
    }
    if (title == "Sleep on lid close") {
        return "Close the handheld to sleep";
    }
    if (title == "Dim when idle") {
        return "Lower the screens until you press a button";
    }
    if (title == "Sleep timer in games") {
        return "Sleep a game nobody is playing";
    }
    if (title == "Battery percentage") {
        return "Show the charge in the status bar";
    }
    if (title == "Restart") {
        return "Turn the handheld off and on again";
    }
    if (title == "Artwork & ScreenScraper") {
        return "Box art, titles and game details";
    }
    if (title == "Starting games") {
        return "Continue where you left off, start over, or ask";
    }
    if (title == "When a game starts") {
        return "Every system without its own choice below";
    }
    if (title == "Save when you leave") {
        return "Keep a checkpoint when returning home";
    }
    if (title == "Default shader") {
        return "Preview and choose your screen style";
    }
    if (title == "Favourite") {
        return "Keep this game in Favourites";
    }
    if (title == "Shader") {
        return "A screen style for this cartridge";
    }
    if (title == "Controls") {
        return "Buttons and the game menu shortcut";
    }
    if (title == "Files") {
        return "Games, saves and music on the card";
    }
    if (title == "Home layout") {
        return "A carousel, or the DSi's column with your last game on top";
    }
    if (title == "Background") {
        return "Plain, or the DSi's ruled grid behind every screen";
    }
    if (title == "Touch gestures") {
        return "Swipe up from the bottom for Home, in from a side for Back";
    }
    if (title == "Time of day") {
        return "Colours and menu music follow the clock: warmer evenings, quieter nights";
    }
    if (title == "Timezone") {
        return "Your local time and date";
    }
    if (title == "Time format") {
        return "24-hour or 12-hour clock";
    }
    if (title == "Date format") {
        return "How dates appear in the status bar";
    }
    if (title == "Device information") {
        return "Build, storage and device address";
    }
    if (title == "Updates & recovery") {
        return "Manage builds and temporary files";
    }
    if (title == "Return to stock") {
        return "Open the Anbernic menu";
    }
    if (title == "Touch to continue") {
        return "Show a start screen; tap or press A to go on";
    }
    if (title == "Resume after power off") {
        return "Reopen the game you powered off from";
    }
    if (title == "Available networks") {
        return "Find and connect to a nearby network";
    }
    if (title == "Refresh connection") {
        return "Check the current connection";
    }
    if (title == "Bluetooth") {
        return "Controllers and other Bluetooth devices";
    }
    if (title == "Bluetooth devices") {
        return "Find, pair and connect a nearby device";
    }
    if (title == "USB data transfer") {
        return "Files and SSH by cable; charging always works";
    }
    if (title == "Use previous build") {
        return "Restore the last installed RGDS build";
    }
    if (title == "Local wireless") {
        return "Play with another RG DS on your Wi-Fi";
    }
    if (title == "Online play") {
        return "Play Nintendo WFC games online";
    }
    if (title == "Clear temporary cache") {
        return "Free space while keeping your saves";
    }
    if (title == "Save device report") {
        return "Save a report for troubleshooting";
    }
    if (title == "3D resolution") {
        return "Choose native or a sharper 3D image";
    }
    if (title == "Threaded 3D") {
        return "Use an additional rendering thread";
    }
    if (title == "Frameskip") {
        return "Reduce rendering work when needed";
    }
    if (title == "Save & restart") {
        return "Save your checkpoint and restart";
    }
    if (title == "Play together") {
        return "Local wireless and online play for this game";
    }
    if (title == "Leave session") {
        return "Play on alone or return home";
    }
    if (title == "Restart game") {
        return "Start again from the game's own save";
    }
    if (title == "Play now") {
        return "Start the game with these settings";
    }
    if (title == "Screenshot") {
        return "Save the game behind this menu to the Album";
    }
    return {};
}

// The symbols as strokes in their 24-unit square: every shape below is straight lines (a circle is 40 of them), handed
// to `line` in those units. draw_settings_icon gives them their weight.
template <class Line> inline void trace_settings_icon(SettingsIcon icon, Line&& line) {
    auto path = [&](std::initializer_list<std::pair<float, float>> points) {
        auto a = points.begin();
        for (auto b = a + 1; b != points.end(); ++b) {
            line(a->first, a->second, b->first, b->second);
            a = b;
        }
    };
    auto box = [&](float ax, float ay, float bx, float by) {
        path({{ax, ay}, {bx, ay}, {bx, by}, {ax, by}, {ax, ay}});
    };
    auto circle = [&](float ox, float oy, float radius, float start = 0, float end = 360) {
        for (int i = 0; i < 40; i++) {
            float a = (start + (end - start) * i / 40) * .0174532925f,
                  b = (start + (end - start) * (i + 1) / 40) * .0174532925f;
            line(ox + std::cos(a) * radius, oy + std::sin(a) * radius, ox + std::cos(b) * radius,
                 oy + std::sin(b) * radius);
        }
    };
    switch (icon) {
    case SettingsIcon::Display:
        box(4, 2, 20, 10);
        box(4, 14, 20, 22);
        line(9, 18, 15, 18);
        break;
    case SettingsIcon::Library:
    case SettingsIcon::Cartridge:
        path({{5, 3}, {17, 3}, {20, 6}, {20, 22}, {4, 22}, {4, 3}, {5, 3}});
        box(8, 6, 16, 12);
        for (int i = 7; i < 18; i += 3) {
            line(i, 18, i, 21);
        }
        break;
    case SettingsIcon::Shutdown:
    case SettingsIcon::Power:
        circle(12, 13, 8, -45, 225);
        line(12, 2, 12, 13);
        break;
    case SettingsIcon::Volume:
        path({{3, 9}, {7, 9}, {12, 5}, {12, 19}, {7, 15}, {3, 15}, {3, 9}});
        circle(12, 12, 6, -50, 50);
        circle(12, 12, 10, -50, 50);
        break;
    case SettingsIcon::Wifi:
        circle(12, 21, 17, 235, 305);
        circle(12, 21, 12, 235, 305);
        circle(12, 21, 7, 235, 305);
        circle(12, 21, 1);
        break;
    case SettingsIcon::System:
        box(4, 4, 20, 20);
        for (int i = 8; i < 18; i += 4) {
            line(i, 1, i, 4);
            line(i, 20, i, 23);
            line(1, i, 4, i);
            line(20, i, 23, i);
        }
        box(8, 8, 16, 16);
        break;
    case SettingsIcon::Controller:
        path({{6, 6}, {18, 6}, {21, 9}, {23, 19}, {20, 21}, {15, 17}, {9, 17}, {4, 21}, {1, 19}, {3, 9}, {6, 6}});
        line(5, 11, 11, 11);
        line(8, 8, 8, 14);
        circle(17, 10, 1);
        circle(20, 13, 1);
        break;
    case SettingsIcon::Sun:
        circle(12, 12, 5);
        for (int i = 0; i < 8; i++) {
            float a = i * .78539816f;
            line(12 + std::cos(a) * 8, 12 + std::sin(a) * 8, 12 + std::cos(a) * 11, 12 + std::sin(a) * 11);
        }
        break;
    case SettingsIcon::Moon:
        circle(12, 12, 9, 20, 280);
        circle(17, 7, 8, 105, 195);
        line(14, 3, 20, 5);
        line(20, 5, 22, 12);
        break;
    case SettingsIcon::Type:
        path({{3, 20}, {9, 4}, {15, 20}});
        line(5, 14, 13, 14);
        line(16, 10, 22, 10);
        line(19, 10, 19, 20);
        break;
    case SettingsIcon::Spark:
        path({{12, 2}, {15, 9}, {22, 12}, {15, 15}, {12, 22}, {9, 15}, {2, 12}, {9, 9}, {12, 2}});
        break;
    case SettingsIcon::Shader:
        box(3, 3, 21, 21);
        for (int i = 8; i < 20; i += 5) {
            line(i, 3, i, 21);
            line(3, i, 21, i);
        }
        circle(18, 6, 3);
        break;
    case SettingsIcon::Heart:
        path({{12, 21}, {3, 13}, {2, 8}, {5, 4}, {9, 4}, {12, 7}, {15, 4}, {19, 4}, {22, 8}, {21, 13}, {12, 21}});
        break;
    case SettingsIcon::Save:
        path({{3, 3}, {17, 3}, {21, 7}, {21, 21}, {3, 21}, {3, 3}});
        box(7, 3, 16, 10);
        box(7, 15, 17, 21);
        line(13, 5, 13, 8);
        break;
    case SettingsIcon::Load:
        line(12, 2, 12, 15);
        path({{7, 10}, {12, 15}, {17, 10}});
        path({{3, 15}, {3, 21}, {21, 21}, {21, 15}});
        break;
    case SettingsIcon::Play:
        path({{7, 3}, {21, 12}, {7, 21}, {7, 3}});
        break;
    case SettingsIcon::Home:
        path({{2, 11}, {12, 2}, {22, 11}});
        path({{5, 9}, {5, 22}, {19, 22}, {19, 9}});
        box(10, 15, 14, 22);
        break;
    case SettingsIcon::Restart:
    case SettingsIcon::Refresh:
        circle(12, 12, 8, -45, 230);
        path({{15, 4}, {20, 4}, {20, 9}});
        path({{9, 20}, {4, 20}, {4, 15}});
        break;
    case SettingsIcon::Back:
        path({{10, 5}, {3, 12}, {10, 19}});
        line(3, 12, 22, 12);
        break;
    case SettingsIcon::Chevron:
        path({{8, 4}, {16, 12}, {8, 20}});
        break;
    case SettingsIcon::Clock:
        circle(12, 12, 9);
        path({{12, 6}, {12, 12}, {17, 15}});
        break;
    case SettingsIcon::Info:
        circle(12, 12, 9);
        line(12, 11, 12, 18);
        circle(12, 7, 1);
        break;
    case SettingsIcon::Key:
        circle(8, 8, 5);
        path({{12, 12}, {22, 22}, {22, 17}, {19, 17}, {19, 14}, {16, 14}});
        break;
    case SettingsIcon::Art:
        box(3, 3, 21, 21);
        circle(16, 8, 2);
        path({{3, 17}, {9, 10}, {15, 17}, {18, 13}, {21, 17}});
        break;
    case SettingsIcon::Check:
        path({{4, 12}, {9, 17}, {21, 5}});
        break;
    case SettingsIcon::Touch:
        path({{9, 19},
              {6, 12},
              {8, 11},
              {11, 14},
              {11, 4},
              {14, 4},
              {14, 11},
              {18, 11},
              {20, 13},
              {18, 22},
              {11, 22},
              {9, 19}});
        circle(12, 5, 5, 190, 350);
        break;
    case SettingsIcon::Battery:
        box(3, 6, 20, 18);
        line(23, 10, 23, 14);
        for (int i = 6; i < 18; i += 4) {
            line(i, 9, i, 15);
        }
        break;
    case SettingsIcon::Sleep:
        path({{3, 5}, {9, 5}, {3, 11}, {9, 11}});
        path({{12, 12}, {21, 12}, {12, 21}, {21, 21}});
        break;
    case SettingsIcon::Trash:
        line(3, 6, 21, 6);
        path({{6, 6}, {7, 22}, {17, 22}, {18, 6}});
        path({{9, 6}, {9, 2}, {15, 2}, {15, 6}});
        line(10, 10, 10, 18);
        line(14, 10, 14, 18);
        break;
    case SettingsIcon::Logout:
        path({{10, 3}, {3, 3}, {3, 21}, {10, 21}});
        line(9, 12, 22, 12);
        path({{17, 7}, {22, 12}, {17, 17}});
        break;
    case SettingsIcon::Fast:
        path({{2, 5}, {11, 12}, {2, 19}, {2, 5}});
        path({{13, 5}, {22, 12}, {13, 19}, {13, 5}});
        break;
    case SettingsIcon::Sliders:
        for (int i = 6; i < 22; i += 6) {
            line(3, i, 21, i);
        }
        circle(8, 6, 2);
        circle(17, 12, 2);
        circle(10, 18, 2);
        break;
    // The accessibility contrast symbol: a ring with its right half filled.
    case SettingsIcon::Contrast:
        circle(12, 12, 9);
        for (float i = 12; i <= 20.5f; i += .5f) {
            float h = std::sqrt(std::max(0.f, 81 - (i - 12) * (i - 12)));
            line(i, 12 - h, i, 12 + h);
        }
        break;
    // A handheld between two zig-zag shake lines.
    case SettingsIcon::Folder:
        path({{3, 6}, {3, 4}, {9, 4}, {11, 6}, {21, 6}, {21, 20}, {3, 20}, {3, 6}});
        line(3, 9, 21, 9);
        break;
    // A camera: its body with the bump on top, and the lens.
    case SettingsIcon::Camera:
        path({{2.5f, 8}, {7, 8}, {9, 5}, {15, 5}, {17, 8}, {21.5f, 8}, {21.5f, 20}, {2.5f, 20}, {2.5f, 8}});
        circle(12, 14, 3.8f);
        break;
    // Two people, one a step behind the other.
    case SettingsIcon::People:
        circle(9, 8.5f, 3.5f);
        circle(9, 21, 6.5f, 180, 360);
        circle(16.5f, 7.5f, 3);
        circle(16.5f, 18, 5.5f, 250, 360);
        break;
    // An open book: two pages on a spine.
    case SettingsIcon::Book:
        path({{12, 7}, {8, 4}, {3, 5}, {3, 19}, {8, 18}, {12, 21}, {16, 18}, {21, 19}, {21, 5}, {16, 4}, {12, 7}});
        line(12, 7, 12, 21);
        break;
    case SettingsIcon::Music:
        line(9, 5, 9, 17);
        line(19, 3, 19, 15);
        line(9, 5, 19, 3);
        line(9, 8, 19, 6);
        circle(6.5f, 17.5f, 2.6f);
        circle(16.5f, 15.5f, 2.6f);
        break;
    case SettingsIcon::Vibrate:
        box(8, 3, 16, 21);
        line(11, 18, 13, 18);
        path({{4, 7}, {2, 9.5f}, {4, 12}, {2, 14.5f}, {4, 17}});
        path({{20, 7}, {22, 9.5f}, {20, 12}, {22, 14.5f}, {20, 17}});
        break;
    // PictoChat: a speech bubble with a hand-drawn stroke inside it.
    case SettingsIcon::Chat:
        path({{3, 3}, {21, 3}, {21, 16}, {10, 16}, {5, 21}, {6, 16}, {3, 16}, {3, 3}});
        path({{7, 9}, {9, 6}, {11, 12}, {13, 6}, {15, 12}, {17, 8}});
        break;
    case SettingsIcon::Palette:
        path({{12, 3},
              {6, 4},
              {3, 9},
              {3, 15},
              {7, 20},
              {12, 21},
              {14, 19},
              {13, 16},
              {15, 14},
              {19, 15},
              {21, 12},
              {20, 7},
              {16, 4},
              {12, 3}});
        circle(8, 9, 1.5f);
        circle(12, 7, 1.5f);
        circle(16, 9, 1.5f);
        circle(8, 14, 1.5f);
        break;
    }
}

// The symbols' textures, white on clear at whole panel pixels, by renderer, symbol and size in pixels.
inline std::map<std::tuple<SDL_Renderer*, int, int>, SDL_Texture*>& settings_icon_textures() {
    static std::map<std::tuple<SDL_Renderer*, int, int>, SDL_Texture*> textures;
    return textures;
}

// With the renderers they belong to: a new renderer can come back at the same address.
inline void settings_icon_textures_drop(Sdl& s) {
    for (auto& entry : settings_icon_textures()) {
        if (entry.second) {
            s.DestroyTexture(entry.second);
        }
    }
    settings_icon_textures().clear();
}

// One symbol `px` panel pixels square: each pixel as much ink as a 2-unit stroke covers of it (its distance to the
// nearest line), so edges are smooth and a stroke is as heavy as the status bar's pictures at any size. The old
// drawing stacked 1-pixel lines: 1 pixel wide up to 25 px, jagged on the RG DS and uneven on the Plus (2026-11-29).
inline SDL_Texture* settings_icon_texture(Sdl& s, SDL_Renderer* r, SettingsIcon icon, int px) {
    auto& textures = settings_icon_textures();
    const auto key = std::make_tuple(r, int(icon), px);
    if (auto found = textures.find(key); found != textures.end()) {
        return found->second;
    }

    struct Segment {
        float ax, ay, dx, dy, length2;
    };

    std::vector<Segment> segments;
    trace_settings_icon(icon, [&](float ax, float ay, float bx, float by) {
        segments.push_back({ax, ay, bx - ax, by - ay, (bx - ax) * (bx - ax) + (by - ay) * (by - ay)});
    });
    const float unit = px / 24.f;                  // panel pixels per icon unit
    const float half = std::max(.8f, unit) / unit; // half the stroke, in units: 2 units, never under 1.6 pixels
    SDL_Surface* surface = s.CreateRGBSurfaceWithFormat(0, px, px, 32, SDL_PIXELFORMAT_ARGB8888);
    SDL_Texture* texture = nullptr;
    if (surface) {
        for (int j = 0; j < px; j++) {
            auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(surface->pixels) + j * surface->pitch);
            for (int i = 0; i < px; i++) {
                const float x = (i + .5f) / unit, y = (j + .5f) / unit;
                float nearest = 1e9f;
                for (const auto& g : segments) {
                    const float t =
                        g.length2 > 0 ? std::clamp(((x - g.ax) * g.dx + (y - g.ay) * g.dy) / g.length2, 0.f, 1.f) : 0;
                    const float ex = x - g.ax - t * g.dx, ey = y - g.ay - t * g.dy;
                    nearest = std::min(nearest, ex * ex + ey * ey);
                }
                const float cover = std::clamp((half - std::sqrt(nearest)) * unit + .5f, 0.f, 1.f);
                row[i] = uint32_t(std::lround(cover * 255)) << 24 | 0xffffffu;
            }
        }
        texture = s.CreateTextureFromSurface(r, surface);
        s.FreeSurface(surface);
        if (texture) {
            s.SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        }
    }
    textures.emplace(key, texture);
    return texture;
}

inline void draw_settings_icon(Sdl& s, SDL_Renderer* renderer, SettingsIcon icon, int cx, int cy, int size, Color ink) {
    const float k = panel_scale(s, renderer);
    const int px = std::clamp(int(std::lround(size * k)), 4, 512);
    SDL_Texture* texture = settings_icon_texture(s, renderer, icon, px);
    if (!texture) {
        return;
    }
    s.SetTextureColorMod(texture, ink.r, ink.g, ink.b);
    s.SetTextureAlphaMod(texture, 255);
    // On whole panel pixels, the symbol's centre where the old drawing had it: a copy, never a resample.
    const float left = std::round(cx * k - px / 2.f) / k, top = std::round(cy * k - px / 2.f) / k;
    const SDL_FRect to{left, top, px / k, px / k};
    s.RenderCopyF(renderer, texture, nullptr, &to);
}
}
