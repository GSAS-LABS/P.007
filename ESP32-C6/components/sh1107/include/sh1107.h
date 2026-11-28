/**
 * @file sh1107.h
 * @brief Public API of the reusable SH1107 OLED driver (P.007).
 *
 * Drives a 1.5" 128x128 monochrome OLED (SH1107 controller) over 4-wire SPI.
 * The module owns a 1-bit framebuffer (128 x 128 = 2048 bytes, organized in
 * 8-row pages) and exposes drawing primitives plus a set of self-test
 * patterns. Nothing here knows about the application: it is a generic,
 * reusable component.
 *
 * Typical use:
 *   - call sh1107_init() once with the pin mapping,
 *   - draw with the sh1107_* primitives (pixel, line, rect, text, ...),
 *   - call sh1107_flush() to push the framebuffer to the panel.
 *
 * A monochrome panel has a single color: `on == true` lights a pixel,
 * `on == false` clears it (useful to erase or "draw" in the dark color).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SH1107_WIDTH  128 /**< Horizontal pixels (columns).            */
#define SH1107_HEIGHT 128 /**< Vertical pixels (rows).                 */

/** @brief Framebuffer size in bytes (1 bit/px, 8 rows per page). */
#define SH1107_FB_SIZE (SH1107_WIDTH * SH1107_HEIGHT / 8)

/**
 * @brief Configuration for the SH1107 panel.
 *
 * The SH1107 uses a 4-wire SPI interface with a manual data/command (DC)
 * line and an active-low reset. There is no busy line.
 */
typedef struct {
    uint8_t mosi;     /**< SPI MOSI / DIN. */
    uint8_t clk;      /**< SPI SCK  / CLK. */
    uint8_t cs;       /**< Chip select.    */
    uint8_t dc;       /**< Data/command.   */
    uint8_t rst;      /**< Reset (active low). */
    uint8_t contrast; /**< Contrast/brightness (0x00..0xFF, 0x80 = default). */
} sh1107_config_t;

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                  */
/* ------------------------------------------------------------------------- */

/**
 * @brief Initializes the SPI bus and the panel (idempotent).
 *
 * On success the screen is cleared and flushed, so the panel does not show
 * random content after a power-on.
 *
 * @param config Panel configuration (must not be NULL).
 * @return ESP_OK on success.
 */
esp_err_t sh1107_init(const sh1107_config_t *config);

/**
 * @brief Fills the framebuffer with a single value.
 *
 * Does NOT push to the panel; call sh1107_flush() to update the screen.
 *
 * @param on true = all pixels lit, false = all pixels dark.
 */
void sh1107_clear(bool on);

/**
 * @brief Sends the whole framebuffer to the panel, page by page.
 */
void sh1107_flush(void);

/**
 * @brief Copies the framebuffer (SH1107_FB_SIZE bytes, page-major) to `dst`.
 *
 * Useful to capture a rendered screen off-screen (e.g. for a slide animation).
 *
 * @param dst Destination buffer of at least SH1107_FB_SIZE bytes.
 */
void sh1107_snapshot(uint8_t *dst);

/**
 * @brief Overwrites the framebuffer with a page-major image from `src`.
 *
 * The buffer is NOT pushed to the panel; call sh1107_flush() afterwards.
 *
 * @param src Source buffer of SH1107_FB_SIZE bytes.
 */
void sh1107_restore(const uint8_t *src);

/* ------------------------------------------------------------------------- */
/* Drawing primitives (all write to the internal framebuffer)                 */
/* ------------------------------------------------------------------------- */

/**
 * @brief Sets (or clears) a single pixel.
 */
void sh1107_pixel(int x, int y, bool on);

/**
 * @brief Draws a horizontal line from x0 to x1 (inclusive) at row y.
 */
void sh1107_hline(int x0, int x1, int y, bool on);

/**
 * @brief Draws a vertical line from y0 to y1 (inclusive) at column x.
 */
void sh1107_vline(int x, int y0, int y1, bool on);

/**
 * @brief Draws a filled rectangle with its top-left corner at (x, y).
 */
void sh1107_rect(int x, int y, int w, int h, bool on);

/**
 * @brief Draws a 1-pixel rectangle outline with its top-left corner at (x, y).
 */
void sh1107_rect_outline(int x, int y, int w, int h, bool on);

/**
 * @brief Draws a line from (x0, y0) to (x1, y1) using Bresenham's algorithm.
 */
void sh1107_line(int x0, int y0, int x1, int y1, bool on);

/**
 * @brief Draws a 1-pixel circle outline centered at (cx, cy).
 */
void sh1107_circle(int cx, int cy, int r, bool on);

/**
 * @brief Draws a filled circle centered at (cx, cy).
 */
void sh1107_fill_circle(int cx, int cy, int r, bool on);

/* ------------------------------------------------------------------------- */
/* Text (5x7 bitmap font, 0x20..0x7E)                                          */
/* ------------------------------------------------------------------------- */

/**
 * @brief Returns the rendered width (in pixels) of a string at a given scale.
 */
int sh1107_text_width(const char *str, int scale);

/**
 * @brief Returns the rendered width (in pixels) of a string drawn in "bold".
 *
 * Bold glyphs spill one extra `scale` pixel per character, so a bold string is
 * `strlen * scale` pixels wider than the same string drawn normally.
 */
int sh1107_text_bold_width(const char *str, int scale);

/**
 * @brief Draws a string with its top-left corner at (x, y).
 */
void sh1107_text(int x, int y, const char *str, bool on, int scale);

/**
 * @brief Draws a string in "bold" (strokes twice as wide) with its top-left
 *        corner at (x, y). Same width/advance as sh1107_text().
 */
void sh1107_text_bold(int x, int y, const char *str, bool on, int scale);

/**
 * @brief Draws a string horizontally centered on the screen at row y.
 */
void sh1107_text_center(int y, const char *str, bool on, int scale);

/**
 * @brief Draws a string right-aligned so its right edge is at column `right`.
 */
void sh1107_text_right(int right, int y, const char *str, bool on, int scale);

/* ------------------------------------------------------------------------- */
/* Self-test patterns                                                          */
/* ------------------------------------------------------------------------- */
/* Each function draws one pattern and flushes it to the panel. Static
 * patterns stay on screen until the caller draws something else (or clears);
 * the sweep patterns animate internally. Call any of them at any time — they
 * are kept in the driver so they can be reused to validate hardware. */

/** Every pixel lit: a dark pixel means a dead pixel. */
void sh1107_test_all_on(void);

/** Every pixel dark: a lit pixel means a stuck pixel. */
void sh1107_test_all_off(void);

/** 1px horizontal lines every 2 rows. */
void sh1107_test_h_lines(void);

/** 1px vertical lines every 2 columns. */
void sh1107_test_v_lines(void);

/** 8x8 checkerboard. */
void sh1107_test_checker(void);

/** Border + labeled sides + origin marker (detects mirror/rotation). */
void sh1107_test_orientation(void);

/** Animated sweep that lights each column in turn. */
void sh1107_test_sweep_columns(void);

/** Animated sweep that lights each row in turn. */
void sh1107_test_sweep_rows(void);

#ifdef __cplusplus
}
#endif
