#pragma once
#include "launcher/model.hpp"
#include "launcher/worlds.hpp"
#include "launcher/shaders.hpp"
#include "launcher/view_motion.hpp"
#include <array>
#include <charconv>
#include <optional>

namespace rgds {
enum class Page {
    Library,
    Settings,
    Appearance,
    Placeholder,
    Power,
    Display,
    LibraryOptions,
    Scraper,
    Keyboard,
    System,
    Timezone,
    Sound,
    QuickMenu,
    LeaveGame,
    Network,
    Wifi,
    DeviceInfo,
    Maintenance,
    Confirm,
    GameOptions,
    ShaderPicker,
    EmulatorOptions,
    ApplyShader,
    BootWarning,
    Startup,
    Controls,
    GameArtwork,
    Statistics,
    SaveGallery,
    Discover, // retired: Search and filters moved into the Filter sheet; the slot keeps stored page numbers
    RomSetup, // retired: Add your games; the slot keeps stored page numbers
    DSControls,
    Microphone,
    Motion,
    MenuSounds,
    Graphics,
    GameSwitcher,
    Colours,
    Cheats,
    // Appended: page numbers are stored in the launcher's state file.
    PlayGraphics,     // in-game Graphics for RG DS Play: game screen fit, second screen
    GameInfo,         // the selected game's facts, description and pictures (read-only)
    Haptics,          // Sound -> Vibration: menu haptics and game rumble, each with a strength
    PortFiles,        // Add game files: a port's own files, sent from a phone or computer (port_files_screen.hpp)
    DisplayOptions,   // Settings > Display: brightness, animations, touch indicator, home layout, touch gestures,
    Bluetooth,        // Connectivity > Bluetooth devices (RG DS OS); last so stored page numbers keep
    Homebrew,         // a system's pinned Homebrew shelf: free homebrew from our curated feed (homebrew_store.py)
    SystemDefaults,   // Library > System defaults: what a system's games share until a game says otherwise
    Welcome,          // setup on a new card, and Settings > System > Run setup again (welcome_screen.hpp)
    ProfilePicker,    // Who's playing?: at boot once there is more than one profile, and from Home
    Profiles,         // Settings > Profiles
    ProfileEdit,      // one profile: who it's for, names, picture, colour
    ProfileChoose,    // Adult or Kid, a picture, a colour or an age limit
    ProfileGames,     // a profile's games: what it sees, and approving what has no rating
    ProfileGameRules, // one game: who sees it
    PinPad,           // entering or choosing a PIN
    Achievements,     // Settings > Library > RetroAchievements: the switch and the account (runtime/achievements.py)
    Album,            // Home > Album: screenshots by game and date (album_screen.hpp, screenshots.py)
    Photo,            // Album > Photo mode: lenses, stamps, pen, frames and a date stamp (photo_screen.hpp)
    Files,            // Settings > Files: the card's folders (files_screen.hpp, runtime/files.py)
    Rewind,           // Game menu > Rewind: the game's moments, Cover Flow style (rewind_menu.hpp)
    Journal,          // Playtime > A: every sitting by day, unlocks and pictures beside it (journal_screen.hpp)
    KidHome,          // a Little kid profile's whole launcher: its games as big pictures (kid_home_screen.hpp)
    KidMenu,          // a Little kid's game menu: Play and Home, nothing else (kid_home_screen.hpp)
    PlayTogether,     // a DS game's local wireless and online play, with the live session (game_settings.hpp)
    BatteryHealth,    // Power > Battery health: charge, the last 24 hours, capacity and use (battery_screen.hpp)
    StartingGames, // Library > Starting games: continue, ask or start over, for every system and each one (start_screen.hpp)
    Nearby,        // Connectivity > Nearby: who may see you, befriending, your friends nearby (nearby_screen.hpp)
    Store,         // Home > Store: apps from our signed feed, by section (store_screen.hpp, runtime/app_store.py)
    StickCalibration, // Controls > Stick calibration: range and deadzones for both sticks (stick_screen.hpp)
    Passport,         // Playtime > X: the active player's stamp book
    GameAddons,       // Game options > Updates & mods, a 3DS game's (addons_screen.hpp)
};

// A tile the player put on Home (home_tiles.hpp). `target` is what it opens: a built-in's name, system:<id>,
// page:<Settings section> or game:<path>. A game keeps its system and title, so its tile is whole before the card is read.
struct HomePin {
    std::string target, name, system, title;

    static bool built_in(const std::string& target) {
        static const std::array<const char*, 9> names = {"settings", "games", "favourites", "recents", "resume",
                                                         "chat",     "media", "album",      "apps"};
        return std::find(names.begin(), names.end(), target) != names.end();
    }

    bool valid() const {
        for (const auto* text : {&target, &name, &system, &title}) {
            if (text->find_first_of("\t\r\n") != std::string::npos) {
                return false;
            }
        }
        if (target.rfind("page:", 0) == 0) {
            const auto number = target.substr(5);
            return !number.empty() && number.size() < 3 &&
                   number.find_first_not_of("0123456789") == std::string::npos && std::stoi(number) <= 12;
        }
        return built_in(target) || (target.rfind("system:", 0) == 0 && target.size() > 7) ||
               (target.rfind("game:", 0) == 0 && target.size() > 5 && !system.empty());
    }

    std::string line() const { return target + '\t' + name + '\t' + system + '\t' + title; }

    static HomePin parse(const std::string& line) {
        HomePin pin;
        std::istringstream fields(line);
        for (auto* text : {&pin.target, &pin.name, &pin.system, &pin.title}) {
            std::getline(fields, *text, '\t');
        }
        return pin;
    }
};

struct Preferences {
    std::string world;
    // Home's own tiles, in order, for every theme. Empty: each theme's standard ones.
    std::vector<HomePin> home_tiles;
    std::map<std::string, std::string> variations;
    // Legacy world-wide choices remain fallbacks for untouched variations.
    std::map<std::string, std::string> motions;
    std::map<std::string, std::string> signatures;

    // A world owns its Home, palette and artwork. Save Classic's actual choices even when
    // an unrelated setting (e.g. sound volume) is saved from inside a world.
    struct ClassicLook {
        int layout, background, accent;
        bool rich, daylight, contrast, dark;
    };

    std::optional<ClassicLook> classic_look;

    // night: the world's own palette mode, which stands in for the colour mode while it is on.
    void use_world_look(bool active, bool night = false) {
        if (active && !classic_look) {
            classic_look = ClassicLook{home_layout, background, accent, rich_icons, time_of_day, high_contrast, dark};
            home_layout = background = 1;
            accent = -1;
            rich_icons = true;
            time_of_day = false;
            high_contrast = false;
        }
        if (active) {
            dark = night;
        } else if (classic_look) {
            home_layout = classic_look->layout;
            background = classic_look->background;
            accent = classic_look->accent;
            rich_icons = classic_look->rich;
            time_of_day = classic_look->daylight;
            high_contrast = classic_look->contrast;
            dark = classic_look->dark;
            classic_look.reset();
        }
    }

