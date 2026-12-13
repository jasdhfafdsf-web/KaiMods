#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "util.h"

// The dark set: soft charcoal and greys, off-white words, light grey for
// what's picked. Not pure black and white, which glare: words are about
// 12 to 14 times brighter than what's behind them (well past the 7:1 that
// reads easily), small words about 6 to 7 times.
static const UiTheme DARK = {
    .bg_top = GFX_RGB(23, 23, 23),       .bg_bottom = GFX_RGB(27, 27, 27),
    .surface = GFX_RGB(36, 36, 36),      .surface2 = GFX_RGB(50, 50, 50),      .outline = GFX_RGB(70, 70, 70),
    .text = GFX_RGB(226, 226, 226),      .text2 = GFX_RGB(166, 166, 166),      .text3 = GFX_RGB(116, 116, 116),
    .accent = GFX_RGB(206, 206, 206),    .accent_dim = GFX_RGB(62, 62, 62),    .on_accent = GFX_RGB(22, 22, 22),
    .on = GFX_RGB(206, 206, 206),        .on_dim = GFX_RGB(62, 62, 62),        .on_ink = GFX_RGB(22, 22, 22),
    .warn = GFX_RGB(172, 172, 172),      .warn_dim = GFX_RGB(56, 56, 56),
    .danger = GFX_RGB(140, 140, 140),    .danger_dim = GFX_RGB(50, 50, 50),
    .info = GFX_RGB(192, 192, 192),      .info_dim = GFX_RGB(58, 58, 58),
    .game_box = GFX_RGB(36, 36, 36),     .game_box_sel = GFX_RGB(50, 50, 50),
    .top_bar = GFX_RGB(36, 36, 36),      .button = GFX_RGB(64, 64, 64),        .scrim = GFX_RGB(0, 0, 0),
    .button_ink = GFX_RGB(226, 226, 226),
};

// The light set: white and greys, black words, black for what's picked.
static const UiTheme LIGHT = {
    .bg_top = GFX_RGB(246, 246, 246),    .bg_bottom = GFX_RGB(234, 234, 234),
    .surface = GFX_RGB(255, 255, 255),   .surface2 = GFX_RGB(238, 238, 238),   .outline = GFX_RGB(212, 212, 212),
    .text = GFX_RGB(14, 14, 14),         .text2 = GFX_RGB(84, 84, 84),         .text3 = GFX_RGB(136, 136, 136),
    .accent = GFX_RGB(18, 18, 18),       .accent_dim = GFX_RGB(226, 226, 226), .on_accent = GFX_RGB(255, 255, 255),
    .on = GFX_RGB(18, 18, 18),           .on_dim = GFX_RGB(228, 228, 228),     .on_ink = GFX_RGB(255, 255, 255),
    .warn = GFX_RGB(96, 96, 96),         .warn_dim = GFX_RGB(232, 232, 232),
    .danger = GFX_RGB(116, 116, 116),    .danger_dim = GFX_RGB(236, 236, 236),
    .info = GFX_RGB(56, 56, 56),         .info_dim = GFX_RGB(230, 230, 230),
    .game_box = GFX_RGB(255, 255, 255),  .game_box_sel = GFX_RGB(238, 238, 238),
    .top_bar = GFX_RGB(255, 255, 255),   .button = GFX_RGB(228, 228, 228),     .scrim = GFX_RGB(255, 255, 255),
    .button_ink = GFX_RGB(14, 14, 14),
};

// Themes after a game series: the series' own colours for what's picked, on,
// warned of and told about, over greys tinted its way. Kept soft (no bright
// backgrounds), with words as easy to read as in the plain sets.

