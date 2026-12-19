// Software renderer for the PIN screen (RGB565 framebuffer, FreeType text).
// Kept free of libnx calls so it can also be compiled on a PC for previews.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace ui {

constexpr int SCREEN_W = 1280;
constexpr int SCREEN_H = 720;

struct Color { uint8_t r, g, b; };

struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

struct Canvas {
    uint16_t* px = nullptr;
    uint32_t stride = 0; // in pixels
};

// Keypad: 1-9, then CLR, 0, DEL
enum KeyValue { KEY_CLEAR = -1, KEY_DELETE = -2 };
struct Key { const char* label; int value; Rect rect; };
const std::vector<Key>& keypad();

enum class Screen { Pin, Lockout, Error };

struct State {
    Screen screen = Screen::Pin;
    int pin_length = 4;        // number of slots to show
    int entered = 0;           // digits typed so far
    int focus = 4;             // focused key index (0-11), 4 = "5"
    int pressed = -1;          // key drawn as pressed this frame
    std::string message;       // red line under the dots (wrong PIN etc.)
    std::string error_title;   // Error screen
    std::string error_body;    // Error screen, '\n' separated lines
    int lockout_seconds = 0;   // Lockout screen countdown
    bool shake = false;        // offset the dots after a wrong PIN
};

void render(Canvas c, FT_Face face, const State& s);

} // namespace ui
