#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui {
namespace {

constexpr Color BG        = { 30,  31,  36};
constexpr Color PANEL     = { 41,  43,  51};
constexpr Color KEY       = { 55,  58,  69};
constexpr Color KEY_PRESS = { 78,  84, 100};
constexpr Color ACCENT    = {  0, 194, 255};
constexpr Color TEXT      = {245, 246, 250};
constexpr Color SUBTEXT   = {160, 165, 180};
constexpr Color LOCK      = {245, 166,  35};
constexpr Color ERR       = {255,  95, 100};
constexpr Color SLOT      = { 88,  92, 108};
constexpr Color DIVIDER   = { 70,  73,  86};

inline uint16_t pack(Color c) {
    return static_cast<uint16_t>(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
}

inline void blend(uint16_t& dst, Color c, int a) {
    if (a <= 0) return;
    if (a >= 255) { dst = pack(c); return; }
    int dr = ((dst >> 11) & 0x1F) * 255 / 31;
    int dg = ((dst >> 5) & 0x3F) * 255 / 63;
    int db = (dst & 0x1F) * 255 / 31;
    int inv = 255 - a;
    Color o = {
        static_cast<uint8_t>((c.r * a + dr * inv) / 255),
        static_cast<uint8_t>((c.g * a + dg * inv) / 255),
        static_cast<uint8_t>((c.b * a + db * inv) / 255),
    };
    dst = pack(o);
}

void clear(Canvas cv, Color c) {
    uint16_t v = pack(c);
    for (int y = 0; y < SCREEN_H; ++y) {
        uint16_t* row = cv.px + y * cv.stride;
        for (int x = 0; x < SCREEN_W; ++x) row[x] = v;
    }
}

void fillRect(Canvas cv, Rect r, Color c) {
    int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
    int x1 = std::min(SCREEN_W, r.x + r.w), y1 = std::min(SCREEN_H, r.y + r.h);
    uint16_t v = pack(c);
    for (int y = y0; y < y1; ++y) {
        uint16_t* row = cv.px + y * cv.stride;
        for (int x = x0; x < x1; ++x) row[x] = v;
    }
}

// Anti-aliased rounded rectangle (filled).
void fillRound(Canvas cv, Rect r, int rad, Color c) {
    rad = std::min(rad, std::min(r.w, r.h) / 2);
    int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
    int x1 = std::min(SCREEN_W, r.x + r.w), y1 = std::min(SCREEN_H, r.y + r.h);
    for (int y = y0; y < y1; ++y) {
        uint16_t* row = cv.px + y * cv.stride;
        for (int x = x0; x < x1; ++x) {
            float px = x + 0.5f, py = y + 0.5f;
            float cx = std::clamp(px, float(r.x + rad), float(r.x + r.w - rad));
            float cy = std::clamp(py, float(r.y + rad), float(r.y + r.h - rad));
            float dx = px - cx, dy = py - cy;
            float d = std::sqrt(dx * dx + dy * dy) - rad;
            int a = static_cast<int>(std::clamp(0.5f - d, 0.0f, 1.0f) * 255.0f);
            blend(row[x], c, a);
        }
    }
}

// Anti-aliased circle; thickness <= 0 means filled.
void circle(Canvas cv, float cx, float cy, float rad, Color c, float thickness = 0) {
    int x0 = std::max(0, int(cx - rad - 2)), y0 = std::max(0, int(cy - rad - 2));
    int x1 = std::min(SCREEN_W, int(cx + rad + 2)), y1 = std::min(SCREEN_H, int(cy + rad + 2));
    for (int y = y0; y < y1; ++y) {
        uint16_t* row = cv.px + y * cv.stride;
        for (int x = x0; x < x1; ++x) {
            float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
            float cov = std::clamp(rad - d + 0.5f, 0.0f, 1.0f);
            if (thickness > 0) cov = std::min(cov, std::clamp(d - (rad - thickness) + 0.5f, 0.0f, 1.0f));
            blend(row[x], c, static_cast<int>(cov * 255));
        }
    }
}

// Upper half of a ring (for the padlock shackle).
void arcTop(Canvas cv, float cx, float cy, float rad, float thickness, Color c) {
    int x0 = int(cx - rad - 2), y0 = int(cy - rad - 2);
    int x1 = int(cx + rad + 2), y1 = int(cy + 1);
    for (int y = std::max(0, y0); y < std::min(SCREEN_H, y1); ++y) {
        uint16_t* row = cv.px + y * cv.stride;
        for (int x = std::max(0, x0); x < std::min(SCREEN_W, x1); ++x) {
            float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
            float cov = std::min(std::clamp(rad - d + 0.5f, 0.0f, 1.0f),
                                 std::clamp(d - (rad - thickness) + 0.5f, 0.0f, 1.0f));
            blend(row[x], c, static_cast<int>(cov * 255));
        }
    }
}

uint32_t nextCodepoint(const std::string& s, size_t& i) {
    unsigned char c = s[i];
    uint32_t cp; int n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c >> 5) == 0x6) { cp = c & 0x1F; n = 2; }
    else if ((c >> 4) == 0xE) { cp = c & 0x0F; n = 3; }
    else { cp = c & 0x07; n = 4; }
    for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (s[i + k] & 0x3F);
    i += n;
    return cp;
}