// Mario: red caps, blue overalls, coin yellow, pipe green.
static const UiTheme MARIO_DARK = {
    .bg_top = GFX_RGB(29, 22, 24),       .bg_bottom = GFX_RGB(33, 25, 27),
    .surface = GFX_RGB(44, 34, 36),      .surface2 = GFX_RGB(61, 47, 49),      .outline = GFX_RGB(86, 68, 70),
    .text = GFX_RGB(240, 234, 230),      .text2 = GFX_RGB(184, 172, 170),      .text3 = GFX_RGB(132, 120, 118),
    .accent = GFX_RGB(232, 64, 52),      .accent_dim = GFX_RGB(80, 36, 34),    .on_accent = GFX_RGB(255, 255, 255),
    .on = GFX_RGB(96, 192, 92),          .on_dim = GFX_RGB(38, 66, 40),        .on_ink = GFX_RGB(14, 22, 14),
    .warn = GFX_RGB(250, 206, 44),       .warn_dim = GFX_RGB(74, 62, 22),
    .danger = GFX_RGB(240, 92, 80),      .danger_dim = GFX_RGB(82, 34, 32),
    .info = GFX_RGB(70, 172, 232),       .info_dim = GFX_RGB(26, 58, 76),
    .game_box = GFX_RGB(44, 34, 36),     .game_box_sel = GFX_RGB(61, 47, 49),
    .top_bar = GFX_RGB(44, 34, 36),      .button = GFX_RGB(80, 62, 64),        .scrim = GFX_RGB(0, 0, 0),
    .button_ink = GFX_RGB(240, 234, 230),
};
static const UiTheme MARIO_LIGHT = {
    .bg_top = GFX_RGB(252, 248, 240),    .bg_bottom = GFX_RGB(244, 236, 224),
    .surface = GFX_RGB(255, 255, 255),   .surface2 = GFX_RGB(247, 239, 231),   .outline = GFX_RGB(228, 214, 206),
    .text = GFX_RGB(30, 18, 18),         .text2 = GFX_RGB(98, 80, 78),         .text3 = GFX_RGB(146, 132, 130),
    .accent = GFX_RGB(212, 36, 30),      .accent_dim = GFX_RGB(250, 224, 220), .on_accent = GFX_RGB(255, 255, 255),
    .on = GFX_RGB(52, 150, 60),          .on_dim = GFX_RGB(224, 242, 222),     .on_ink = GFX_RGB(255, 255, 255),
    .warn = GFX_RGB(176, 128, 0),        .warn_dim = GFX_RGB(252, 240, 200),
    .danger = GFX_RGB(200, 40, 34),      .danger_dim = GFX_RGB(250, 226, 222),
    .info = GFX_RGB(20, 118, 190),       .info_dim = GFX_RGB(222, 238, 250),
    .game_box = GFX_RGB(255, 255, 255),  .game_box_sel = GFX_RGB(247, 239, 231),
    .top_bar = GFX_RGB(255, 255, 255),   .button = GFX_RGB(240, 228, 222),     .scrim = GFX_RGB(255, 255, 255),
    .button_ink = GFX_RGB(30, 18, 18),
};