    bool dark = false, pixel = false, auto_load = true, auto_save = true, animations = true, view_animations = false,
         touch_indicator = true, rich_icons = true, menu_sounds = true, high_contrast = false;
    // How a game with a checkpoint starts, for every system that has no choice of its own (start_screen.hpp):
    // auto_load on and ask_start off continues it, ask_start asks each time, auto_load off starts from the beginning.
    bool ask_start = false;
    int accent = -1;
    int lite_accent = -1; // NDS Lite keeps its own colour when Classic is restored.
    ViewStyle view_style = ViewStyle::Theme;
    int view_speed = 1;
    std::string language = "en-US";
    unsigned core = 4;
    int filter = 0, view = 0, layout = 0, artwork_provider = 0, sound_volume = 55;
    int home_layout = 1, background = 1;
    bool gestures = false;
    bool show_systems = false; // Library: a Systems step between Home and the games (ui.ini)
    int library_zoom = 0;      // Library: the zoom level it was left at, 0-2 (ui.ini; library_zoom.hpp)
    int systems_grid = 0;   // Library: the Systems step as 0 carousel, 1 grid, 2 small grid (ui.ini; systems_grid.hpp)
    bool all_games = false; // with other systems on, Games opens every game in one list instead of the Systems step
    bool rewind = false; // Library > Rewind: games keep moments for the game menu's Rewind (ui.ini; off: DS stutters)
    bool menu_music = true;
    int music_volume = 40;
    // Settings > Sound > Music player: off until asked for; on, Home has a Music tile (music_screen.hpp).
    bool music_player = false;
    // A song keeps playing when the lid closes (the panels go dark); off, the lid sleeps as it always does.
    bool music_lid = true;
    // Home's Sound toy tile (voice_toy_screen.hpp): on unless Settings > Sound switches it off.
    bool sound_toy = true;
    // The one-time toast that the Sound toy moved to the Apps shelf (the Store has its Home tile) was shown.
    bool toy_moved = false;
    // Settings > Appearance > Time of day: the palette and the menu music follow the clock (ds_profile.hpp).
    bool time_of_day = true;
    // The vibration motor: patterns in the menus, rumble in games that have it
    // (DS Rumble Pak, GB rumble carts, GBA rumble). Strengths are 10-100%.
    bool menu_haptics = true, button_haptics = false, game_rumble = true;
    int haptic_strength = 60, rumble_strength = 80;
    // Artwork sources: what "Fetch missing artwork" also downloads. Game info is the text from the public
    // databases; extra_pictures is a bit set (1 screenshot, 2 title screen). Both only add to the library.
    bool game_info = true;
    // Fetch missing artwork by itself when the folder watcher finds new games (off: only the button does).
    bool auto_scrape = false;
    int extra_pictures = 2;
    // RetroAchievements in RG DS Play (ui.ini achievements=1): off until asked for; signing in switches it on.
    bool achievements = false;
};

struct SystemPreferences {
    // idle: the menu sleeps after idle_minutes[idle] without input; 10 min since 2026-11-26 (Never before, and a
    // handheld left awake at Home drained half its battery in four hours)
    int power = 2, brightness = 60, idle = 4;
    // dim: the panels dim after dim_seconds[dim] without input (menu and games); game_sleep: a game with no input for
    // game_sleep_minutes[game_sleep] sleeps like a closed lid (runtime/game_menu.py reads both from system.ini)
    int dim = 2, game_sleep = 0;
    bool lid = true, battery_percent = true;
    std::string timezone = "Europe/Oslo";
    int dst = 0; // daylight saving: 0 follows the zone's rules, 1 forced on, 2 forced off (standard time)
    int date_format = 0;
    int time_format = 0; // 0: 24-hour, 1: 12-hour
};

inline const std::array<const char*, 3> dst_names = {"Automatic", "On", "Off"};
inline const std::array<const char*, 2> time_format_names = {"24-hour", "12-hour"};
inline const std::array<const char*, 5> date_format_names = {"DD/MM", "MM/DD", "DD.MM", "YYYY-MM-DD", "DD-MM-YYYY"};
inline const std::array<const char*, 5> date_format_patterns = {"%d/%m", "%m/%d", "%d.%m", "%Y-%m-%d", "%d-%m-%Y"};
// Every zone in the device's tzdata zone.tab (one per country and region,
// so Europe/Oslo stays a zone of its own), sorted, with UTC first.
inline const std::array<const char*, 419> timezones = {"UTC",
                                                       "Africa/Abidjan",
                                                       "Africa/Accra",
                                                       "Africa/Addis_Ababa",
                                                       "Africa/Algiers",
                                                       "Africa/Asmara",
                                                       "Africa/Bamako",
                                                       "Africa/Bangui",
                                                       "Africa/Banjul",
                                                       "Africa/Bissau",
                                                       "Africa/Blantyre",
                                                       "Africa/Brazzaville",
                                                       "Africa/Bujumbura",
                                                       "Africa/Cairo",
                                                       "Africa/Casablanca",
                                                       "Africa/Ceuta",
                                                       "Africa/Conakry",
                                                       "Africa/Dakar",
                                                       "Africa/Dar_es_Salaam",
                                                       "Africa/Djibouti",
                                                       "Africa/Douala",
                                                       "Africa/El_Aaiun",
                                                       "Africa/Freetown",
                                                       "Africa/Gaborone",
                                                       "Africa/Harare",
                                                       "Africa/Johannesburg",
                                                       "Africa/Juba",
                                                       "Africa/Kampala",
                                                       "Africa/Khartoum",
                                                       "Africa/Kigali",
                                                       "Africa/Kinshasa",
                                                       "Africa/Lagos",
                                                       "Africa/Libreville",
                                                       "Africa/Lome",
                                                       "Africa/Luanda",
                                                       "Africa/Lubumbashi",
                                                       "Africa/Lusaka",
                                                       "Africa/Malabo",
                                                       "Africa/Maputo",
                                                       "Africa/Maseru",
                                                       "Africa/Mbabane",
                                                       "Africa/Mogadishu",
                                                       "Africa/Monrovia",
                                                       "Africa/Nairobi",
                                                       "Africa/Ndjamena",
                                                       "Africa/Niamey",
                                                       "Africa/Nouakchott",
                                                       "Africa/Ouagadougou",
                                                       "Africa/Porto-Novo",
                                                       "Africa/Sao_Tome",
                                                       "Africa/Tripoli",
                                                       "Africa/Tunis",
                                                       "Africa/Windhoek",
                                                       "America/Adak",
                                                       "America/Anchorage",
                                                       "America/Anguilla",
                                                       "America/Antigua",
                                                       "America/Araguaina",
                                                       "America/Argentina/Buenos_Aires",
                                                       "America/Argentina/Catamarca",
                                                       "America/Argentina/Cordoba",
                                                       "America/Argentina/Jujuy",
                                                       "America/Argentina/La_Rioja",
                                                       "America/Argentina/Mendoza",
                                                       "America/Argentina/Rio_Gallegos",
                                                       "America/Argentina/Salta",
                                                       "America/Argentina/San_Juan",
                                                       "America/Argentina/San_Luis",
                                                       "America/Argentina/Tucuman",
                                                       "America/Argentina/Ushuaia",
                                                       "America/Aruba",
                                                       "America/Asuncion",
                                                       "America/Atikokan",
                                                       "America/Bahia",
                                                       "America/Bahia_Banderas",
                                                       "America/Barbados",
                                                       "America/Belem",
                                                       "America/Belize",
                                                       "America/Blanc-Sablon",
                                                       "America/Boa_Vista",
                                                       "America/Bogota",
                                                       "America/Boise",
                                                       "America/Cambridge_Bay",
                                                       "America/Campo_Grande",
                                                       "America/Cancun",
                                                       "America/Caracas",
                                                       "America/Cayenne",
                                                       "America/Cayman",
                                                       "America/Chicago",
                                                       "America/Chihuahua",
                                                       "America/Ciudad_Juarez",
                                                       "America/Costa_Rica",
                                                       "America/Creston",
                                                       "America/Cuiaba",
                                                       "America/Curacao",
                                                       "America/Danmarkshavn",
                                                       "America/Dawson",
                                                       "America/Dawson_Creek",
                                                       "America/Denver",
                                                       "America/Detroit",
                                                       "America/Dominica",
                                                       "America/Edmonton",
                                                       "America/Eirunepe",
                                                       "America/El_Salvador",
                                                       "America/Fort_Nelson",
                                                       "America/Fortaleza",
                                                       "America/Glace_Bay",
                                                       "America/Goose_Bay",
                                                       "America/Grand_Turk",
                                                       "America/Grenada",
                                                       "America/Guadeloupe",
                                                       "America/Guatemala",
                                                       "America/Guayaquil",
                                                       "America/Guyana",
                                                       "America/Halifax",
                                                       "America/Havana",
                                                       "America/Hermosillo",
                                                       "America/Indiana/Indianapolis",
                                                       "America/Indiana/Knox",
                                                       "America/Indiana/Marengo",
                                                       "America/Indiana/Petersburg",
                                                       "America/Indiana/Tell_City",
                                                       "America/Indiana/Vevay",
                                                       "America/Indiana/Vincennes",
                                                       "America/Indiana/Winamac",
                                                       "America/Inuvik",
                                                       "America/Iqaluit",
                                                       "America/Jamaica",
                                                       "America/Juneau",
                                                       "America/Kentucky/Louisville",
                                                       "America/Kentucky/Monticello",
                                                       "America/Kralendijk",
                                                       "America/La_Paz",
                                                       "America/Lima",
                                                       "America/Los_Angeles",
                                                       "America/Lower_Princes",
                                                       "America/Maceio",
                                                       "America/Managua",
                                                       "America/Manaus",
                                                       "America/Marigot",
                                                       "America/Martinique",
                                                       "America/Matamoros",
                                                       "America/Mazatlan",
                                                       "America/Menominee",
                                                       "America/Merida",
                                                       "America/Metlakatla",
                                                       "America/Mexico_City",
                                                       "America/Miquelon",
                                                       "America/Moncton",
                                                       "America/Monterrey",
                                                       "America/Montevideo",
                                                       "America/Montserrat",
                                                       "America/Nassau",
                                                       "America/New_York",
                                                       "America/Nome",
                                                       "America/Noronha",
                                                       "America/North_Dakota/Beulah",
                                                       "America/North_Dakota/Center",
                                                       "America/North_Dakota/New_Salem",
                                                       "America/Nuuk",
                                                       "America/Ojinaga",
                                                       "America/Panama",
                                                       "America/Paramaribo",
                                                       "America/Phoenix",
                                                       "America/Port-au-Prince",
                                                       "America/Port_of_Spain",
                                                       "America/Porto_Velho",
                                                       "America/Puerto_Rico",
                                                       "America/Punta_Arenas",
                                                       "America/Rankin_Inlet",
                                                       "America/Recife",
                                                       "America/Regina",
                                                       "America/Resolute",
                                                       "America/Rio_Branco",
                                                       "America/Santarem",
                                                       "America/Santiago",
                                                       "America/Santo_Domingo",
                                                       "America/Sao_Paulo",
                                                       "America/Scoresbysund",
                                                       "America/Sitka",
                                                       "America/St_Barthelemy",
                                                       "America/St_Johns",
                                                       "America/St_Kitts",
                                                       "America/St_Lucia",
                                                       "America/St_Thomas",
                                                       "America/St_Vincent",
                                                       "America/Swift_Current",
                                                       "America/Tegucigalpa",
                                                       "America/Thule",
                                                       "America/Tijuana",
                                                       "America/Toronto",
                                                       "America/Tortola",
                                                       "America/Vancouver",
                                                       "America/Whitehorse",
                                                       "America/Winnipeg",
                                                       "America/Yakutat",
                                                       "Antarctica/Casey",
                                                       "Antarctica/Davis",
                                                       "Antarctica/DumontDUrville",
                                                       "Antarctica/Macquarie",
                                                       "Antarctica/Mawson",
                                                       "Antarctica/McMurdo",
                                                       "Antarctica/Palmer",
                                                       "Antarctica/Rothera",
                                                       "Antarctica/Syowa",
                                                       "Antarctica/Troll",
                                                       "Antarctica/Vostok",
                                                       "Arctic/Longyearbyen",
                                                       "Asia/Aden",
                                                       "Asia/Almaty",
                                                       "Asia/Amman",
                                                       "Asia/Anadyr",
                                                       "Asia/Aqtau",
                                                       "Asia/Aqtobe",
                                                       "Asia/Ashgabat",
                                                       "Asia/Atyrau",
                                                       "Asia/Baghdad",
                                                       "Asia/Bahrain",
                                                       "Asia/Baku",
                                                       "Asia/Bangkok",
                                                       "Asia/Barnaul",
                                                       "Asia/Beirut",
                                                       "Asia/Bishkek",
                                                       "Asia/Brunei",
                                                       "Asia/Chita",
                                                       "Asia/Choibalsan",
                                                       "Asia/Colombo",
                                                       "Asia/Damascus",
                                                       "Asia/Dhaka",
                                                       "Asia/Dili",
                                                       "Asia/Dubai",
                                                       "Asia/Dushanbe",
                                                       "Asia/Famagusta",
                                                       "Asia/Gaza",
                                                       "Asia/Hebron",
                                                       "Asia/Ho_Chi_Minh",
                                                       "Asia/Hong_Kong",
                                                       "Asia/Hovd",
                                                       "Asia/Irkutsk",
                                                       "Asia/Jakarta",
                                                       "Asia/Jayapura",
                                                       "Asia/Jerusalem",
                                                       "Asia/Kabul",
                                                       "Asia/Kamchatka",
                                                       "Asia/Karachi",
                                                       "Asia/Kathmandu",
                                                       "Asia/Khandyga",
                                                       "Asia/Kolkata",
                                                       "Asia/Krasnoyarsk",
                                                       "Asia/Kuala_Lumpur",
                                                       "Asia/Kuching",
                                                       "Asia/Kuwait",
                                                       "Asia/Macau",
                                                       "Asia/Magadan",
                                                       "Asia/Makassar",
                                                       "Asia/Manila",
                                                       "Asia/Muscat",
                                                       "Asia/Nicosia",
                                                       "Asia/Novokuznetsk",
                                                       "Asia/Novosibirsk",
                                                       "Asia/Omsk",
                                                       "Asia/Oral",
                                                       "Asia/Phnom_Penh",
                                                       "Asia/Pontianak",
                                                       "Asia/Pyongyang",
                                                       "Asia/Qatar",
                                                       "Asia/Qostanay",
                                                       "Asia/Qyzylorda",
                                                       "Asia/Riyadh",
                                                       "Asia/Sakhalin",
                                                       "Asia/Samarkand",
                                                       "Asia/Seoul",
                                                       "Asia/Shanghai",
                                                       "Asia/Singapore",
                                                       "Asia/Srednekolymsk",
                                                       "Asia/Taipei",
                                                       "Asia/Tashkent",
                                                       "Asia/Tbilisi",
                                                       "Asia/Tehran",
                                                       "Asia/Thimphu",
                                                       "Asia/Tokyo",
                                                       "Asia/Tomsk",
                                                       "Asia/Ulaanbaatar",
                                                       "Asia/Urumqi",
                                                       "Asia/Ust-Nera",
                                                       "Asia/Vientiane",
                                                       "Asia/Vladivostok",
                                                       "Asia/Yakutsk",
                                                       "Asia/Yangon",
                                                       "Asia/Yekaterinburg",
                                                       "Asia/Yerevan",
                                                       "Atlantic/Azores",
                                                       "Atlantic/Bermuda",
                                                       "Atlantic/Canary",
                                                       "Atlantic/Cape_Verde",
                                                       "Atlantic/Faroe",
                                                       "Atlantic/Madeira",
                                                       "Atlantic/Reykjavik",
                                                       "Atlantic/South_Georgia",
                                                       "Atlantic/St_Helena",
                                                       "Atlantic/Stanley",
                                                       "Australia/Adelaide",
                                                       "Australia/Brisbane",
                                                       "Australia/Broken_Hill",
                                                       "Australia/Darwin",
                                                       "Australia/Eucla",
                                                       "Australia/Hobart",
                                                       "Australia/Lindeman",
                                                       "Australia/Lord_Howe",
                                                       "Australia/Melbourne",
                                                       "Australia/Perth",
                                                       "Australia/Sydney",
                                                       "Europe/Amsterdam",
                                                       "Europe/Andorra",
                                                       "Europe/Astrakhan",
                                                       "Europe/Athens",
                                                       "Europe/Belgrade",
                                                       "Europe/Berlin",
                                                       "Europe/Bratislava",
                                                       "Europe/Brussels",
                                                       "Europe/Bucharest",
                                                       "Europe/Budapest",
                                                       "Europe/Busingen",
                                                       "Europe/Chisinau",
                                                       "Europe/Copenhagen",
                                                       "Europe/Dublin",
                                                       "Europe/Gibraltar",
                                                       "Europe/Guernsey",
                                                       "Europe/Helsinki",
                                                       "Europe/Isle_of_Man",
                                                       "Europe/Istanbul",
                                                       "Europe/Jersey",
                                                       "Europe/Kaliningrad",
                                                       "Europe/Kirov",
                                                       "Europe/Kyiv",
                                                       "Europe/Lisbon",
                                                       "Europe/Ljubljana",
                                                       "Europe/London",
                                                       "Europe/Luxembourg",
                                                       "Europe/Madrid",
                                                       "Europe/Malta",
                                                       "Europe/Mariehamn",
                                                       "Europe/Minsk",
                                                       "Europe/Monaco",
                                                       "Europe/Moscow",
                                                       "Europe/Oslo",
                                                       "Europe/Paris",
                                                       "Europe/Podgorica",
                                                       "Europe/Prague",
                                                       "Europe/Riga",
                                                       "Europe/Rome",
                                                       "Europe/Samara",
                                                       "Europe/San_Marino",
                                                       "Europe/Sarajevo",
                                                       "Europe/Saratov",
                                                       "Europe/Simferopol",
                                                       "Europe/Skopje",
                                                       "Europe/Sofia",
                                                       "Europe/Stockholm",
                                                       "Europe/Tallinn",
                                                       "Europe/Tirane",
                                                       "Europe/Ulyanovsk",
                                                       "Europe/Vaduz",
                                                       "Europe/Vatican",
                                                       "Europe/Vienna",
                                                       "Europe/Vilnius",
                                                       "Europe/Volgograd",
                                                       "Europe/Warsaw",
                                                       "Europe/Zagreb",
                                                       "Europe/Zurich",
                                                       "Indian/Antananarivo",
                                                       "Indian/Chagos",
                                                       "Indian/Christmas",
                                                       "Indian/Cocos",
                                                       "Indian/Comoro",
                                                       "Indian/Kerguelen",
                                                       "Indian/Mahe",
                                                       "Indian/Maldives",
                                                       "Indian/Mauritius",
                                                       "Indian/Mayotte",
                                                       "Indian/Reunion",
                                                       "Pacific/Apia",
                                                       "Pacific/Auckland",
                                                       "Pacific/Bougainville",
                                                       "Pacific/Chatham",
                                                       "Pacific/Chuuk",
                                                       "Pacific/Easter",
                                                       "Pacific/Efate",
                                                       "Pacific/Fakaofo",
                                                       "Pacific/Fiji",
                                                       "Pacific/Funafuti",
                                                       "Pacific/Galapagos",
                                                       "Pacific/Gambier",
                                                       "Pacific/Guadalcanal",
                                                       "Pacific/Guam",
                                                       "Pacific/Honolulu",
                                                       "Pacific/Kanton",
                                                       "Pacific/Kiritimati",
                                                       "Pacific/Kosrae",
                                                       "Pacific/Kwajalein",
                                                       "Pacific/Majuro",
                                                       "Pacific/Marquesas",
                                                       "Pacific/Midway",
                                                       "Pacific/Nauru",
                                                       "Pacific/Niue",
                                                       "Pacific/Norfolk",
                                                       "Pacific/Noumea",
                                                       "Pacific/Pago_Pago",
                                                       "Pacific/Palau",
                                                       "Pacific/Pitcairn",
                                                       "Pacific/Pohnpei",
                                                       "Pacific/Port_Moresby",
                                                       "Pacific/Rarotonga",
                                                       "Pacific/Saipan",
                                                       "Pacific/Tahiti",
                                                       "Pacific/Tarawa",
                                                       "Pacific/Tongatapu",
                                                       "Pacific/Wake",
                                                       "Pacific/Wallis"};

// A fixed offset east of UTC as a POSIX TZ value ("<+0545>-5:45"; POSIX counts offsets west of UTC).
inline std::string fixed_timezone(long seconds) {
    const long magnitude = seconds < 0 ? -seconds : seconds;
    char name[16], rule[24];
    std::snprintf(name, sizeof(name), "%c%02ld%02ld", seconds < 0 ? '-' : '+', magnitude / 3600, magnitude / 60 % 60);
    if (magnitude / 60 % 60) {
        std::snprintf(rule, sizeof(rule), "%ld:%02ld", magnitude / 3600, magnitude / 60 % 60);
    } else {
        std::snprintf(rule, sizeof(rule), "%ld", magnitude / 3600);
    }
    return std::string("<") + name + ">" + (seconds < 0 ? "+" : "-") + rule;
}

// "America/Argentina/Buenos_Aires" -> region "America", place "Buenos Aires, Argentina".
inline std::string timezone_region(const std::string& zone) {
    auto slash = zone.find('/');
    return slash == std::string::npos ? zone : zone.substr(0, slash);
}

inline std::string timezone_place(const std::string& zone) {
    auto slash = zone.find('/');
    if (slash == std::string::npos) {
        return zone;
    }
    auto rest = zone.substr(slash + 1);
    auto inner = rest.find('/');
    auto place = inner == std::string::npos ? rest : rest.substr(inner + 1) + ", " + rest.substr(0, inner);
    std::replace(place.begin(), place.end(), '_', ' ');
    return place;
}

inline std::string timezone_region_name(const std::string& region) {
    return region == "America"    ? "Americas"
           : region == "Atlantic" ? "Atlantic Ocean"
           : region == "Indian"   ? "Indian Ocean"
                                  : region;
}

// The first zone of the next (+1) or previous (-1) region, for Left/Right.
inline int timezone_region_jump(int index, int direction) {
    const int count = int(timezones.size());
    index = std::clamp(index, 0, count - 1);
    auto region = [&](int i) {
        return timezone_region(timezones[size_t(i)]);
    };
    if (direction > 0) {
        auto current = region(index);
        while (index < count - 1 && region(index) == current) {
            index++;
        }
        return index;
    }
    auto current = region(index);
    while (index > 0 && region(index - 1) == current) {
        index--;
    }
    if (index == 0) {
        return 0;
    }
    current = region(index - 1);
    index--;
    while (index > 0 && region(index - 1) == current) {
        index--;
    }
    return index;
}

// The power modes, 1 to 3 (runtime/system_controls.py). A saved 0 was Stock, which is gone: it loads as Balanced.
inline const std::array<const char*, 3> power_names = {"Battery saver", "Balanced", "Performance"};

inline const char* power_name(int mode) {
    return power_names[size_t(std::clamp(mode, 1, 3) - 1)];
}

inline const std::array<int, 5> idle_minutes = {0, 1, 2, 5, 10};

inline std::string idle_name(int index) {
    return index == 0 ? "Never" : std::to_string(idle_minutes.at(index)) + " min";
}

inline const std::array<int, 5> dim_seconds = {0, 30, 60, 120, 300};

inline std::string dim_name(int index) {
    const int seconds = dim_seconds.at(index);
    return seconds == 0   ? "Never"
           : seconds < 60 ? std::to_string(seconds) + " s"
                          : std::to_string(seconds / 60) + " min";
}

inline const std::array<int, 5> game_sleep_minutes = {0, 10, 20, 30, 60};

inline std::string game_sleep_name(int index) {
    return index == 0 ? "Never" : std::to_string(game_sleep_minutes.at(index)) + " min";
}

// The Power page's rows, top to bottom, as control ids (change_system and the original row numbers): the two
// newer timers (7, 8) sit under Menu idle sleep.
// Since the 2026-11-11 regroup: Battery (Power mode, Battery percentage), Sleep (lid, menu idle, dim, game sleep), then
// the actions with Power off last. Battery health (9, 2026-11-25) opens its own page, last under Battery.
inline constexpr std::array<int, 10> power_rows = {0, 3, 9, 2, 1, 7, 8, 4, 6, 5};
// The root list's order. Section ids stay stable (saved state and tests use them). Since the 2026-11-11 regroup
// (docs/UI.md#settings): Profiles; Look & sound (Theme, Display, Sound); Games (Library, Controls); Device
// (Connectivity, Power, System, Files, Updates); then Power off on its own. Statistics (7) is Home's Playtime and no
// longer listed here. Files (12) came up from Settings > Library's last row on 2026-11-24.
inline constexpr std::array<int, 12> section_order = {11, 0, 10, 3, 2, 6, 4, 1, 5, 12, 9, 8};

// Theme and Display share the appearance code: the row ids are the original combined list's.
inline constexpr std::array<int, 5> world_appearance = {12, 14, 6, 3, 13};

inline int appearance_row_id(Page page, int index, bool custom = false) {
    // Theme is how the menus look and move; Display is the panel and touch (docs/UI.md#settings).
    static constexpr std::array<int, 11> theme = {12, 1, 0, 3, 4, 9, 8, 14, 6, 11, 2};
    if (custom && page == Page::Appearance) {
        return world_appearance.at(size_t(index));
    }
    static constexpr std::array<int, 3> display = {5, 7, 10};
    return page == Page::DisplayOptions ? display.at(size_t(index)) : theme.at(size_t(index));
}

inline int section_row(int section) {
    for (size_t i = 0; i < section_order.size(); i++) {
        if (section_order[i] == section) {
            return int(i);
        }
    }
    return 0;
}

struct Settings {
    Page page = Page::Library;
    int section = 0, focus = 0;
    int library_rows = 11; // Settings > Library: one more while other systems are on (Games opens)
    int sound_rows = 5;    // Settings > Sound: the launcher adds the music player's rows
    int device_rows = 4;   // Settings > System > Device information: a fifth while a second card is in
    // Brightness and Playtime opened from Home's bottom bar: Back returns Home, not through Settings.
    bool from_home = false;
    bool from_tile = false; // opened from a tile on Home: Back goes there, not to the Settings list
    int motion_row = 8;     // Theme's Animations row: a world has a shorter list
    // The row you left each page from. Back lands on it again instead of the
    // first row, so Library -> Artwork sources -> Back keeps Artwork sources lit.
    std::array<int, 64> remembered{};

