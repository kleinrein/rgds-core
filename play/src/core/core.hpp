// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS Play: one player for every system that is not the DS.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace play {

// The pad as the player holds it, whatever the system. The first ten bits are
// the GBA's own key bits, so the GBA core passes them straight through; other
// systems map these to theirs.
enum Button : uint32_t {
    A = 1u << 0,
    B = 1u << 1,
    Select = 1u << 2,
    Start = 1u << 3,
    Right = 1u << 4,
    Left = 1u << 5,
    Up = 1u << 6,
    Down = 1u << 7,
    R = 1u << 8,
    L = 1u << 9,
    X = 1u << 10,
    Y = 1u << 11,
    L2 = 1u << 12,
    R2 = 1u << 13,
};

// Pixels are 32-bit words whose bytes are R, G, B, X in memory (mGBA's own
// order, SDL_PIXELFORMAT_ABGR8888 on a little-endian machine).
struct Picture {
    const uint32_t* px = nullptr;
    int w = 0, h = 0, stride = 0; // stride in pixels

    uint32_t at(int x, int y) const { return px[static_cast<size_t>(y) * stride + x]; }
};

inline uint32_t rgb_to_px(uint32_t rgb) {
    return ((rgb >> 16) & 0xFF) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16) | 0xFF000000u;
}

inline uint32_t px_to_rgb(uint32_t px) {
    return ((px & 0xFF) << 16) | (px & 0xFF00) | ((px >> 16) & 0xFF);
}

// One cheat: its code text as libretro's cheat files (.cht) write it (GameShark, Game Genie, Action Replay,
// "+" or spaces between the parts), switched on or off.
struct CheatCode {
    std::string name, description, code;
    bool on = false;
};

// One running game. The companion screen asks for a shadow(): a silent copy of
// the same game that it can load the live game's state into and play on its
// own, without ever touching the game being played.
class Core {
public:
    virtual ~Core() = default;
    virtual const char* system() const = 0; // "gba", "gb", "gbc"
    virtual std::string game_code() const = 0;
    virtual std::string header_title() const = 0;

    // More names a profile may know the game by: a game that is a folder of files (ScummVM) by those files' names.
    virtual std::vector<std::string> other_codes() const { return {}; }

    // The game has quit by itself (ScummVM's Quit): nothing more will happen.
    virtual bool finished() const { return false; }

    // The core's own menu is over the game (ScummVM's, drawn at the game's size).
    virtual bool menu_over_game() const { return false; }

    virtual double frame_rate() const = 0;

    virtual void run_frame(uint32_t buttons) = 0;

    // Whether the player runs the game faster than its own speed, for a core that waits by itself (PPSSPP).
    virtual void set_fast_forward(bool on) { (void)on; }

    // The sticks for the next run_frame, -32768..32767 each, right and down
    // positive (libretro's convention). Only systems with a stick read them.
    virtual void set_sticks(int16_t lx, int16_t ly, int16_t rx, int16_t ry) { (void)lx, (void)ly, (void)rx, (void)ry; }

    virtual Picture picture() const = 0;

    // A stereo system's second picture (the Virtual Boy's right eye; picture() is then the left one), the same size
    // as picture(); px null for every other system.
    virtual Picture other_eye() const { return {}; }

    // A GPU-drawing core's frames straight into this GL texture of the given size, in a context shared with the core's
    // (0: none): nothing is read back, and picture() then has only the right size. drew_gl_target answers for the
    // latest frame; a frame that does not fit is read back as usual.
    virtual void set_gl_target(unsigned texture, int w, int h) { (void)texture, (void)w, (void)h; }

    virtual bool drew_gl_target() const { return false; }

    // How many new pictures the core has given (a repeated one is not counted). 0: this core does not count them.
    virtual uint64_t pictures() const { return 0; }

    // The pointer the player draws over the picture (Flash): where its tip is in the picture's pixels, and whether
    // it shows. Asking says the player draws it, so the core no longer draws it into its pictures.
    virtual bool pointer(int& x, int& y) {
        (void)x, (void)y;
        return false;
    }

    // A core whose frames went straight into a GL texture reads its latest frame back into picture() once (the game
    // being left: its last frame for the launcher). False when there was nothing to read; picture() is then as it was.
    virtual bool read_back_latest() { return false; }

    // A light gun aimed by touch (the NES Zapper): on, the second port is the gun; set_pointer aims it at a pixel
    // of picture() (-1: off the screen) with the trigger down or up. False when the system has none.
    virtual bool set_lightgun(bool on) {
        (void)on;
        return false;
    }