// Zelda: Hylian gold, forest green, Sheikah blue.
static const UiTheme ZELDA_DARK = {
    .bg_top = GFX_RGB(18, 24, 21),       .bg_bottom = GFX_RGB(21, 28, 24),
    .surface = GFX_RGB(30, 40, 35),      .surface2 = GFX_RGB(43, 56, 49),      .outline = GFX_RGB(66, 84, 74),
    .text = GFX_RGB(238, 232, 212),      .text2 = GFX_RGB(178, 170, 148),      .text3 = GFX_RGB(126, 122, 106),
    .accent = GFX_RGB(216, 180, 94),     .accent_dim = GFX_RGB(66, 58, 34),    .on_accent = GFX_RGB(22, 20, 10),
    .on = GFX_RGB(86, 198, 208),         .on_dim = GFX_RGB(26, 62, 66),        .on_ink = GFX_RGB(10, 22, 24),
    .warn = GFX_RGB(228, 172, 72),       .warn_dim = GFX_RGB(70, 54, 26),
    .danger = GFX_RGB(216, 98, 80),      .danger_dim = GFX_RGB(72, 36, 30),
    .info = GFX_RGB(132, 190, 142),      .info_dim = GFX_RGB(36, 60, 42),
    .game_box = GFX_RGB(30, 40, 35),     .game_box_sel = GFX_RGB(43, 56, 49),
    .top_bar = GFX_RGB(30, 40, 35),      .button = GFX_RGB(58, 74, 64),        .scrim = GFX_RGB(0, 0, 0),
    .button_ink = GFX_RGB(238, 232, 212),
};
static const UiTheme ZELDA_LIGHT = {
    .bg_top = GFX_RGB(245, 240, 227),    .bg_bottom = GFX_RGB(234, 228, 210),
    .surface = GFX_RGB(252, 249, 240),   .surface2 = GFX_RGB(240, 234, 218),   .outline = GFX_RGB(214, 204, 180),
    .text = GFX_RGB(28, 36, 28),         .text2 = GFX_RGB(84, 90, 74),         .text3 = GFX_RGB(134, 134, 116),
    .accent = GFX_RGB(146, 108, 28),     .accent_dim = GFX_RGB(238, 226, 192), .on_accent = GFX_RGB(255, 255, 255),
    .on = GFX_RGB(28, 126, 138),         .on_dim = GFX_RGB(214, 236, 236),     .on_ink = GFX_RGB(255, 255, 255),
    .warn = GFX_RGB(166, 110, 10),       .warn_dim = GFX_RGB(246, 232, 200),
    .danger = GFX_RGB(176, 64, 46),      .danger_dim = GFX_RGB(246, 222, 214),
    .info = GFX_RGB(46, 110, 70),        .info_dim = GFX_RGB(220, 236, 222),
    .game_box = GFX_RGB(252, 249, 240),  .game_box_sel = GFX_RGB(240, 234, 218),
    .top_bar = GFX_RGB(252, 249, 240),   .button = GFX_RGB(232, 224, 204),     .scrim = GFX_RGB(255, 255, 255),
    .button_ink = GFX_RGB(28, 36, 28),
};

// Pokémon: the logo's yellow and blue, the Poké Ball's red.
static const UiTheme POKEMON_DARK = {
    .bg_top = GFX_RGB(20, 22, 32),       .bg_bottom = GFX_RGB(24, 26, 38),
    .surface = GFX_RGB(34, 38, 54),      .surface2 = GFX_RGB(48, 54, 76),      .outline = GFX_RGB(72, 80, 106),
    .text = GFX_RGB(240, 240, 246),      .text2 = GFX_RGB(178, 182, 200),      .text3 = GFX_RGB(122, 128, 150),
    .accent = GFX_RGB(255, 203, 5),      .accent_dim = GFX_RGB(72, 62, 22),    .on_accent = GFX_RGB(20, 20, 30),
    .on = GFX_RGB(92, 152, 232),         .on_dim = GFX_RGB(30, 48, 82),        .on_ink = GFX_RGB(255, 255, 255),
    .warn = GFX_RGB(255, 162, 44),       .warn_dim = GFX_RGB(76, 52, 22),
    .danger = GFX_RGB(240, 64, 52),      .danger_dim = GFX_RGB(82, 30, 28),
    .info = GFX_RGB(124, 172, 240),      .info_dim = GFX_RGB(32, 50, 86),
    .game_box = GFX_RGB(34, 38, 54),     .game_box_sel = GFX_RGB(48, 54, 76),
    .top_bar = GFX_RGB(34, 38, 54),      .button = GFX_RGB(62, 68, 94),        .scrim = GFX_RGB(0, 0, 0),
    .button_ink = GFX_RGB(240, 240, 246),
};
static const UiTheme POKEMON_LIGHT = {
    .bg_top = GFX_RGB(246, 247, 252),    .bg_bottom = GFX_RGB(234, 237, 247),
    .surface = GFX_RGB(255, 255, 255),   .surface2 = GFX_RGB(238, 241, 250),   .outline = GFX_RGB(212, 218, 234),
    .text = GFX_RGB(16, 20, 40),         .text2 = GFX_RGB(78, 86, 116),        .text3 = GFX_RGB(132, 140, 166),
    .accent = GFX_RGB(42, 117, 187),     .accent_dim = GFX_RGB(222, 233, 248), .on_accent = GFX_RGB(255, 255, 255),
    .on = GFX_RGB(240, 186, 0),          .on_dim = GFX_RGB(252, 241, 198),     .on_ink = GFX_RGB(20, 20, 30),
    .warn = GFX_RGB(196, 120, 0),        .warn_dim = GFX_RGB(252, 236, 206),
    .danger = GFX_RGB(214, 40, 30),      .danger_dim = GFX_RGB(250, 222, 220),
    .info = GFX_RGB(42, 117, 187),       .info_dim = GFX_RGB(222, 233, 248),
    .game_box = GFX_RGB(255, 255, 255),  .game_box_sel = GFX_RGB(238, 241, 250),
    .top_bar = GFX_RGB(255, 255, 255),   .button = GFX_RGB(226, 230, 244),     .scrim = GFX_RGB(255, 255, 255),
    .button_ink = GFX_RGB(16, 20, 40),
};