    void remember(Page from, int row) {
        if (size_t(from) < remembered.size()) {
            remembered[size_t(from)] = std::max(0, row);
        }
    }

    int recall(Page target) const { return size_t(target) < remembered.size() ? remembered[size_t(target)] : 0; }

    void open() {
        page = Page::Settings;
        focus = 0;
        from_tile = false;
        // A section the root no longer lists (Statistics, from an older state file or Home) starts at the top.
        if (std::find(section_order.begin(), section_order.end(), section) == section_order.end()) {
            section = section_order[0];
        }
    }

    void back() {
        if (from_home && (page == Page::Display || page == Page::Statistics)) {
            from_home = false;
            page = Page::Library;
            focus = 0;
        } else if (page == Page::MenuSounds || page == Page::Haptics) {
            focus = page == Page::Haptics ? 4 : 3;
            page = Page::Sound;
        } else if (page == Page::Motion) {
            page = Page::Appearance;
            section = 0;
            focus = motion_row; // Animations
        } else if (page == Page::Colours) {
            page = Page::Appearance;
            focus = 1;
        } else if (page == Page::Statistics) {
            // Playtime is Home's (its bottom bar); it is no longer a Settings row.
            from_home = false;
            page = Page::Library;
            focus = 0;
        } else if (page == Page::Timezone) {
            page = Page::System;
            focus = 1;
        } else if (page == Page::Maintenance) {
            // Updates lives on the root only since the 2026-11-11 regroup.
            page = Page::Settings;
            section = 9;
            focus = 0;
        } else if (page == Page::DeviceInfo) {
            page = Page::System;
            focus = 5; // Device information
        } else if (page == Page::Display) {
            page = Page::DisplayOptions;
            focus = 0;
        } else if (page == Page::Album) {
            // A Home app since 2026-11-24 (no longer a Library row): Back is Home.
            page = Page::Library;
            focus = 0;
        } else if (page == Page::Files) {
            // A row of the Settings root since 2026-11-24 (no longer a Library row).
            page = Page::Settings;
            section = 12;
            focus = 0;
        } else if (page == Page::StickCalibration) {
            page = Page::Controls;
            focus = recall(Page::Controls);
        } else if (page == Page::BatteryHealth) {
            page = Page::Power;
            focus = 2; // Battery health
        } else if (page == Page::Achievements) {
            // RetroAchievements is Library's last row
            focus = library_rows - 1;
            page = Page::LibraryOptions;
        } else {
            page = page == Page::Settings || page == Page::GameOptions || page == Page::Homebrew || page == Page::Store
                       ? Page::Library
                   : page == Page::Scraper ? Page::LibraryOptions
                   : page == Page::Timezone || page == Page::DeviceInfo || page == Page::Maintenance ? Page::System
                   : page == Page::Wifi || page == Page::Bluetooth                                   ? Page::Network
                                                                                                     : Page::Settings;
            focus = page == Page::Settings ? 0 : recall(page);
        }
    }