    virtual void set_pointer(int x, int y, bool pressed) { (void)x, (void)y, (void)pressed; }

    // A mouse moved by touch (the SNES Mouse, for Mario Paint): on, the first port is the mouse, and set_pointer
    // says where the finger is; the mouse moves the game's cursor there, then holds its left button while the
    // finger is down. set_mouse_cursor tells it where the game draws its cursor (-1: unknown, the mouse counts
    // its own moves). A and B are the left and right buttons, the D-pad nudges the cursor. False when none.
    virtual bool set_mouse(bool on) {
        (void)on;
        return false;
    }

    virtual void set_mouse_cursor(int x, int y) { (void)x, (void)y; }

    // A PC's mouse moved like a laptop's touch pad (DOS): dx, dy the finger's motion since the last call, in the
    // second screen's pixels, given to the core as the next frame's mouse motion; the buttons held from the next frame.
    // False when the system has no such mouse.
    virtual bool move_pad_mouse(int dx, int dy, bool left, bool right) {
        (void)dx, (void)dy, (void)left, (void)right;
        return false;
    }

    // A key of the system's own keyboard (libretro's RETROK_ codes) down or up, from the next frame on.
    virtual void set_key(unsigned key, bool down) { (void)key, (void)down; }

    // The controller's keypad (ColecoVision, Intellivision), held from the next frame on: bit i is the key at place i,
    // read across the pad (1 2 3, 4 5 6, 7 8 9, then * 0 # or Clear 0 Enter). False when the core has no such hook.
    virtual bool set_keypad(unsigned mask) {
        (void)mask;
        return false;
    }

    // The Sega Pico's pen, in the 320 x 224 of a storyware page (storyware) or of the drawing pad, on the surface
    // (down) or lifted; and the page the storyware book is open at, 0-6 (-1: no Pico). False without the hook.
    virtual bool set_pico_pen(int x, int y, bool down, bool storyware) {
        (void)x, (void)y, (void)down, (void)storyware;
        return false;
    }

    virtual int pico_page() const { return -1; }

    // Buttons a touch panel holds besides the pad's (the Atari 2600's console switches), as libretro's
    // RETRO_DEVICE_ID_JOYPAD_* bits (L3 and R3 included, which the pad has none of). False when not a libretro core.
    virtual bool set_panel_buttons(uint32_t retro_mask) {
        (void)retro_mask;
        return false;
    }

    virtual void set_pico_page(int page) { (void)page; }

    // Writes the game's own saves now where the core keeps them itself (Flash's SharedObjects), before the player is
    // parked behind Home. False: nothing of the kind.
    virtual bool flush_saves() { return false; }

    // The screen of the memory unit (VMU) in the Dreamcast controller's first slot: 48 x 32 dots into dots (when not
    // null), 1 where a dot is dark. Returns when the game last drew it, 0 if it never has or the core has no hook.
    virtual uint64_t vmu_screen(uint8_t* dots) const {
        (void)dots;
        return 0;
    }

    // The game file the owner chose (the archive when it was packed), for pictures kept beside it.
    virtual std::string game_file() const { return {}; }

    // The file the core itself opened (a packed game once unpacked), for RetroAchievements to identify the game by.
    virtual std::string content_path() const { return {}; }

    // RetroAchievements: up to `size` bytes from `address` of the system's memory as rcheevos lays it out for
    // `console` (rc_consoles.h, rc_console_memory_regions); how many were read, 0 where nothing is there.
    virtual uint32_t achievement_memory(uint32_t console, uint32_t address, uint8_t* buffer, uint32_t size) {
        (void)console, (void)address, (void)buffer, (void)size;
        return 0;
    }

    // The disks of a game on several (an .m3u): how many, which is in the drive, and another put in. 0: none to swap.
    virtual int disk_count() { return 0; }

    virtual int disk_index() { return 0; }

    virtual void set_disk(int index) { (void)index; }

    // What the pad is to a machine that takes it several ways: a Spectrum's joystick interfaces (Kempston, Sinclair,
    // Cursor), the Commodore 64's two ports. Their names, which is in use, another chosen (live). None: one way only.
    virtual std::vector<std::string> joysticks() const { return {}; }

    virtual int joystick() const { return 0; }

    virtual void set_joystick(int index) { (void)index; }