const char *const UI_THEME_NAMES[UI_THEMES] = {"Plain", "Mario", "Zelda", "Pok\u00e9mon"};
static const UiTheme *const SETS[UI_THEMES][2] = {
    {&DARK, &LIGHT},
    {&MARIO_DARK, &MARIO_LIGHT},
    {&ZELDA_DARK, &ZELDA_LIGHT},
    {&POKEMON_DARK, &POKEMON_LIGHT},
};

UiTheme g_ui = DARK;
static bool s_light;

// 0 (black) to 255 (white): how light a colour looks.
static int lightness(Color c)
{
    int r = c & 0xFF, g = c >> 8 & 0xFF, b = c >> 16 & 0xFF;
    return (r * 299 + g * 587 + b * 114) / 1000;
}

Color uiInkOn(Color c)
{
    return lightness(c) > 160 ? GFX_RGB(12, 12, 12) : GFX_RGB(255, 255, 255);
}

void uiThemeSet(int theme, bool light)
{
    if (theme < 0 || theme >= UI_THEMES)
        theme = 0;
    s_light = light;
    g_ui = *SETS[theme][light ? 1 : 0];
}

Color uiThemeAccent(int theme, bool light)
{
    if (theme < 0 || theme >= UI_THEMES)
        theme = 0;
    return SETS[theme][light ? 1 : 0]->accent;
}

void uiBackground(void)
{
    gfxGradientV(0, 0, GFX_WIDTH, GFX_HEIGHT, g_ui.bg_top, g_ui.bg_bottom);
    // A soft glow behind the top bar.
    for (int i = 0; i < 6; i++)
        gfxBlendRect(0, 0, GFX_WIDTH, 72 - i * 12, C_ACCENT, s_light ? 3 : 4);
}

void uiRing(int x, int y, int w, int h, int radius, int t, Color color)
{
    // The outer shape: the caller draws the inside over it (a card, a picture).
    gfxFillRoundRect(x - t, y - t, w + 2 * t, h + 2 * t, radius + t, color);
}

void uiCardColored(int x, int y, int w, int h, bool selected, Color fill, Color fill_sel)
{
    if (selected) {
        uiRing(x, y, w, h, 16, 3, C_ACCENT);
        gfxFillRoundRect(x, y, w, h, 16, fill_sel);
    } else {
        gfxFillRoundRect(x, y, w, h, 16, fill);
    }
}

void uiCard(int x, int y, int w, int h, bool selected)
{
    uiCardColored(x, y, w, h, selected, C_SURFACE, C_SURFACE2);
}

int uiChipWidth(const char *text)
{
    return fontTextWidth(FONT_BOLD, 13, text) + 18;
}

int uiChip(int x, int y, const char *text, Color fg, Color bg)
{
    int w = uiChipWidth(text);
    gfxFillRoundRect(x, y, w, 24, 12, bg);
    fontDrawMiddle(FONT_BOLD, 13, x + 9, (float)y + 12, text, fg);
    return w;
}

void uiToggle(int x, int y, bool on, bool busy)
{
    // On: a white track with a black knob when dark, the other way round when light.
    Color track = busy ? C_WARN_DIM : on ? C_ON : s_light ? C_TEXT3 : C_OUTLINE;
    gfxFillRoundRect(x, y, 52, 30, 15, track);
    int knob_x = on ? x + 37 : x + 15;
    gfxFillCircle(knob_x, y + 15, 11, busy ? C_WARN : on ? C_ON_INK : s_light ? GFX_RGB(255, 255, 255) : C_TEXT);
}