    void move(int delta) {
        if (page == Page::Settings) {
            section = section_order[size_t(std::clamp(section_row(section) + delta, 0, int(section_order.size()) - 1))];
        } else if (page == Page::Appearance) {
            focus = std::clamp(focus + delta, 0, 10);
        } else if (page == Page::DisplayOptions) {
            focus = std::clamp(focus + delta, 0, 2);
        } else if (page == Page::LibraryOptions) {
            focus = std::clamp(focus + delta, 0, library_rows - 1);
        } else if (page == Page::Power) {
            focus = std::clamp(focus + delta, 0, int(power_rows.size()) - 1);
        } else if (page == Page::Scraper) {
            focus = std::clamp(focus + delta, 0, 6);
        } else if (page == Page::Achievements) {
            focus = std::clamp(focus + delta, 0, 1);
        } else if (page == Page::Sound) {
            focus = std::clamp(focus + delta, 0, sound_rows - 1);
        } else if (page == Page::Timezone) {
            focus = std::clamp(focus + delta, 0, int(timezones.size()) - 1);
        } else if (page == Page::DeviceInfo) {
            focus = std::clamp(focus + delta, 0, device_rows - 1);
        } else if (page == Page::System || page == Page::Display) {
            focus = 0;
        }
    }

    void enter() {
        if (page == Page::Settings) {
            page = section == 0    ? Page::Appearance
                   : section == 10 ? Page::DisplayOptions
                   : section == 1  ? Page::Power
                   : section == 2  ? Page::LibraryOptions
                   : section == 3  ? Page::Sound
                   : section == 5  ? Page::System
                   : section == 6  ? Page::Controls
                   : section == 7  ? Page::Statistics
                   : section == 9  ? Page::Maintenance
                                   : Page::Network;
            focus = 0;
        } else if (page == Page::DisplayOptions && focus == 0) {
            page = Page::Display;
            focus = 0;
        }
    }
};

inline SystemPreferences load_system_preferences(const fs::path& path) {
    SystemPreferences p;
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Cannot read system preferences");
    }
    std::map<std::string, std::string> values;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        auto separator = line.find('=');
        if (separator == std::string::npos) {
            throw std::runtime_error("Invalid system preferences");
        }
        if (!values.emplace(line.substr(0, separator), line.substr(separator + 1)).second) {
            throw std::runtime_error("Duplicate system preference");
        }
    }
    auto number = [&](const std::string& key, int low, int high) {
        auto value = values.at(key);
        size_t end = 0;
        int n = std::stoi(value, &end);
        if (end != value.size() || n < low || n > high) {
            throw std::runtime_error("Invalid system preference: " + key);
        }
        return n;
    };
    if (values.size() < 5 || values.size() > 12 || values.at("schema") != "1") {
        throw std::runtime_error("Invalid system preferences schema");
    }
    for (auto& pair : values) {
        if (pair.first != "schema" && pair.first != "power" && pair.first != "brightness" && pair.first != "idle" &&
            pair.first != "lid" && pair.first != "battery_percent" && pair.first != "timezone" &&
            pair.first != "date_format" && pair.first != "time_format" && pair.first != "dst" && pair.first != "dim" &&
            pair.first != "game_sleep") {
            throw std::runtime_error("Unknown system preference");
        }
    }
    p.power = number("power", 0, 3);
    if (!p.power) {
        p.power = 2;
    }
    p.brightness = number("brightness", 5, 100);
    p.idle = number("idle", 0, 4);
    p.lid = number("lid", 0, 1);
    if (values.count("battery_percent")) {
        p.battery_percent = number("battery_percent", 0, 1);
    }
    if (values.count("date_format")) {
        p.date_format = number("date_format", 0, int(date_format_names.size()) - 1);
    }
    if (values.count("time_format")) {
        p.time_format = number("time_format", 0, 1);
    }
    if (values.count("dst")) {
        p.dst = number("dst", 0, int(dst_names.size()) - 1);
    }
    if (values.count("dim")) {
        p.dim = number("dim", 0, int(dim_seconds.size()) - 1);
    }
    if (values.count("game_sleep")) {
        p.game_sleep = number("game_sleep", 0, int(game_sleep_minutes.size()) - 1);
    }
    if (values.count("timezone")) {
        p.timezone = values.at("timezone");
        if (std::find(timezones.begin(), timezones.end(), p.timezone) == timezones.end()) {
            throw std::runtime_error("Invalid timezone");
        }
    }
    return p;
}