    // How much of the last frame the cartridge's rumble motor was on, 0-1: Game
    // Boy rumble cartridges (MBC5), Game Boy Advance ones (Drill Dozer, WarioWare:
    // Twisted!). 0 for every other game, and always for a shadow.
    virtual float rumble() const { return 0; }

    // A game still coming in from its tape or VICE still typing LOAD: a state now wouldn't resume, so
    // it isn't kept. Asked before a checkpoint.
    virtual bool still_loading() const { return false; }

    virtual bool save_state(std::vector<uint8_t>& out) = 0;
    virtual bool load_state(const std::vector<uint8_t>& in) = 0;

    // Bytes of the game's ROM from `offset` (fewer at its end), in the system's own order whatever the file's: an
    // N64 dump may be stored byte-swapped. False when the player can't read them.
    virtual bool read_rom(uint32_t offset, uint32_t size, std::vector<uint8_t>& out) {
        (void)offset, (void)size, (void)out;
        return false;
    }

    // Side-effect-free reads of the bus (RAM, I/O as last written).
    virtual uint32_t peek(uint32_t address, int size) = 0;

    // The same from one bank of banked memory, whatever the game has mapped
    // now: a Game Boy cartridge's ROM bank at 4000-7FFF, a Game Boy Color's
    // work RAM bank at D000-DFFF. -1: as mapped.
    virtual uint32_t peek_bank(uint32_t address, int bank, int size) {
        (void)bank;
        return peek(address, size);
    }

    // A byte written straight into memory (bank -1: as mapped), for test tools
    // that set a scene up (play-shot --drive's poke); the player never writes.
    virtual void poke8(uint32_t address, int bank, uint8_t value) {
        (void)address;
        (void)bank;
        (void)value;
    }

    virtual size_t audio(int16_t* stereo, size_t max_frames) = 0;
    virtual unsigned audio_rate() const = 0;

    // Battery save as the game last flushed it. `revision` changes each time
    // the game finishes writing its save (mGBA's settle-then-sync point).
    virtual std::vector<uint8_t> battery() const = 0;
    virtual uint64_t battery_revision() const = 0;

    // A shadow's battery memory set to the live game's (some games read it as
    // they draw: the European Oracles keep their language there). Memory only:
    // a shadow never writes a save file.
    virtual void restore_battery(const std::vector<uint8_t>& bytes) { (void)bytes; }

    // The whole cheat list, with each code's state: called when the game starts and after every change, on the
    // game thread between frames. False when the core has no cheats (or none could be read).
    virtual bool apply_cheats(const std::vector<CheatCode>& codes) {
        (void)codes;
        return false;
    }

    // Layers drawn: bits 0-3 BG0-3, bit 4 sprites (0x1F = everything).
    virtual void set_layers(unsigned mask) = 0;

    // Game Boy screens (core/mgba_gb.h): whether the game runs on the Game Boy
    // Color (its own colours), and for an original Game Boy game the Game Boy
    // Color's colours for it instead of four greys. Display only; shadows made
    // afterwards draw the same.
    virtual bool colour_hardware() const { return false; }

    virtual void set_gbc_colours(bool on) { (void)on; }

    // HUD split: the BG layers in bg_mask (bit 0 = BG0) and the sprites of
    // priority sprite_priority (-1: none) are drawn into hud() instead of the
    // game picture, from the next frame. Display only: the game's state is
    // the same either way. False when the core can't split.
    virtual bool hud_split(bool on, unsigned bg_mask, int sprite_priority) {
        (void)on, (void)bg_mask, (void)sprite_priority;
        return false;
    }

    // Sprites that are HUD by their first tile (lo..hi) and priority (-1: any),
    // as well as sprite_priority's; set before hud_split(true).
    struct ObjRule {
        int lo = 0, hi = 1023, priority = -1;
    };

    virtual void hud_objects(const std::vector<ObjRule>& rules) { (void)rules; }

    // While split, no colour effect inside these windows (bit 0 WIN0, bit 1 WIN1).
    virtual void hud_window_effects_off(unsigned windows) { (void)windows; }

    // The HUD as last drawn; pixels equal to hud_key() (low 24 bits) are empty.
    virtual Picture hud() const { return {}; }

    virtual uint32_t hud_key() const { return 0; }

    // A silent copy for the companion: no audio, no battery file, its own
    // memory. Null when the core cannot make one.
    virtual std::unique_ptr<Core> shadow() const = 0;

