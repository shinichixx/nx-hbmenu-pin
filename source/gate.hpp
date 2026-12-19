// Config, unlock-session and wrong-PIN lockout logic.
// No libnx calls here: ticks and entropy are passed in, so this also runs on a PC for tests.
#pragma once

#include <cstdint>
#include <string>

namespace gate {

constexpr uint64_t TICK_HZ = 19200000; // Switch system tick frequency

struct Config {
    std::string pin;                    // 4-8 digits
    std::string real_hbmenu;            // where the real hbmenu.nro was moved to
    bool remember_session = true;       // stay unlocked until Album/the game is closed
    int max_attempts = 5;               // 0 = no lockout
    int lockout_seconds = 60;
};

// Returns false and fills err if the file is missing or the PIN is not 4-8 digits.
bool loadConfig(const std::string& path, Config& out, std::string& err);

// Per-process unlock token. The kernel gives every process its own random entropy,
// so a token written by one Album session never matches the next one.
struct Entropy { uint64_t a = 0, b = 0; };
bool sessionMatches(const std::string& path, Entropy e);
void sessionWrite(const std::string& path, Entropy e);
void sessionClear(const std::string& path);

struct Lockout {
    uint32_t fails = 0;
    uint64_t until_tick = 0;
};
Lockout lockoutLoad(const std::string& path);
void lockoutSave(const std::string& path, const Lockout& l);
// Seconds left (rounded up), 0 if not locked. A deadline further away than the
// configured lockout is treated as stale (the console rebooted and ticks restarted).
int lockoutRemaining(const Lockout& l, uint64_t now_tick, int lockout_seconds);

enum class Attempt { Correct, Wrong, LockedOut };
// Updates the lockout record. tries_left is set for Wrong.
Attempt checkPin(const Config& cfg, const std::string& entered, Lockout& l, uint64_t now_tick, int& tries_left);

bool fileExists(const std::string& path);

} // namespace gate