inline void save_system_preferences(const fs::path& path, SystemPreferences p) {
    if (!path.parent_path().empty()) {
        fs::create_directories(path.parent_path());
    }
    auto pending = path.string() + ".tmp";
    std::ofstream file(pending);
    file << "schema=1\npower=" << p.power << "\nbrightness=" << p.brightness << "\nidle=" << p.idle << "\nlid=" << p.lid
         << '\n';
    file << "battery_percent=" << p.battery_percent << "\ntimezone=" << p.timezone << '\n';
    if (p.date_format) {
        file << "date_format=" << p.date_format << '\n';
    }
    if (p.time_format) {
        file << "time_format=" << p.time_format << '\n';
    }
    if (p.dst) {
        file << "dst=" << p.dst << '\n';
    }
    if (p.dim != SystemPreferences{}.dim) {
        file << "dim=" << p.dim << '\n';
    }
    if (p.game_sleep) {
        file << "game_sleep=" << p.game_sleep << '\n';
    }
    file.close();
    if (!file) {
        throw std::runtime_error("Cannot save system preferences");
    }
    fs::rename(pending, path);
}

// The additive UI choices (ui.ini) next to the base file. Kept apart so an
// older release can still read the base file, and so a corrupt base file does
// not discard them either.
inline void load_ui_preferences(const fs::path& ui, Preferences& result) {
    std::string line;
    std::ifstream extra(ui);
    result.home_tiles.clear();
    while (std::getline(extra, line)) {
        if (line.rfind("home_tile=", 0) == 0) {
            const auto pin = HomePin::parse(line.substr(10));
            if (pin.valid() && std::none_of(result.home_tiles.begin(), result.home_tiles.end(),
                                            [&](const HomePin& other) { return other.target == pin.target; })) {
                result.home_tiles.push_back(pin);
            }
        } else if (line.rfind("world=", 0) == 0 && world_id(line.substr(6))) {
            result.world = line.substr(6);
        } else if (line.rfind("signature=", 0) == 0 && world_id(line.substr(10))) {
            result.signatures[""] = line.substr(10);
        } else if (line.rfind("signature.", 0) == 0) {
            const auto eq = line.find('=');
            if (eq != std::string::npos && world_id(line.substr(10, eq - 10)) && world_id(line.substr(eq + 1))) {
                result.signatures[line.substr(10, eq - 10)] = line.substr(eq + 1);
            }
        } else if (line.rfind("motion.", 0) == 0 || line.rfind("motion=", 0) == 0) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto scope = eq == 6 ? std::string{} : line.substr(7, eq - 7);
            const auto dot = scope.find('.');
            auto key = line.substr(eq + 1);
            // Earlier profiles appended a numeric level to the animation ID.
            if (key.size() >= 2 && key[key.size() - 2] == ',' && key.back() >= '1' && key.back() <= '5') {
                key.resize(key.size() - 2);
            }
            if ((eq == 6 ||
                 (world_id(scope.substr(0, dot)) && (dot == std::string::npos || world_id(scope.substr(dot + 1))))) &&
                world_id(key)) {
                result.motions[scope] = key;
            }
        } else if (line.rfind("variation.", 0) == 0) {
            const auto eq = line.find('=');
            if (eq != std::string::npos && world_id(line.substr(10, eq - 10)) && world_id(line.substr(eq + 1))) {
                result.variations[line.substr(10, eq - 10)] = line.substr(eq + 1);
            }
        } else if (line == "animations=0" || line == "animations=1") {
            result.animations = line.back() == '1';
        } else if (line == "view_animations=0" || line == "view_animations=1") {
            result.view_animations = line.back() == '1';
        } else if (line.rfind("view_transition_style=", 0) == 0) {
            result.view_style = parse_view_style(std::string_view(line).substr(22));
        } else if (line == "view_transition_speed=snappy" || line == "view_transition_speed=normal" ||
                   line == "view_transition_speed=relaxed") {
            result.view_speed = line == "view_transition_speed=snappy"    ? 0
                                : line == "view_transition_speed=relaxed" ? 2
                                                                          : 1;
        } else if (line == "menu_sounds=0" || line == "menu_sounds=1") {
            result.menu_sounds = line.back() == '1';
        } else if (line.rfind("sound_volume=", 0) == 0) {
            try {
                size_t end = 0;
                int value = std::stoi(line.substr(13), &end);
                if (end == line.size() - 13 && value >= 0 && value <= 100) {
                    result.sound_volume = value;
                }
            } catch (const std::exception&) {}
        } else if (line == "touch_indicator=0" || line == "touch_indicator=1") {
            result.touch_indicator = line.back() == '1';
        } else if (filter_field(line, result.filter)) {
        } else if (line == "view=0" || line == "view=1" || line == "view=2") {
            result.view = line.back() - '0';
        } else if (line == "icon_style=pixel" || line == "icon_style=rich") {
            result.rich_icons = line == "icon_style=rich";
        } else if (line == "high_contrast=0" || line == "high_contrast=1") {
            result.high_contrast = line.back() == '1';
        } else if (line.rfind("accent=", 0) == 0 || line.rfind("lite_accent=", 0) == 0) {
            const auto start = line.find('=') + 1;
            try {
                size_t end = 0;
                int value = std::stoi(line.substr(start), &end);
                if (end == line.size() - start && value >= -1 && value < 16) {
                    (line.front() == 'l' ? result.lite_accent : result.accent) = value;
                }
            } catch (const std::exception&) {}
        } else if (line.rfind("language=", 0) == 0) {
            result.language = line.substr(9);
        } else if (line == "layout=0" || line == "layout=1" || line == "layout=2") {
            result.layout = line.back() - '0';
        } else if (line == "home_layout=carousel" || line == "home_layout=vertical") {
            result.home_layout = line == "home_layout=vertical";
        } else if (line == "background=plain" || line == "background=grid") {
            result.background = line == "background=grid";
        } else if (line == "gestures=0" || line == "gestures=1") {
            result.gestures = line.back() == '1';
        } else if (line == "show_systems=0" || line == "show_systems=1") {
            result.show_systems = line.back() == '1';
        } else if (line == "systems_layout=grid" || line == "systems_layout=small" ||
                   line == "systems_layout=carousel") {
            result.systems_grid = line == "systems_layout=grid" ? 1 : line == "systems_layout=small" ? 2 : 0;
        } else if (line == "library_zoom=0" || line == "library_zoom=1" || line == "library_zoom=2") {
            result.library_zoom = line.back() - '0';
        } else if (line == "music_player=0" || line == "music_player=1") {
            result.music_player = line.back() == '1';
        } else if (line == "music_lid=0" || line == "music_lid=1") {
            result.music_lid = line.back() == '1';
        } else if (line == "sound_toy=0" || line == "sound_toy=1") {
            result.sound_toy = line.back() == '1';
        } else if (line == "toy_moved=0" || line == "toy_moved=1") {
            result.toy_moved = line.back() == '1';
        } else if (line == "time_of_day=0" || line == "time_of_day=1") {
            result.time_of_day = line.back() == '1';
        } else if (line == "all_games=0" || line == "all_games=1") {
            result.all_games = line.back() == '1';
        } else if (line == "rewind=0" || line == "rewind=1") {
            result.rewind = line.back() == '1';
        } else if (line == "menu_music=0" || line == "menu_music=1") {
            result.menu_music = line.back() == '1';
        } else if (line.rfind("music_volume=", 0) == 0) {
            try {
                size_t end = 0;
                int value = std::stoi(line.substr(13), &end);
                if (end == line.size() - 13 && value >= 0 && value <= 100) {
                    result.music_volume = value;
                }
            } catch (const std::exception&) {}
        } else if (line == "menu_haptics=0" || line == "menu_haptics=1") {
            result.menu_haptics = line.back() == '1';
        } else if (line == "button_haptics=0" || line == "button_haptics=1") {
            result.button_haptics = line.back() == '1';
        } else if (line == "game_rumble=0" || line == "game_rumble=1") {
            result.game_rumble = line.back() == '1';
        } else if (line.rfind("haptic_strength=", 0) == 0 || line.rfind("rumble_strength=", 0) == 0) {
            try {
                const size_t start = line.find('=') + 1;
                size_t end = 0;
                int value = std::stoi(line.substr(start), &end);
                if (end == line.size() - start && value >= 10 && value <= 100) {
                    (line[0] == 'h' ? result.haptic_strength : result.rumble_strength) = value;
                }
            } catch (const std::exception&) {}
        } else if (line == "game_info=0" || line == "game_info=1") {
            result.game_info = line.back() == '1';
        } else if (line == "auto_scrape=0" || line == "auto_scrape=1") {
            result.auto_scrape = line.back() == '1';
        } else if (line == "achievements=0" || line == "achievements=1") {
            result.achievements = line.back() == '1';
        } else if (line == "extra_pictures=0" || line == "extra_pictures=1" || line == "extra_pictures=2" ||
                   line == "extra_pictures=3") {
            result.extra_pictures = line.back() - '0';
        }
        // 3 is ScreenScraper, saved by name: an old numeric 3 was the account source this build once removed, and
        // without its account it is Automatic again.
        else if (line == "artwork_provider=screenscraper") {
            result.artwork_provider = 3;
        } else if (line == "artwork_provider=0" || line == "artwork_provider=1" || line == "artwork_provider=2" ||
                   line == "artwork_provider=3") {
            result.artwork_provider = line.back() == '3' ? 0 : line.back() - '0';
        }
    }
}