int textWidth(FT_Face f, int size, const std::string& t) {
    if (!f) return 0;
    FT_Set_Pixel_Sizes(f, 0, size);
    int w = 0;
    for (size_t i = 0; i < t.size();) {
        uint32_t cp = nextCodepoint(t, i);
        if (FT_Load_Char(f, cp, FT_LOAD_DEFAULT) == 0) w += f->glyph->advance.x >> 6;
    }
    return w;
}

enum Align { LEFT, CENTER, RIGHT };

// y is the vertical centre of the text line.
void text(Canvas cv, FT_Face f, int size, const std::string& t, int x, int y, Color c, Align al = LEFT) {
    if (!f || t.empty()) return;
    int w = textWidth(f, size, t);
    int pen = al == CENTER ? x - w / 2 : al == RIGHT ? x - w : x;
    FT_Set_Pixel_Sizes(f, 0, size);
    int asc = f->size->metrics.ascender >> 6, desc = -(f->size->metrics.descender >> 6);
    int base = y + (asc - desc) / 2;
    for (size_t i = 0; i < t.size();) {
        uint32_t cp = nextCodepoint(t, i);
        if (FT_Load_Char(f, cp, FT_LOAD_RENDER) != 0) continue;
        FT_GlyphSlot g = f->glyph;
        const FT_Bitmap& b = g->bitmap;
        int gx = pen + g->bitmap_left, gy = base - g->bitmap_top;
        for (unsigned by = 0; by < b.rows; ++by) {
            int py = gy + int(by);
            if (py < 0 || py >= SCREEN_H) continue;
            uint16_t* row = cv.px + py * cv.stride;
            const unsigned char* src = b.buffer + by * b.pitch;
            for (unsigned bx = 0; bx < b.width; ++bx) {
                int px = gx + int(bx);
                if (px >= 0 && px < SCREEN_W) blend(row[px], c, src[bx]);
            }
        }
        pen += g->advance.x >> 6;
    }
}

void padlock(Canvas cv, int cx, int cy, Color c) {
    arcTop(cv, cx, cy - 4, 17, 6, c);
    fillRect(cv, {cx - 17, cy - 5, 6, 8}, c);
    fillRect(cv, {cx + 11, cy - 5, 6, 8}, c);
    fillRound(cv, {cx - 25, cy + 2, 50, 38}, 7, c);
    circle(cv, cx, cy + 17, 5, BG);
    fillRect(cv, {cx - 2, cy + 19, 4, 11}, BG);
}

// Switch-style button glyph: filled circle with a letter.
int buttonHint(Canvas cv, FT_Face f, int right_x, int y, const char* letter, const std::string& label) {
    int lw = textWidth(f, 22, label);
    int x = right_x - lw;
    text(cv, f, 22, label, x, y, TEXT);
    x -= 12 + 15;
    circle(cv, x, y, 15, TEXT);
    text(cv, f, 18, letter, x, y, BG, CENTER);
    return x - 15 - 34;
}

