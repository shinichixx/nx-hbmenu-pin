// hbmenu PIN — sits at sd:/hbmenu.nro in front of the real Homebrew Menu.
//
// Atmosphère's homebrew loader (hbl) always loads sd:/hbmenu.nro first, and again every
// time a homebrew exits. This NRO asks for a PIN, then chainloads the real hbmenu.
// After a correct PIN, a per-process token is written so returning from a homebrew
// goes straight back to hbmenu; closing Album (or the game used for takeover) locks it again.

#include <switch.h>

#include <cstring>
#include <string>

#include "gate.hpp"
#include "ui.hpp"

extern "C" {
    extern u32 __nx_applet_exit_mode; // 1 = really close Album/the game on exit
}

namespace {

const std::string DIR          = "sdmc:/config/hbmenu-pin";
const std::string CONFIG_PATH  = DIR + "/config.ini";
const std::string SESSION_PATH = DIR + "/session.bin";
const std::string LOCKOUT_PATH = DIR + "/lockout.bin";
// Argument the real hbmenu sees, so it behaves as if it were loaded from the usual place.
const char* HBMENU_ARGV = "sdmc:/hbmenu.nro";

gate::Entropy processEntropy() {
    gate::Entropy e;
    svcGetInfo(&e.a, InfoType_RandomEntropy, INVALID_HANDLE, 0);
    svcGetInfo(&e.b, InfoType_RandomEntropy, INVALID_HANDLE, 1);
    return e;
}

enum class Outcome { Unlocked, Exit };

class Screen {
public:
    bool init() {
        if (R_FAILED(framebufferCreate(&fb_, nwindowGetDefault(), ui::SCREEN_W, ui::SCREEN_H, PIXEL_FORMAT_RGB_565, 2)))
            return false;
        framebufferMakeLinear(&fb_);
        fb_ok_ = true;

        if (R_SUCCEEDED(plInitialize(PlServiceType_User))) {
            pl_ok_ = true;
            PlFontData font{};
            if (FT_Init_FreeType(&ft_) == 0 &&
                R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
                FT_New_Memory_Face(ft_, static_cast<const FT_Byte*>(font.address), font.size, 0, &face_);
            }
        }
        return true;
    }

    void draw(const ui::State& s) {
        u32 stride = 0;
        auto* px = static_cast<u16*>(framebufferBegin(&fb_, &stride));
        ui::render({px, static_cast<u32>(stride / sizeof(u16))}, face_, s);
        framebufferEnd(&fb_);
    }

    ~Screen() {
        if (face_) FT_Done_Face(face_);
        if (ft_) FT_Done_FreeType(ft_);
        if (pl_ok_) plExit();
        if (fb_ok_) framebufferClose(&fb_);
    }

private:
    Framebuffer fb_{};
    bool fb_ok_ = false, pl_ok_ = false;
    FT_Library ft_ = nullptr;
    FT_Face face_ = nullptr;
};

// Shows a message until B/+ is pressed.
void showError(Screen& scr, PadState& pad, const std::string& title, const std::string& body) {
    ui::State s;
    s.screen = ui::Screen::Error;
    s.error_title = title;
    s.error_body = body;
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & (HidNpadButton_B | HidNpadButton_Plus)) break;
        scr.draw(s);
    }
}