inline Preferences load_preferences(const fs::path& path) {
    Preferences result;
    std::string line;
    // The additive ui.ini is read even when the base file is absent: a fresh
    // card may carry only the UI choices (tests and development previews too).
    if (fs::exists(path)) {
        std::ifstream file(path);
        if (!file) {
            throw std::runtime_error("Cannot read preferences");
        }
        bool schema = false, mode = false, font = false;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == "schema=1") {
                schema = true;
            } else if (line == "mode=light" || line == "mode=dark") {
                mode = true;
                result.dark = line == "mode=dark";
            } else if (line == "font=rounded" || line == "font=pixel") {
                font = true;
                result.pixel = line == "font=pixel";
            } else if (line.rfind("core=", 0) == 0) {
                unsigned value = 0;
                auto parsed = std::from_chars(line.data() + 5, line.data() + line.size(), value);
                if (parsed.ec == std::errc{} && parsed.ptr == line.data() + line.size() &&
                    value < unsigned(ds_core_count)) {
                    result.core = unsigned(offered_core(int(value)));
                }
                // A newer release may know another engine. Keep the default engine
                // in that case, without discarding unrelated appearance/UI choices.
            } else if (line == "auto_load=0" || line == "auto_load=1") {
                result.auto_load = line.back() == '1';
            } else if (line == "auto_save=0" || line == "auto_save=1") {
                result.auto_save = line.back() == '1';
            } else if (line == "start=ask") {
                result.ask_start = true;
            } else if (line == "animations=0" || line == "animations=1") {
                result.animations = line.back() == '1';
            } else if (line == "view_animations=0" || line == "view_animations=1") {
                result.view_animations = line.back() == '1';
            } else if (line.rfind("view_transition_style=", 0) == 0) {
                result.view_style = parse_view_style(std::string_view(line).substr(22));
            } else if (line == "view_transition_speed=snappy" || line == "view_transition_speed=normal" ||
                       line == "view_transition_speed=relaxed") {
                result.view_speed = line == "view_transition_speed=snappy"    ? 0
                                    : line == "view_transition_speed=relaxed" ? 2
                                                                              : 1;
            } else if (line == "menu_sounds=0" || line == "menu_sounds=1") {
                result.menu_sounds = line.back() == '1';
            } else if (line.rfind("sound_volume=", 0) == 0) {
                try {
                    size_t end = 0;
                    int value = std::stoi(line.substr(13), &end);
                    if (end == line.size() - 13 && value >= 0 && value <= 100) {
                        result.sound_volume = value;
                    }
                } catch (const std::exception&) {}
            } else if (line == "touch_indicator=0" || line == "touch_indicator=1") {
                result.touch_indicator = line.back() == '1';
            } else if (filter_field(line, result.filter)) {
            } else if (line == "view=0" || line == "view=1" || line == "view=2") {
                result.view = line.back() - '0';
            } else if (!line.empty() && line[0] != '#') {
                throw std::runtime_error("Invalid appearance preferences");
            }
        }
        if (!schema || !mode || !font) {
            throw std::runtime_error("Incomplete appearance preferences");
        }
    }
    const auto ui = path.parent_path() / "ui.ini";
    if (!fs::exists(path) && !fs::exists(ui)) {
        result.view_animations = true;
    }
    load_ui_preferences(ui, result);
    return result;
}

