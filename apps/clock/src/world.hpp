// SPDX-License-Identifier: GPL-3.0-or-later
// Clock's world: where the sun stands (the subsolar point, from the NOAA/USNO low-precision formulas, good to about
// a hundredth of a degree in declination and a few seconds in the equation of time), the system's time zones (the
// TZ database names and places from zone.tab, the countries from iso3166.tab), and local time in any zone (TZ set
// for a moment, as the launcher does).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace clockapp {

// ---------------------------------------------------------------------------------------------------------------
// The sun.

struct Sun {
    double lat = 0, lon = 0; // the subsolar point, degrees (east positive)
    double eot_minutes = 0;  // the equation of time (apparent minus mean solar time)
};

inline double wrap180(double a) {
    a = std::fmod(a + 180, 360);
    if (a < 0) {
        a += 360;
    }
    return a - 180;
}

// Where the sun is overhead at `unix_seconds` (UTC).
inline Sun sun_at(double unix_seconds) {
    constexpr double rad = 3.14159265358979323846 / 180;
    const double d = unix_seconds / 86400.0 - 10957.5; // days since J2000.0 (2000-01-01 12:00 UTC)
    const double g = (357.529 + 0.98560028 * d) * rad; // mean anomaly
    const double q = 280.459 + 0.98564736 * d;         // mean longitude, degrees
    const double L = (q + 1.915 * std::sin(g) + 0.020 * std::sin(2 * g)) * rad; // ecliptic longitude
    const double e = (23.439 - 0.00000036 * d) * rad;                           // obliquity
    const double ra = std::atan2(std::cos(e) * std::sin(L), std::cos(L)) / rad;
    Sun s;
    s.lat = std::asin(std::sin(e) * std::sin(L)) / rad;
    const double eot_degrees = wrap180(q - ra);
    s.eot_minutes = eot_degrees * 4;
    const double utc_hours = std::fmod(unix_seconds / 3600.0, 24.0);
    // Apparent solar time is 12:00 where the sun is overhead: utc + eot + lon/15 = 12.
    s.lon = wrap180(15 * (12 - utc_hours) - eot_degrees);
    return s;
}

// The sun's height above the horizon at a place, as its sine (-1..1).
inline double sun_height(const Sun& s, double lat, double lon) {
    constexpr double rad = 3.14159265358979323846 / 180;
    return std::sin(lat * rad) * std::sin(s.lat * rad) +
           std::cos(lat * rad) * std::cos(s.lat * rad) * std::cos((lon - s.lon) * rad);
}

// ---------------------------------------------------------------------------------------------------------------
// Zones.

struct Zone {
    std::string name;    // "Europe/Oslo"
    std::string city;    // "Oslo"
    std::string country; // "Norway" ("" when unknown)
    double lat = 0, lon = 0;
    bool placed = false; // has a position on the map
    int region = 0;      // see region_names
};

// The region tabs on the World page: 0 is the pinned cities.
inline const char* const region_names[] = {"Pinned", "Europe", "America", "Asia", "Africa", "Oceania", "Other"};
constexpr int region_count = 7;

inline int region_of(const std::string& name) {
    const std::string head = name.substr(0, name.find('/'));
    if (head == "Europe") {
        return 1;
    }
    if (head == "America") {
        return 2;
    }
    if (head == "Asia") {
        return 3;
    }
    if (head == "Africa") {
        return 4;
    }
    if (head == "Australia" || head == "Pacific") {
        return 5;
    }
    return 6;
}

inline std::string city_of(const std::string& name) {
    std::string c = name.substr(name.rfind('/') == std::string::npos ? 0 : name.rfind('/') + 1);
    std::replace(c.begin(), c.end(), '_', ' ');
    if (c == "UTC") {
        return "UTC";
    }
    return c;
}

// "+5959" / "-3352" style ISO 6709 degrees and minutes (and optional seconds) to degrees.
inline double iso6709(const std::string& s, int degree_digits) {
    if (s.size() < size_t(1 + degree_digits + 2)) {
        return 0;
    }
    const double sign = s[0] == '-' ? -1 : 1;
    const double deg = std::atof(s.substr(1, size_t(degree_digits)).c_str());
    const double min = std::atof(s.substr(size_t(1 + degree_digits), 2).c_str());
    const double sec =
        s.size() >= size_t(1 + degree_digits + 4) ? std::atof(s.substr(size_t(3 + degree_digits), 2).c_str()) : 0;
    return sign * (deg + min / 60 + sec / 3600);
}