static void buttonGlyph(int x, int y, const char *button)
{
    bool wide = strlen(button) > 1 && strcmp(button, "+") && strcmp(button, "-");
    if (wide) {
        int w = fontTextWidth(FONT_BOLD, 13, button) + 14;
        gfxFillRoundRect(x, y, w, 24, 7, C_BUTTON);
        fontDrawCentered(FONT_BOLD, 13, (float)x + (float)w / 2, (float)y + 12, button, g_ui.button_ink);
        return;
    }
    gfxFillCircle(x + 12, y + 12, 12, C_BUTTON);
    if (!strcmp(button, "+") || !strcmp(button, "-")) {
        gfxFillRect(x + 6, y + 11, 12, 3, g_ui.button_ink);
        if (button[0] == '+')
            gfxFillRect(x + 11, y + 6, 3, 13, g_ui.button_ink);
        return;
    }
    fontDrawCentered(FONT_BOLD, 14, (float)x + 12, (float)y + 12, button, g_ui.button_ink);
}

static int glyphWidth(const char *button)
{
    bool wide = strlen(button) > 1 && strcmp(button, "+") && strcmp(button, "-");
    return wide ? fontTextWidth(FONT_BOLD, 13, button) + 14 : 24;
}

int uiHintWidth(const char *button, const char *label)
{
    return glyphWidth(button) + 8 + fontTextWidth(FONT_REGULAR, 15, label);
}

static UiHintTap s_hint_tap;
static int s_hints_left = GFX_WIDTH;

void uiSetHintTap(UiHintTap fn)
{
    s_hint_tap = fn;
}

int uiHint(int x, int y, const char *button, const char *label)
{
    buttonGlyph(x, y, button);
    int gw = glyphWidth(button);
    fontDrawMiddle(FONT_REGULAR, 15, x + gw + 8, (float)y + 12, label, C_TEXT2);
    int w = uiHintWidth(button, label);
    if (s_hint_tap)
        s_hint_tap(x, y, label[0] ? w : gw, 24, button);
    return w;
}

void uiHints(const char *const *pairs, int count)
{
    int total = 0;
    for (int i = 0; i < count; i++)
        total += uiHintWidth(pairs[i * 2], pairs[i * 2 + 1]) + (i ? 22 : 0);
    int x = GFX_WIDTH - 40 - total;
    if (x < s_hints_left)
        s_hints_left = x;
    for (int i = 0; i < count; i++) {
        if (i)
            x += 22;
        x += uiHint(x, GFX_HEIGHT - 36, pairs[i * 2], pairs[i * 2 + 1]);
    }
}

int uiHintsLeft(void)
{
    return s_hints_left;
}

void uiHintsReset(void)
{
    s_hints_left = GFX_WIDTH;
}

void uiProgress(int x, int y, int w, int h, double fraction, Color color)
{
    if (fraction < 0)
        fraction = 0;
    if (fraction > 1)
        fraction = 1;
    gfxFillRoundRect(x, y, w, h, h / 2, C_OUTLINE);
    int fill = (int)(w * fraction);
    if (fill >= h)
        gfxFillRoundRect(x, y, fill, h, h / 2, color);
    else if (fill > 0)
        gfxFillCircle(x + h / 2, y + h / 2, h / 2, color);
}

void uiSpinner(float cx, float cy, float r, double t, Color color)
{
    float start = (float)fmod(t * 5.0, 2 * M_PI);
    gfxArc(cx, cy, r, r * 0.22f, 0, (float)(2 * M_PI), C_OUTLINE);
    gfxArc(cx, cy, r, r * 0.22f, start, start + 1.9f, color);
}

void uiImage(int x, int y, const Image *img)
{
    if (img && img->pixels)
        gfxDrawImageFb(gfxToFb(x), gfxToFb(y), img->w, img->h, img->pixels);
}

void uiPlaceholder(int x, int y, int w, int h, int radius, Icon icon)
{
    gfxFillRoundRect(x, y, w, h, radius, C_SURFACE2);
    float s = (float)(w < h ? w : h) * 0.34f;
    uiIcon(icon, (float)x + (float)w / 2, (float)y + (float)h / 2, s, C_TEXT3);
}