inline void save_preferences(const fs::path& path, Preferences p) {
    p.use_world_look(false);
    if (!path.parent_path().empty()) {
        fs::create_directories(path.parent_path());
    }
    auto pending = path.string() + ".tmp";
    std::ofstream file(pending);
    file << "schema=1\nmode=" << (p.dark ? "dark" : "light") << "\nfont=" << (p.pixel ? "pixel" : "rounded") << '\n';
    file << "core=" << p.core << '\n';
    file << "auto_load=" << p.auto_load << "\nauto_save=" << p.auto_save << '\n';
    if (p.auto_load && p.ask_start) {
        file << "start=ask\n"; // the runner reads auto_load only: asking is the launcher's
    }
    file.close();
    if (!file) {
        throw std::runtime_error("Cannot save appearance preferences");
    }
    fs::rename(pending, path);
    auto ui = path.parent_path() / "ui.ini", draft = fs::path(ui.string() + ".pending");
    std::ofstream extra(draft);
    extra << "schema=1\nmenu_sounds=" << p.menu_sounds << "\nsound_volume=" << p.sound_volume
          << "\nanimations=" << p.animations << "\nview_animations=" << p.view_animations
          << "\ntouch_indicator=" << p.touch_indicator << "\nfilter=" << p.filter << "\nview=" << p.view
          << "\nlayout=" << p.layout << "\nartwork_provider="
          << (p.artwork_provider == 3 ? std::string("screenscraper") : std::to_string(p.artwork_provider))
          << "\ngame_info=" << p.game_info << "\nauto_scrape=" << p.auto_scrape << "\nachievements=" << p.achievements
          << "\nextra_pictures=" << p.extra_pictures << '\n';
    extra << "icon_style=" << (p.rich_icons ? "rich" : "pixel") << '\n';
    for (const auto& [id, key] : p.signatures) {
        extra << (id.empty() ? "signature" : "signature." + id) << '=' << key << '\n';
    }
    for (const auto& [scope, choice] : p.motions) {
        extra << (scope.empty() ? "motion" : "motion." + scope) << '=' << choice << '\n';
    }
    for (const auto& [id, variant] : p.variations) {
        extra << "variation." << id << '=' << variant << '\n';
    }
    if (world_id(p.world)) {
        extra << "world=" << p.world << '\n';
    }
    for (const auto& pin : p.home_tiles) {
        extra << "home_tile=" << pin.line() << '\n';
    }
    if (p.lite_accent >= 0) {
        extra << "lite_accent=" << p.lite_accent << '\n';
    }
    extra << "accent=" << p.accent << '\n';
    extra << "high_contrast=" << p.high_contrast << '\n';
    extra << "language=" << p.language << '\n';
    extra << "view_transition_style=" << view_style_name(p.view_style) << '\n';
    extra << "view_transition_speed="
          << (p.view_speed == 0   ? "snappy"
              : p.view_speed == 2 ? "relaxed"
                                  : "normal")
          << '\n';
    extra << "home_layout=" << (p.home_layout == 1 ? "vertical" : "carousel")
          << "\nbackground=" << (p.background == 1 ? "grid" : "plain") << "\ngestures=" << p.gestures << '\n';
    extra << "menu_music=" << p.menu_music << "\nmusic_volume=" << p.music_volume << '\n';
    extra << "menu_haptics=" << p.menu_haptics << "\nbutton_haptics=" << p.button_haptics
          << "\nhaptic_strength=" << p.haptic_strength << "\ngame_rumble=" << p.game_rumble
          << "\nrumble_strength=" << p.rumble_strength << '\n';
    extra << "show_systems=" << p.show_systems << '\n';
    if (p.library_zoom) {
        extra << "library_zoom=" << p.library_zoom << '\n';
    }
    if (p.systems_grid) {
        extra << "systems_layout=" << (p.systems_grid == 2 ? "small" : "grid") << '\n';
    }
    if (p.music_player) {
        extra << "music_player=1\n";
    }
    if (!p.music_lid) {
        extra << "music_lid=0\n";
    }
    if (!p.sound_toy) {
        extra << "sound_toy=0\n";
    }
    if (p.toy_moved) {
        extra << "toy_moved=1\n";
    }
    if (!p.time_of_day) {
        extra << "time_of_day=0\n";
    }
    extra << "all_games=" << p.all_games << '\n';
    extra << "rewind=" << p.rewind << '\n';
    extra.close();
    if (!extra) {
        throw std::runtime_error("Cannot save UI preferences");
    }
    fs::rename(draft, ui);
}

inline bool dark_theme_file(const fs::path& path) {
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line == "mode=dark") {
            return true;
        }
        if (line == "mode=light") {
            return false;
        }
    }
    return path.stem() == "dark";
}
}