inline std::string zoneinfo_dir() {
    if (const char* d = std::getenv("TZDIR"); d && *d) {
        return d;
    }
    return "/usr/share/zoneinfo";
}

// A few dozen places for a system without zone.tab, so the app still has a world.
inline std::vector<Zone> fallback_zones() {
    struct Row {
        const char *name, *country;
        double lat, lon;
    };

    static const Row rows[] = {
        {"Europe/London", "United Kingdom", 51.5, -0.1},
        {"Europe/Oslo", "Norway", 59.9, 10.7},
        {"Europe/Paris", "France", 48.9, 2.3},
        {"Europe/Berlin", "Germany", 52.5, 13.4},
        {"Europe/Madrid", "Spain", 40.4, -3.7},
        {"Europe/Rome", "Italy", 41.9, 12.5},
        {"Europe/Stockholm", "Sweden", 59.3, 18.1},
        {"Europe/Helsinki", "Finland", 60.2, 25.0},
        {"Europe/Moscow", "Russia", 55.8, 37.6},
        {"Europe/Istanbul", "Turkey", 41.0, 29.0},
        {"America/New_York", "United States", 40.7, -74.0},
        {"America/Chicago", "United States", 41.9, -87.6},
        {"America/Denver", "United States", 39.7, -105.0},
        {"America/Los_Angeles", "United States", 34.1, -118.2},
        {"America/Anchorage", "United States", 61.2, -149.9},
        {"America/Toronto", "Canada", 43.7, -79.4},
        {"America/Mexico_City", "Mexico", 19.4, -99.1},
        {"America/Sao_Paulo", "Brazil", -23.5, -46.6},
        {"America/Argentina/Buenos_Aires", "Argentina", -34.6, -58.4},
        {"Asia/Tokyo", "Japan", 35.7, 139.7},
        {"Asia/Shanghai", "China", 31.2, 121.5},
        {"Asia/Seoul", "South Korea", 37.6, 127.0},
        {"Asia/Kolkata", "India", 22.5, 88.4},
        {"Asia/Dubai", "United Arab Emirates", 25.3, 55.3},
        {"Asia/Singapore", "Singapore", 1.3, 103.9},
        {"Asia/Jakarta", "Indonesia", -6.2, 106.8},
        {"Africa/Cairo", "Egypt", 30.1, 31.3},
        {"Africa/Lagos", "Nigeria", 6.5, 3.4},
        {"Africa/Nairobi", "Kenya", -1.3, 36.8},
        {"Africa/Johannesburg", "South Africa", -26.3, 28.0},
        {"Australia/Sydney", "Australia", -33.9, 151.2},
        {"Australia/Perth", "Australia", -31.9, 115.9},
        {"Pacific/Auckland", "New Zealand", -36.9, 174.8},
        {"Pacific/Honolulu", "United States", 21.3, -157.9},
    };
    std::vector<Zone> out;
    for (const auto& r : rows) {
        Zone z;
        z.name = r.name;
        z.city = city_of(r.name);
        z.country = r.country;
        z.lat = r.lat, z.lon = r.lon, z.placed = true;
        z.region = region_of(z.name);
        out.push_back(z);
    }
    return out;
}

// Every zone in zone.tab plus UTC, sorted by city within the list; the fallback when zone.tab is missing.
inline std::vector<Zone> load_zones(const std::string& dir = zoneinfo_dir()) {
    std::map<std::string, std::string> countries;
    {
        std::ifstream f(dir + "/iso3166.tab");
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            const auto tab = line.find('\t');
            if (tab != std::string::npos) {
                countries[line.substr(0, tab)] = line.substr(tab + 1);
            }
        }
    }
    std::vector<Zone> out;
    std::ifstream f(dir + "/zone.tab");
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string col;
        while (std::getline(ss, col, '\t')) {
            cols.push_back(col);
        }
        if (cols.size() < 3) {
            continue;
        }
        Zone z;
        z.name = cols[2];
        z.city = city_of(z.name);
        const auto it = countries.find(cols[0]);
        z.country = it == countries.end() ? cols[0] : it->second;
        // "+5955+01045": latitude with 2 degree digits, longitude with 3, both +-DDMM[SS].
        const std::string& c = cols[1];
        size_t split = c.find_first_of("+-", 1);
        if (split != std::string::npos) {
            const std::string la = c.substr(0, split), lo = c.substr(split);
            z.lat = iso6709(la, 2);
            z.lon = iso6709(lo, 3);
            z.placed = true;
        }
        z.region = region_of(z.name);
        out.push_back(z);
    }
    if (out.empty()) {
        out = fallback_zones();
    }
    Zone utc;
    utc.name = "UTC";
    utc.city = "UTC";
    utc.country = "Coordinated Universal Time";
    utc.region = 6;
    out.push_back(utc);
    std::sort(out.begin(), out.end(),
              [](const Zone& a, const Zone& b) { return a.city != b.city ? a.city < b.city : a.name < b.name; });
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Local time.