// ---------------------------------------------------------------- icons

void uiIcon(Icon icon, float cx, float cy, float s, Color c)
{
    float t = s * 0.11f;
    if (t < 1.6f)
        t = 1.6f;
    float h = s / 2;
    switch (icon) {
    case ICON_GAMES:  // a controller
        gfxFillRoundRect((int)(cx - h), (int)(cy - s * 0.3f), (int)s, (int)(s * 0.6f), (int)(s * 0.28f), c);
        gfxFillRect((int)(cx - h * 0.62f), (int)(cy - t / 2), (int)(s * 0.28f), (int)t, C_BG_TOP);
        gfxFillRect((int)(cx - h * 0.62f + s * 0.14f - t / 2), (int)(cy - s * 0.14f), (int)t, (int)(s * 0.28f),
                    C_BG_TOP);
        gfxFillCircle((int)(cx + h * 0.45f), (int)(cy - s * 0.06f), (int)(s * 0.07f + 1), C_BG_TOP);
        gfxFillCircle((int)(cx + h * 0.7f), (int)(cy + s * 0.08f), (int)(s * 0.07f + 1), C_BG_TOP);
        break;
    case ICON_DISCOVER:  // a compass
        gfxArc(cx, cy, h - t / 2, t, 0, (float)(2 * M_PI), c);
        gfxTriangle(cx, cy - h * 0.62f, cx + h * 0.24f, cy, cx - h * 0.24f, cy, c);
        gfxTriangle(cx, cy + h * 0.62f, cx + h * 0.24f, cy, cx - h * 0.24f, cy, c);
        break;
    case ICON_INBOX:  // a tray with an arrow
        gfxLine(cx - h, cy + h * 0.15f, cx - h, cy + h * 0.8f, t, c);
        gfxLine(cx - h, cy + h * 0.8f, cx + h, cy + h * 0.8f, t, c);
        gfxLine(cx + h, cy + h * 0.8f, cx + h, cy + h * 0.15f, t, c);
        gfxLine(cx, cy - h * 0.9f, cx, cy + h * 0.3f, t, c);
        gfxLine(cx - h * 0.4f, cy - h * 0.1f, cx, cy + h * 0.3f, t, c);
        gfxLine(cx + h * 0.4f, cy - h * 0.1f, cx, cy + h * 0.3f, t, c);
        break;
    case ICON_GALLERY:  // a picture: frame, sun, hills
        gfxLine(cx - h, cy - h * 0.75f, cx + h, cy - h * 0.75f, t, c);
        gfxLine(cx + h, cy - h * 0.75f, cx + h, cy + h * 0.75f, t, c);
        gfxLine(cx + h, cy + h * 0.75f, cx - h, cy + h * 0.75f, t, c);
        gfxLine(cx - h, cy + h * 0.75f, cx - h, cy - h * 0.75f, t, c);
        gfxFillCircle((int)(cx + h * 0.4f), (int)(cy - h * 0.3f), (int)(s * 0.09f + 1), c);
        gfxTriangle(cx - h * 0.85f, cy + h * 0.65f, cx - h * 0.25f, cy - h * 0.1f, cx + h * 0.35f, cy + h * 0.65f, c);
        break;
    case ICON_TOOLS:  // a wrench
        gfxLine(cx - h * 0.7f, cy + h * 0.7f, cx + h * 0.15f, cy - h * 0.15f, t * 1.6f, c);
        gfxArc(cx + h * 0.38f, cy - h * 0.38f, h * 0.42f, t * 1.4f, 2.6f, 2.6f + 4.9f, c);
        break;
    case ICON_CHECK:
        gfxLine(cx - h * 0.7f, cy, cx - h * 0.2f, cy + h * 0.5f, t * 1.3f, c);
        gfxLine(cx - h * 0.2f, cy + h * 0.5f, cx + h * 0.75f, cy - h * 0.5f, t * 1.3f, c);
        break;
    case ICON_WARN:
        gfxTriangle(cx, cy - h, cx + h, cy + h * 0.8f, cx - h, cy + h * 0.8f, c);
        gfxFillRect((int)(cx - t / 2), (int)(cy - h * 0.35f), (int)t + 1, (int)(h * 0.65f), C_BG_TOP);
        gfxFillCircle((int)cx, (int)(cy + h * 0.52f), (int)(t * 0.7f + 1), C_BG_TOP);
        break;
    case ICON_DOWNLOAD:
        gfxLine(cx, cy - h, cx, cy + h * 0.35f, t, c);
        gfxLine(cx - h * 0.5f, cy - h * 0.15f, cx, cy + h * 0.35f, t, c);
        gfxLine(cx + h * 0.5f, cy - h * 0.15f, cx, cy + h * 0.35f, t, c);
        gfxLine(cx - h, cy + h * 0.85f, cx + h, cy + h * 0.85f, t, c);
        break;
    case ICON_HEART:
        gfxFillCircle((int)(cx - h * 0.45f), (int)(cy - h * 0.2f), (int)(h * 0.5f), c);
        gfxFillCircle((int)(cx + h * 0.45f), (int)(cy - h * 0.2f), (int)(h * 0.5f), c);
        gfxTriangle(cx - h * 0.93f, cy - h * 0.02f, cx + h * 0.93f, cy - h * 0.02f, cx, cy + h * 0.9f, c);
        break;
    case ICON_FOLDER:
        gfxFillRoundRect((int)(cx - h), (int)(cy - h * 0.7f), (int)(s * 0.45f), (int)(s * 0.3f), 3, c);
        gfxFillRoundRect((int)(cx - h), (int)(cy - h * 0.45f), (int)s, (int)(s * 0.75f), 4, c);
        break;
    case ICON_PLAY:
        gfxFillCircle((int)cx, (int)cy, (int)h, GFX_RGB(0, 0, 0));
        gfxTriangle(cx - h * 0.3f, cy - h * 0.45f, cx - h * 0.3f, cy + h * 0.45f, cx + h * 0.5f, cy, c);
        break;
    case ICON_CODE:
        gfxLine(cx - h * 0.35f, cy - h * 0.6f, cx - h, cy, t, c);
        gfxLine(cx - h, cy, cx - h * 0.35f, cy + h * 0.6f, t, c);
        gfxLine(cx + h * 0.35f, cy - h * 0.6f, cx + h, cy, t, c);
        gfxLine(cx + h, cy, cx + h * 0.35f, cy + h * 0.6f, t, c);
        break;
    case ICON_SEARCH:
        gfxArc(cx - h * 0.2f, cy - h * 0.2f, h * 0.55f, t, 0, (float)(2 * M_PI), c);
        gfxLine(cx + h * 0.2f, cy + h * 0.2f, cx + h * 0.85f, cy + h * 0.85f, t * 1.2f, c);
        break;
    case ICON_FTP:  // two arrows
        gfxLine(cx - h * 0.45f, cy - h, cx - h * 0.45f, cy + h * 0.7f, t, c);
        gfxLine(cx - h * 0.85f, cy - h * 0.55f, cx - h * 0.45f, cy - h, t, c);
        gfxLine(cx - h * 0.05f, cy - h * 0.55f, cx - h * 0.45f, cy - h, t, c);
        gfxLine(cx + h * 0.45f, cy + h, cx + h * 0.45f, cy - h * 0.7f, t, c);
        gfxLine(cx + h * 0.85f, cy + h * 0.55f, cx + h * 0.45f, cy + h, t, c);
        gfxLine(cx + h * 0.05f, cy + h * 0.55f, cx + h * 0.45f, cy + h, t, c);
        break;
    case ICON_PHONE:  // a phone: its outline, and a dot for its button
        gfxLine(cx - h * 0.55f, cy - h, cx + h * 0.55f, cy - h, t, c);
        gfxLine(cx + h * 0.55f, cy - h, cx + h * 0.55f, cy + h, t, c);
        gfxLine(cx + h * 0.55f, cy + h, cx - h * 0.55f, cy + h, t, c);
        gfxLine(cx - h * 0.55f, cy + h, cx - h * 0.55f, cy - h, t, c);
        gfxFillCircle((int)cx, (int)(cy + h * 0.62f), (int)(t > 2.0f ? t : 2.0f), c);
        break;
    case ICON_DUMP:  // a box with a down arrow
        gfxLine(cx - h, cy - h * 0.2f, cx - h, cy + h * 0.9f, t, c);
        gfxLine(cx - h, cy + h * 0.9f, cx + h, cy + h * 0.9f, t, c);
        gfxLine(cx + h, cy + h * 0.9f, cx + h, cy - h * 0.2f, t, c);
        gfxLine(cx, cy - h, cx, cy + h * 0.45f, t, c);
        gfxLine(cx - h * 0.38f, cy + h * 0.08f, cx, cy + h * 0.45f, t, c);
        gfxLine(cx + h * 0.38f, cy + h * 0.08f, cx, cy + h * 0.45f, t, c);
        break;
    case ICON_LOG:
        for (int i = 0; i < 3; i++)
            gfxLine(cx - h * 0.8f, cy - h * 0.6f + (float)i * h * 0.6f, cx + h * (i == 2 ? 0.2f : 0.8f),
                    cy - h * 0.6f + (float)i * h * 0.6f, t, c);
        break;
    case ICON_INFO:
        gfxArc(cx, cy, h - t / 2, t, 0, (float)(2 * M_PI), c);
        gfxFillRect((int)(cx - t / 2), (int)(cy - h * 0.15f), (int)t + 1, (int)(h * 0.6f), c);
        gfxFillCircle((int)cx, (int)(cy - h * 0.42f), (int)(t * 0.65f + 1), c);
        break;
    }
}