    // The Super Nintendo's Mode 7 as the last frame drew it, for a picture
    // larger than the game's (Super Mario Kart's road under the race view):
    // each scanline's matrix A, B, C, D, centre X, Y and scroll H, V (240 x 8),
    // the palette (256 BGR555) and video memory (64 KiB), and the scanline the
    // picture's first row shows. False when the core keeps none of it. Where
    // the core's layout is known, OBJSEL too: the sprites' name base and second
    // table (byte addresses in video memory) and their size pair.
    struct Mode7 {
        const int16_t* lines = nullptr;
        const uint16_t* palette = nullptr;
        const uint8_t* vram = nullptr;
        int first_line = 0;
        bool objsel = false;
        int obj_base = 0, obj_second = 0, obj_sizes = 0;
    };

    virtual bool mode7(Mode7& out) const {
        (void)out;
        return false;
    }

    // The Mega Drive's video memory as the core holds it, for a companion that draws from the tile planes instead
    // of the picture (mosaic `source = plane`): video RAM as 16-bit words in the host's order, the 64 colours
    // (0000BBB0GGG0RRR0), the vertical scroll words and the VDP's registers. false when the core does not export it.
    struct MdVideo {
        const uint16_t* vram = nullptr;  // 0x8000 words
        const uint16_t* cram = nullptr;  // 0x40
        const uint16_t* vsram = nullptr; // 0x40
        const uint8_t* reg = nullptr;    // 0x20
    };

    virtual bool md_video(MdVideo& out) const {
        (void)out;
        return false;
    }
};

// A banked address ("1C:590D": ROM bank 1C; "1:DCD7": work RAM bank 1), as
// profiles write them, in one number: bit 31 set, the bank in bits 16-23.
constexpr uint32_t banked_flag = 0x80000000u;

constexpr uint32_t banked(int bank, uint32_t address) {
    return banked_flag | (uint32_t(bank & 0xFF) << 16) | (address & 0xFFFF);
}

// Reads a plain or banked address.
inline uint32_t peek_address(Core& core, uint32_t address, int size) {
    if (!(address & banked_flag)) {
        return core.peek(address, size);
    }
    return core.peek_bank(address & 0xFFFF, int((address >> 16) & 0xFF), size);
}

// ROM bytes are shared read-only between the live core and its shadows.
using RomBytes = std::shared_ptr<const std::vector<uint8_t>>;

struct OpenResult {
    std::unique_ptr<Core> core;
    std::string error;
};

// Reads .gba/.gb/.gbc, or the first ROM inside a .zip or .7z.
RomBytes read_rom(const std::string& path, std::string& error, std::string* inner_name = nullptr);
bool is_rom_name(const std::string& name);
// The game inside a .zip or .7z for a core that cannot open archives: the entry with the earliest of `extensions`
// (".cue" before ".bin"), unpacked with the archive's other files (a disc's tracks) into a folder of its own under
// `folder`. One game is kept there at a time and reused while the archive is unchanged. "" and `error` when the
// archive holds none.
std::string unpack_game(const std::string& archive, const std::vector<std::string>& extensions,
                        const std::string& folder, std::string& error);
OpenResult open_mgba(RomBytes rom, const std::string& name, const std::vector<uint8_t>& battery);
// A libretro core (core/libretro_core.cpp): `library` is the core's .so, `system` the system id the launcher
// knows the game by (nes, snes, md, ...), system_dir where the core finds BIOS files, save_dir its own files.
OpenResult open_libretro(const std::string& library, const std::string& rom_path, const std::string& system,
                         const std::string& system_dir, const std::string& save_dir,
                         const std::vector<uint8_t>& battery);

// A GLES context for libretro cores that draw with the GPU (the N64's GLideN64). The player makes one beside its
// panels' and the core draws into a framebuffer of its own, read back into picture() each frame (or copied by the GPU
// into the game panel's texture: Core::set_gl_target), so frames, shaders and states stay the same as for any other
// system. Without a host (play-shot, play-tests) such a core shows black.
struct GlHost {
    // The core's context current, made on first use at this GLES version; false when there can be none.
    bool (*begin)(int major, int minor) = nullptr;
    void (*end)() = nullptr; // the core's context released (the panels bind theirs again before drawing)
    void* (*proc)(const char* name) = nullptr;
};

void set_gl_host(const GlHost* host);
// Tears a GPU-drawing core down while its context still exists: before the player closes its windows.
void close_gpu_core();

} // namespace play