void footer(Canvas cv, FT_Face f, const std::vector<std::pair<const char*, std::string>>& hints) {
    fillRect(cv, {30, 646, SCREEN_W - 60, 1}, DIVIDER);
    int x = SCREEN_W - 60;
    for (auto& h : hints) x = buttonHint(cv, f, x, 684, h.first, h.second);
    text(cv, f, 20, "hbmenu PIN", 60, 684, SUBTEXT);
}

void header(Canvas cv, FT_Face f, Color lock_color, const std::string& title, const std::string& sub) {
    padlock(cv, SCREEN_W / 2, 62, lock_color);
    text(cv, f, 34, title, SCREEN_W / 2, 140, TEXT, CENTER);
    text(cv, f, 22, sub, SCREEN_W / 2, 182, SUBTEXT, CENTER);
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t nl = s.find('\n', start);
        out.push_back(s.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

} // namespace

const std::vector<Key>& keypad() {
    static std::vector<Key> keys = [] {
        static const char* labels[12] = {"1","2","3","4","5","6","7","8","9","CLR","0","DEL"};
        static const int values[12] = {1,2,3,4,5,6,7,8,9,KEY_CLEAR,0,KEY_DELETE};
        const int bw = 136, bh = 70, gx = 16, gy = 12;
        const int x0 = (SCREEN_W - (3 * bw + 2 * gx)) / 2, y0 = 300;
        std::vector<Key> k;
        for (int i = 0; i < 12; ++i)
            k.push_back({labels[i], values[i], {x0 + (i % 3) * (bw + gx), y0 + (i / 3) * (bh + gy), bw, bh}});
        return k;
    }();
    return keys;
}

void render(Canvas cv, FT_Face f, const State& s) {
    clear(cv, BG);

    if (s.screen == Screen::Error) {
        header(cv, f, ERR, s.error_title, "");
        auto lines = splitLines(s.error_body);
        int y = 250;
        for (auto& l : lines) { text(cv, f, 24, l, SCREEN_W / 2, y, SUBTEXT, CENTER); y += 40; }
        footer(cv, f, {{"B", "Exit"}});
        return;
    }

    if (s.screen == Screen::Lockout) {
        header(cv, f, ERR, "Too many wrong PINs", "The Homebrew Menu is locked for a while.");
        fillRound(cv, {SCREEN_W / 2 - 170, 300, 340, 150}, 18, PANEL);
        text(cv, f, 64, std::to_string(s.lockout_seconds), SCREEN_W / 2, 360, TEXT, CENTER);
        text(cv, f, 22, "seconds left", SCREEN_W / 2, 420, SUBTEXT, CENTER);
        footer(cv, f, {{"B", "Exit"}});
        return;
    }

    header(cv, f, LOCK, "Homebrew Menu is locked", "Enter your PIN to continue");

    // PIN slots
    const int slot = 22, gap = 26;
    int total = s.pin_length * slot + (s.pin_length - 1) * gap;
    int sx = (SCREEN_W - total) / 2 + (s.shake ? 10 : 0);
    for (int i = 0; i < s.pin_length; ++i) {
        float cx = sx + i * (slot + gap) + slot / 2.0f;
        if (i < s.entered) circle(cv, cx, 234, slot / 2.0f, ACCENT);
        else circle(cv, cx, 234, slot / 2.0f, SLOT, 2.5f);
    }
    if (!s.message.empty()) text(cv, f, 20, s.message, SCREEN_W / 2, 272, ERR, CENTER);

    // Keypad
    const auto& keys = keypad();
    for (int i = 0; i < int(keys.size()); ++i) {
        const Key& k = keys[i];
        bool focused = (i == s.focus);
        if (focused) fillRound(cv, {k.rect.x - 4, k.rect.y - 4, k.rect.w + 8, k.rect.h + 8}, 16, ACCENT);
        fillRound(cv, k.rect, 12, i == s.pressed ? KEY_PRESS : KEY);
        bool small = k.value < 0;
        text(cv, f, small ? 22 : 34, k.label, k.rect.x + k.rect.w / 2, k.rect.y + k.rect.h / 2,
             small ? SUBTEXT : TEXT, CENTER);
    }

    footer(cv, f, {{"A", "OK"}, {"B", "Exit"}, {"X", "Delete"}, {"Y", "Clear"}});
}

} // namespace ui
