// PC-side checks for gate logic + PNG previews of every screen.
// Build: g++ -std=gnu++17 -O2 -I../source tools/host_test.cpp ../source/gate.cpp ../source/ui.cpp $(pkg-config --cflags --libs freetype2)
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "gate.hpp"
#include "ui.hpp"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static void writeFile(const std::string& p, const std::string& s) {
    FILE* f = std::fopen(p.c_str(), "w"); std::fputs(s.c_str(), f); std::fclose(f);
}

static void savePpm(const std::string& path, const std::vector<uint16_t>& px) {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", ui::SCREEN_W, ui::SCREEN_H);
    for (uint16_t v : px) {
        unsigned char rgb[3] = {
            static_cast<unsigned char>(((v >> 11) & 0x1F) * 255 / 31),
            static_cast<unsigned char>(((v >> 5) & 0x3F) * 255 / 63),
            static_cast<unsigned char>((v & 0x1F) * 255 / 31)};
        std::fwrite(rgb, 3, 1, f);
    }
    std::fclose(f);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "/tmp/hbpin";
    const std::string font = argc > 2 ? argv[2] : "";

    // ---- config ----
    gate::Config cfg; std::string err;
    CHECK(!gate::loadConfig(dir + "/missing.ini", cfg, err));
    writeFile(dir + "/bad.ini", "[settings]\npin = 12a4\n");
    CHECK(!gate::loadConfig(dir + "/bad.ini", cfg, err));
    writeFile(dir + "/short.ini", "pin=123\n");
    CHECK(!gate::loadConfig(dir + "/short.ini", cfg, err));
    writeFile(dir + "/ok.ini", "; c\n[settings]\n PIN = 482913 \nremember_session = no\nmax_attempts=3\nlockout_seconds=2\n");
    CHECK(gate::loadConfig(dir + "/ok.ini", cfg, err));
    CHECK(cfg.pin == "482913");
    CHECK(!cfg.remember_session);
    CHECK(cfg.max_attempts == 3 && cfg.lockout_seconds == 5); // clamped to min 5
    CHECK(cfg.real_hbmenu == "sdmc:/config/hbmenu-pin/hbmenu.nro");

    // ---- session token ----
    const std::string sess = dir + "/session.bin";
    gate::sessionClear(sess);
    gate::Entropy e1{0x1111, 0x2222}, e2{0x1111, 0x3333};
    CHECK(!gate::sessionMatches(sess, e1));
    gate::sessionWrite(sess, e1);
    CHECK(gate::sessionMatches(sess, e1));
    CHECK(!gate::sessionMatches(sess, e2)); // new Album process -> locked again
    CHECK(!gate::sessionMatches(sess, gate::Entropy{0, 0}));
    gate::sessionClear(sess);
    CHECK(!gate::sessionMatches(sess, e1));

    // ---- wrong PIN / lockout ----
    const std::string lk = dir + "/lockout.bin";
    std::remove(lk.c_str());
    gate::Lockout l = gate::lockoutLoad(lk);
    uint64_t t = 1000 * gate::TICK_HZ;
    int left = 0;
    CHECK(gate::checkPin(cfg, "000000", l, t, left) == gate::Attempt::Wrong && left == 2);
    gate::lockoutSave(lk, l);
    l = gate::lockoutLoad(lk);                       // survives closing Album
    CHECK(l.fails == 1);
    CHECK(gate::checkPin(cfg, "111111", l, t, left) == gate::Attempt::Wrong && left == 1);
    CHECK(gate::checkPin(cfg, "222222", l, t, left) == gate::Attempt::LockedOut);
    CHECK(gate::lockoutRemaining(l, t, cfg.lockout_seconds) == 5);
    CHECK(gate::checkPin(cfg, "482913", l, t + gate::TICK_HZ, left) == gate::Attempt::LockedOut); // even right PIN
    CHECK(gate::lockoutRemaining(l, t + 5 * gate::TICK_HZ, cfg.lockout_seconds) == 0);
    CHECK(gate::checkPin(cfg, "482913", l, t + 6 * gate::TICK_HZ, left) == gate::Attempt::Correct);
    CHECK(l.fails == 0 && l.until_tick == 0);
    gate::lockoutSave(lk, l);
    CHECK(!gate::fileExists(lk));                   // cleaned up on success
    // reboot: ticks restart near 0, deadline looks far in the future -> ignored
    gate::Lockout stale{0, 5000 * gate::TICK_HZ};
    CHECK(gate::lockoutRemaining(stale, 3 * gate::TICK_HZ, cfg.lockout_seconds) == 0);
    // lockout disabled
    gate::Config nolock = cfg; nolock.max_attempts = 0;
    gate::Lockout l2;
    for (int i = 0; i < 20; ++i) CHECK(gate::checkPin(nolock, "9", l2, t, left) == gate::Attempt::Wrong);

    std::printf("logic checks: %s\n", failures ? "FAILED" : "all passed");

    // ---- previews ----
    if (!font.empty()) {
        FT_Library lib; FT_Face face;
        FT_Init_FreeType(&lib);
        if (FT_New_Face(lib, font.c_str(), 0, &face) != 0) { std::printf("font load failed\n"); return 1; }
        std::vector<uint16_t> fb(ui::SCREEN_W * ui::SCREEN_H);
        ui::Canvas cv{fb.data(), ui::SCREEN_W};

        ui::State s; s.pin_length = 4; s.entered = 2; s.focus = 7;
        ui::render(cv, face, s); savePpm(dir + "/1_pin.ppm", fb);

        s.entered = 0; s.focus = 4; s.message = "Wrong PIN. 2 tries left.";
        ui::render(cv, face, s); savePpm(dir + "/2_wrong.ppm", fb);

        ui::State lo; lo.screen = ui::Screen::Lockout; lo.lockout_seconds = 42;
        ui::render(cv, face, lo); savePpm(dir + "/3_lockout.ppm", fb);

        ui::State er; er.screen = ui::Screen::Error; er.error_title = "Real Homebrew Menu not found";
        er.error_body = "Copy the original hbmenu.nro to:\nsdmc:/config/hbmenu-pin/hbmenu.nro";
        ui::render(cv, face, er); savePpm(dir + "/4_error.ppm", fb);
        std::printf("previews written\n");
    }
    return failures ? 1 : 0;
}