struct Local {
    std::tm tm{};
    long offset = 0; // seconds east of UTC
};

// The local time in `zone` ("" = the system's own, as TZ says) at unix time t. TZ is set for a moment and restored.
class Clocks {
public:
    Clocks() {
        if (const char* tz = std::getenv("TZ")) {
            had_tz_ = true, own_tz_ = tz;
        }
    }

    Local at(const std::string& zone, std::time_t t) {
        if (zone.empty()) {
            return local(t);
        }
        const auto key = std::make_pair(zone, long(t / 60));
        // Within one minute a zone's offset holds; cache by minute so a list redraw does not touch TZ for each row.
        auto it = cache_.find(zone);
        if (it == cache_.end() || it->second.minute != key.second) {
            setenv("TZ", zone == "UTC" ? "UTC0" : zone.c_str(), 1);
            tzset();
            Cached c;
            c.minute = key.second;
            std::time_t whole = std::time_t(key.second) * 60;
            localtime_r(&whole, &c.local.tm);
            c.local.offset = c.local.tm.tm_gmtoff;
            restore();
            if (cache_.size() > 512) {
                cache_.clear();
            }
            it = cache_.insert_or_assign(zone, c).first;
        }
        Local l = it->second.local;
        // Add the seconds within the minute.
        l.tm.tm_sec = int(((t % 60) + 60) % 60);
        return l;
    }

    Local local(std::time_t t) const {
        Local l;
        localtime_r(&t, &l.tm);
        l.offset = l.tm.tm_gmtoff;
        return l;
    }

    const std::string& own_zone() const { return own_tz_; }

private:
    struct Cached {
        long minute = -1;
        Local local;
    };

    std::map<std::string, Cached> cache_;
    bool had_tz_ = false;
    std::string own_tz_;

    void restore() {
        if (had_tz_) {
            setenv("TZ", own_tz_.c_str(), 1);
        } else {
            unsetenv("TZ");
        }
        tzset();
    }
};

// "UTC+5:45", "UTC-3", "UTC"
inline std::string offset_text(long seconds) {
    if (seconds == 0) {
        return "UTC";
    }
    const long a = std::labs(seconds);
    char b[32];
    if (a % 3600) {
        std::snprintf(b, sizeof(b), "UTC%c%ld:%02ld", seconds < 0 ? '-' : '+', a / 3600, (a % 3600) / 60);
    } else {
        std::snprintf(b, sizeof(b), "UTC%c%ld", seconds < 0 ? '-' : '+', a / 3600);
    }
    return b;
}

// "+8 h", "-5:30 h", "Same time"
inline std::string difference_text(long seconds) {
    if (seconds == 0) {
        return "Same time";
    }
    const long a = std::labs(seconds);
    char b[32];
    if (a % 3600) {
        std::snprintf(b, sizeof(b), "%c%ld:%02ld h", seconds < 0 ? '-' : '+', a / 3600, (a % 3600) / 60);
    } else {
        std::snprintf(b, sizeof(b), "%c%ld h", seconds < 0 ? '-' : '+', a / 3600);
    }
    return b;
}

// "8 h ahead", "5:30 h behind", "Same time as here"
inline std::string relation_text(long seconds) {
    if (seconds == 0) {
        return "Same time as here";
    }
    const long a = std::labs(seconds);
    char b[48];
    if (a % 3600) {
        std::snprintf(b, sizeof(b), "%ld:%02ld h %s", a / 3600, (a % 3600) / 60, seconds < 0 ? "behind" : "ahead");
    } else {
        std::snprintf(b, sizeof(b), "%ld h %s", a / 3600, seconds < 0 ? "behind" : "ahead");
    }
    return b;
}

} // namespace clockapp
