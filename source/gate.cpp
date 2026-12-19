#include "gate.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace gate {
namespace {

constexpr uint32_t SESSION_MAGIC = 0x4E495048; // "HPIN"
constexpr uint32_t LOCKOUT_MAGIC = 0x4B4C5048; // "HPLK"

struct SessionFile { uint32_t magic; uint32_t version; uint64_t a, b; };
struct LockoutFile { uint32_t magic; uint32_t fails; uint64_t until_tick; };

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseBool(const std::string& v, bool def) {
    std::string l = lower(v);
    if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
    if (l == "0" || l == "false" || l == "no" || l == "off") return false;
    return def;
}

int parseInt(const std::string& v, int def, int lo, int hi) {
    if (v.empty()) return def;
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 10);
    if (!end || *end != '\0') return def;
    if (n < lo) return lo;
    if (n > hi) return hi;
    return static_cast<int>(n);
}

bool validPin(const std::string& p) {
    if (p.size() < 4 || p.size() > 8) return false;
    for (char c : p) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

} // namespace

bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool loadConfig(const std::string& path, Config& out, std::string& err) {
    out = Config{};
    out.real_hbmenu = "sdmc:/config/hbmenu-pin/hbmenu.nro";

    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) {
        err = "Config file not found:\n" + path;
        return false;
    }
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s = trim(line);
        if (s.empty() || s[0] == ';' || s[0] == '#' || s[0] == '[') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lower(trim(s.substr(0, eq)));
        std::string val = trim(s.substr(eq + 1));
        if (key == "pin") out.pin = val;
        else if (key == "real_hbmenu" && !val.empty()) out.real_hbmenu = val;
        else if (key == "remember_session") out.remember_session = parseBool(val, true);
        else if (key == "max_attempts") out.max_attempts = parseInt(val, 5, 0, 99);
        else if (key == "lockout_seconds") out.lockout_seconds = parseInt(val, 60, 5, 3600);
    }
    std::fclose(f);

    if (!validPin(out.pin)) {
        err = "The PIN in the config must be 4 to 8 digits.\nEdit " + path + " on a PC.";
        return false;
    }
    return true;
}

bool sessionMatches(const std::string& path, Entropy e) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    SessionFile s{};
    bool ok = std::fread(&s, sizeof(s), 1, f) == 1;
    std::fclose(f);
    return ok && s.magic == SESSION_MAGIC && s.version == 1 && s.a == e.a && s.b == e.b && (e.a | e.b) != 0;
}

void sessionWrite(const std::string& path, Entropy e) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    SessionFile s{SESSION_MAGIC, 1, e.a, e.b};
    std::fwrite(&s, sizeof(s), 1, f);
    std::fclose(f);
}

void sessionClear(const std::string& path) {
    std::remove(path.c_str());
}

Lockout lockoutLoad(const std::string& path) {
    Lockout l;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return l;
    LockoutFile lf{};
    if (std::fread(&lf, sizeof(lf), 1, f) == 1 && lf.magic == LOCKOUT_MAGIC) {
        l.fails = lf.fails;
        l.until_tick = lf.until_tick;
    }
    std::fclose(f);
    return l;
}

void lockoutSave(const std::string& path, const Lockout& l) {
    if (l.fails == 0 && l.until_tick == 0) {
        std::remove(path.c_str());
        return;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    LockoutFile lf{LOCKOUT_MAGIC, l.fails, l.until_tick};
    std::fwrite(&lf, sizeof(lf), 1, f);
    std::fclose(f);
}

int lockoutRemaining(const Lockout& l, uint64_t now, int lockout_seconds) {
    if (l.until_tick <= now) return 0;
    uint64_t left = l.until_tick - now;
    if (left > static_cast<uint64_t>(lockout_seconds) * TICK_HZ) return 0; // stale (reboot)
    return static_cast<int>((left + TICK_HZ - 1) / TICK_HZ);
}

Attempt checkPin(const Config& cfg, const std::string& entered, Lockout& l, uint64_t now, int& tries_left) {
    tries_left = 0;
    if (cfg.max_attempts > 0 && lockoutRemaining(l, now, cfg.lockout_seconds) > 0) return Attempt::LockedOut;

    if (entered == cfg.pin) {
        l = Lockout{};
        return Attempt::Correct;
    }

    l.until_tick = 0;
    if (cfg.max_attempts <= 0) return Attempt::Wrong; // lockout disabled

    l.fails++;
    if (static_cast<int>(l.fails) >= cfg.max_attempts) {
        l.fails = 0;
        l.until_tick = now + static_cast<uint64_t>(cfg.lockout_seconds) * TICK_HZ;
        return Attempt::LockedOut;
    }
    tries_left = cfg.max_attempts - static_cast<int>(l.fails);
    return Attempt::Wrong;
}

} // namespace gate
