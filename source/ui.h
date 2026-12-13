// KaiMods' look: colors, text sizes and the pieces every screen is made of
// (cards, toggles, button hints, chips, progress bars, icons). Drawn with
// gfx.h and font.h in the 1280x720 layout space.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "font.h"
#include "gfx.h"
#include "image.h"

// The colours every screen uses: a theme's dark set or light set, chosen in
// Settings, Themes (the plain greys, or colours after a game series).
typedef struct {
    Color bg_top, bg_bottom;              // The gradient behind everything.
    Color surface, surface2, outline;     // Boxes, a picked box, edges.
    Color text, text2, text3;             // Words: titles, smaller lines, faint ones.
    Color accent, accent_dim, on_accent;  // The highlight, its soft fill, what's drawn on a full highlight.
    Color on, on_dim, on_ink;             // Switches that are on and "works" marks; what's drawn on a full one.
    Color warn, warn_dim, danger, danger_dim, info, info_dim;
    Color game_box, game_box_sel;         // The boxes of games on Your games.
    Color top_bar;                        // Behind the tabs and the site switch.
    Color button, button_ink;             // Button signs (A, B, ZR...), and their letters.
    Color scrim;                          // What dims the picture behind everything: black, or white when light.
} UiTheme;
extern UiTheme g_ui;

#define C_BG_TOP (g_ui.bg_top)
#define C_BG_BOTTOM (g_ui.bg_bottom)
#define C_SURFACE (g_ui.surface)
#define C_SURFACE2 (g_ui.surface2)
#define C_OUTLINE (g_ui.outline)
#define C_TEXT (g_ui.text)
#define C_TEXT2 (g_ui.text2)
#define C_TEXT3 (g_ui.text3)
#define C_ACCENT (g_ui.accent)
#define C_ACCENT_DIM (g_ui.accent_dim)
#define C_ON_ACCENT (g_ui.on_accent)
#define C_ON (g_ui.on)
#define C_ON_DIM (g_ui.on_dim)
#define C_ON_INK (g_ui.on_ink)
#define C_WARN (g_ui.warn)
#define C_WARN_DIM (g_ui.warn_dim)
#define C_DANGER (g_ui.danger)
#define C_DANGER_DIM (g_ui.danger_dim)
#define C_INFO (g_ui.info)
#define C_INFO_DIM (g_ui.info_dim)
#define C_GAME_BOX (g_ui.game_box)
#define C_GAME_BOX_SEL (g_ui.game_box_sel)
#define C_TOP_BAR (g_ui.top_bar)
#define C_BUTTON (g_ui.button)

// Themes: 0 the plain greys, then Mario, Zelda and Pokémon colours.
#define UI_THEMES 4
extern const char *const UI_THEME_NAMES[UI_THEMES];
// A theme's dark set (light false) or its light one.
void uiThemeSet(int theme, bool light);
// A theme's highlight colour, for showing the choice.
Color uiThemeAccent(int theme, bool light);
// White or near-black, whichever reads better on a full fill of c.
Color uiInkOn(Color c);

#define UI_TITLE 30
#define UI_H2 22
#define UI_BODY 17
#define UI_SMALL 14

typedef enum {
    ICON_GAMES,
    ICON_DISCOVER,
    ICON_INBOX,
    ICON_GALLERY,
    ICON_TOOLS,
    ICON_CHECK,
    ICON_WARN,
    ICON_DOWNLOAD,
    ICON_HEART,
    ICON_FOLDER,
    ICON_PLAY,
    ICON_CODE,
    ICON_SEARCH,
    ICON_FTP,
    ICON_DUMP,
    ICON_LOG,
    ICON_INFO,
    ICON_PHONE,
} Icon;

// The background: the mode's grey gradient.
void uiBackground(void);
// A rounded card; selected ones are lighter with an accent ring.
void uiCard(int x, int y, int w, int h, bool selected);
// The same in other colours (a game's box): fill, and fill_sel when selected.
void uiCardColored(int x, int y, int w, int h, bool selected, Color fill, Color fill_sel);
// A ring of thickness t around a rounded rectangle: fills the outer shape, so
// draw the inside (a card, a picture) after it.
void uiRing(int x, int y, int w, int h, int radius, int t, Color color);
// A small rounded label; returns its width.
int uiChip(int x, int y, const char *text, Color fg, Color bg);
int uiChipWidth(const char *text);
// An on/off switch, 52 x 30.
void uiToggle(int x, int y, bool on, bool busy);
// A button glyph with its label ("A" "Open"); returns the width used.
int uiHint(int x, int y, const char *button, const char *label);
// Called for every hint drawn with where it is (glyph and label): the app
// makes it tappable. NULL (the start): hints are only pictures.
typedef void (*UiHintTap)(int x, int y, int w, int h, const char *button);
void uiSetHintTap(UiHintTap fn);
int uiHintWidth(const char *button, const char *label);
// Button hints right-aligned in the bottom bar: pairs of button, label.
void uiHints(const char *const *pairs, int count);
// Where this frame's uiHints row begins (GFX_WIDTH when there's none): text
// beside it at the bottom keeps clear of it. uiHintsReset at the start of a frame.
int uiHintsLeft(void);
void uiHintsReset(void);
void uiProgress(int x, int y, int w, int h, double fraction, Color color);
// A spinner (animated by t, in seconds).
void uiSpinner(float cx, float cy, float r, double t, Color color);
void uiIcon(Icon icon, float cx, float cy, float size, Color color);
// An image (framebuffer pixels) at layout x, y.
void uiImage(int x, int y, const Image *img);
// A placeholder with an icon, for an image still loading.
void uiPlaceholder(int x, int y, int w, int h, int radius, Icon icon);

// Wraps text into lines of at most width; each line is copied into lines
// (line_size bytes each). Returns how many (at most max).
int uiWrap(FontFace face, int px, const char *text, int width, char (*lines)[256], int max);
// Draws wrapped text; returns how many lines it drew.
int uiText(FontFace face, int px, int x, int y, int width, int line_height, int max_lines, const char *text,
           Color color);

// "12.3 k", "1.2 M".
void uiCount(char *out, size_t size, long long n);