Outcome askPin(Screen& scr, PadState& pad, const gate::Config& cfg) {
    gate::Lockout lock = gate::lockoutLoad(LOCKOUT_PATH);
    const auto& keys = ui::keypad();

    ui::State s;
    s.pin_length = static_cast<int>(cfg.pin.size());
    std::string entered;

    bool touching = false;
    int stick_prev_x = 0, stick_prev_y = 0;
    u64 stick_next = 0;
    u64 shake_until = 0, press_until = 0;

    while (appletMainLoop()) {
        const u64 now = armGetSystemTick();
        padUpdate(&pad);
        const u64 down = padGetButtonsDown(&pad);

        if (down & (HidNpadButton_B | HidNpadButton_Plus)) return Outcome::Exit;

        // Lockout countdown
        int remaining = cfg.max_attempts > 0 ? gate::lockoutRemaining(lock, now, cfg.lockout_seconds) : 0;
        if (remaining > 0) {
            s.screen = ui::Screen::Lockout;
            s.lockout_seconds = remaining;
            entered.clear();
            s.message.clear();
            scr.draw(s);
            continue;
        }
        if (s.screen == ui::Screen::Lockout) {
            s.screen = ui::Screen::Pin;
            lock.until_tick = 0;
            gate::lockoutSave(LOCKOUT_PATH, lock);
        }

        // Navigation: D-pad or left stick with repeat
        HidAnalogStickState st = padGetStickPos(&pad, 0);
        int sx = st.x > 16000 ? 1 : st.x < -16000 ? -1 : 0;
        int sy = st.y > 16000 ? -1 : st.y < -16000 ? 1 : 0;
        bool stick_fire = false;
        if (sx || sy) {
            if (sx != stick_prev_x || sy != stick_prev_y) { stick_fire = true; stick_next = now + gate::TICK_HZ / 4; }
            else if (now >= stick_next) { stick_fire = true; stick_next = now + gate::TICK_HZ / 8; }
        }
        stick_prev_x = sx; stick_prev_y = sy;

        int col = s.focus % 3, row = s.focus / 3;
        if ((down & HidNpadButton_Left)  || (stick_fire && sx < 0)) col = (col + 2) % 3;
        if ((down & HidNpadButton_Right) || (stick_fire && sx > 0)) col = (col + 1) % 3;
        if ((down & HidNpadButton_Up)    || (stick_fire && sy < 0)) row = (row + 3) % 4;
        if ((down & HidNpadButton_Down)  || (stick_fire && sy > 0)) row = (row + 1) % 4;
        s.focus = row * 3 + col;

        // Which key (if any) was activated this frame
        int activated = -1;
        if (down & HidNpadButton_A) activated = s.focus;

        HidTouchScreenState ts{};
        if (hidGetTouchScreenStates(&ts, 1) > 0 && ts.count > 0) {
            if (!touching) {
                int tx = static_cast<int>(ts.touches[0].x), ty = static_cast<int>(ts.touches[0].y);
                for (int i = 0; i < static_cast<int>(keys.size()); ++i)
                    if (keys[i].rect.contains(tx, ty)) { activated = i; s.focus = i; break; }
            }
            touching = true;
        } else {
            touching = false;
        }

        int value = activated >= 0 ? keys[activated].value : 99;
        if (down & HidNpadButton_X) value = ui::KEY_DELETE;
        if (down & HidNpadButton_Y) value = ui::KEY_CLEAR;

        if (activated >= 0) { s.pressed = activated; press_until = now + gate::TICK_HZ / 10; }
        if (value != 99) s.message.clear();

        if (value == ui::KEY_DELETE) { if (!entered.empty()) entered.pop_back(); }
        else if (value == ui::KEY_CLEAR) entered.clear();
        else if (value >= 0 && value <= 9 && static_cast<int>(entered.size()) < s.pin_length) {
            entered.push_back(static_cast<char>('0' + value));
        }

        s.entered = static_cast<int>(entered.size());

        if (s.entered == s.pin_length && value >= 0 && value <= 9) {
            s.pressed = -1;
            scr.draw(s); // show the last dot before checking
            int tries_left = 0;
            gate::Attempt r = gate::checkPin(cfg, entered, lock, armGetSystemTick(), tries_left);
            gate::lockoutSave(LOCKOUT_PATH, lock);
            entered.clear();
            s.entered = 0;
            if (r == gate::Attempt::Correct) return Outcome::Unlocked;
            if (r == gate::Attempt::Wrong) {
                s.message = cfg.max_attempts > 0
                    ? "Wrong PIN. " + std::to_string(tries_left) + (tries_left == 1 ? " try" : " tries") + " left."
                    : "Wrong PIN.";
                shake_until = armGetSystemTick() + gate::TICK_HZ / 3;
            }
            continue; // LockedOut is picked up at the top of the loop
        }

        s.shake = now < shake_until && ((now / (gate::TICK_HZ / 30)) % 2 == 0);
        if (now >= press_until) s.pressed = -1;
        scr.draw(s);
    }
    return Outcome::Exit; // HOME/close requested by the system
}

void chainload(const gate::Config& cfg) {
    envSetNextLoad(cfg.real_hbmenu.c_str(), HBMENU_ARGV);
}

} // namespace

int main(int, char**) {
    gate::Config cfg;
    std::string err;
    const bool cfg_ok = gate::loadConfig(CONFIG_PATH, cfg, err);
    const gate::Entropy ent = processEntropy();

    // Fast path: already unlocked in this Album session -> straight to hbmenu, no screen.
    if (cfg_ok && envHasNextLoad() && cfg.remember_session &&
        gate::sessionMatches(SESSION_PATH, ent) && gate::fileExists(cfg.real_hbmenu)) {
        chainload(cfg);
        return 0;
    }

    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    hidInitializeTouchScreen();

    Outcome outcome = Outcome::Exit;
    {
        Screen scr;
        if (!scr.init()) {
            __nx_applet_exit_mode = 1;
            return 0;
        }

        if (!envHasNextLoad()) {
            showError(scr, pad, "Can't start the Homebrew Menu",
                      "This must be launched by Atmosphère's homebrew loader\n(through Album or a game, holding R).");
        } else if (!cfg_ok) {
            showError(scr, pad, "hbmenu PIN is not set up", err);
        } else if (!gate::fileExists(cfg.real_hbmenu)) {
            showError(scr, pad, "Real Homebrew Menu not found",
                      "Copy the original hbmenu.nro to:\n" + cfg.real_hbmenu);
        } else {
            outcome = askPin(scr, pad, cfg);
        }
    } // screen released before handing over

    if (outcome == Outcome::Unlocked) {
        if (cfg.remember_session) gate::sessionWrite(SESSION_PATH, ent);
        chainload(cfg);
        return 0;
    }

    gate::sessionClear(SESSION_PATH);
    __nx_applet_exit_mode = 1; // close Album instead of reloading this screen
    return 0;
}