// ---------------------------------------------------------------- text

int uiWrap(FontFace face, int px, const char *text, int width, char (*lines)[256], int max)
{
    int count = 0;
    const char *p = text;
    while (*p && count < max) {
        // One paragraph line: up to the next '\n'.
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 0) {
            lines[count++][0] = '\0';
            p = end ? end + 1 : p + len;
            continue;
        }
        size_t start = 0;
        while (start < len && count < max) {
            // The longest run of words that fits.
            size_t best = 0, at = start;
            char buf[256];
            while (at < len) {
                size_t next = at;
                while (next < len && p[next] != ' ')
                    next++;
                size_t n = next - start;
                if (n >= sizeof(buf))
                    n = sizeof(buf) - 1;
                memcpy(buf, p + start, n);
                buf[n] = '\0';
                if (fontTextWidth(face, px, buf) > width && best)
                    break;
                best = next - start;
                if (fontTextWidth(face, px, buf) > width)
                    break;  // One word longer than the line: cut below.
                at = next < len ? next + 1 : next;
            }
            if (!best)
                best = len - start;
            if (best >= 255)
                best = 255;
            // A single word wider than the line: cut it where it fits.
            memcpy(lines[count], p + start, best);
            lines[count][best] = '\0';
            while (best > 1 && fontTextWidth(face, px, lines[count]) > width) {
                best--;
                while (best > 1 && ((unsigned char)p[start + best] & 0xC0) == 0x80)
                    best--;
                lines[count][best] = '\0';
            }
            count++;
            start += best;
            while (start < len && p[start] == ' ')
                start++;
        }
        p = end ? end + 1 : p + len;
    }
    return count;
}

int uiText(FontFace face, int px, int x, int y, int width, int line_height, int max_lines, const char *text,
           Color color)
{
    static char lines[64][256];
    int n = uiWrap(face, px, text, width, lines, max_lines < 64 ? max_lines : 64);
    for (int i = 0; i < n; i++) {
        if (i == n - 1 && n == max_lines) {
            // The last line that fits: an ellipsis if there's more.
            fontDrawClipped(face, px, x, y + i * line_height, width, lines[i], color);
        } else {
            fontDraw(face, px, x, y + i * line_height, lines[i], color);
        }
    }
    return n;
}

void uiCount(char *out, size_t size, long long n)
{
    if (n < 1000)
        snprintf(out, size, "%lld", n);
    else if (n < 1000000)
        snprintf(out, size, "%.1fk", n / 1000.0);
    else
        snprintf(out, size, "%.1fM", n / 1000000.0);
}
