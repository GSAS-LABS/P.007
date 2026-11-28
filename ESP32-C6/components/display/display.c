/**
 * @file display.c
 * @brief Implementation of the application display layer (P.007).
 *
 * Composes three screens — boot, status and the stock ticker — on top of the
 * reusable SH1107 driver. All drawing is done with the sh1107_* primitives;
 * this file has no knowledge of SPI or the panel itself.
 */

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "display.h"
#include "display_logo.h"

#define TAG "DISPLAY"

/* -------------------------------------------------------------------------
 * Stock screen layout (128x128). Coordinates are top-left pixel positions.
 * Keeping them as named constants makes the layout easy to tweak.
 * ------------------------------------------------------------------------- */
#define DIVIDER_1_Y  16 /* line under the status bar               */
#define HEADER_H     (DIVIDER_1_Y + 1) /* fixed header height (px) */
#define TICKER_Y     23 /* ticker baseline (scale 1, bold)         */
#define CHANGE_Y     23 /* change % baseline (scale 1)             */
#define PRICE_Y      40 /* price baseline                          */
#define PRICE_SCALE   2 /* price text scale                        */
#define CURRENCY_Y   43 /* currency baseline (scale 1)             */
#define MAXMIN_Y     64 /* day high/low baseline (scale 1)         */
#define DIVIDER_2_Y  80 /* line above the graph                    */
#define GRAPH_X       4 /* graph box top-left                      */
#define GRAPH_Y      84
#define GRAPH_W     120
#define GRAPH_H      41

/* Brand/status screens (boot + status): the logo is anchored at the top and
 * the text block below it is vertically centered, so the layout adapts to the
 * number of lines instead of relying on hard-coded rows. */
#define LOGO_Y           30                 /* logo top row                  */
#define LOGO_RENDER_W    (LOGO_W / 2)       /* downsampled logo width (px)  */
#define LOGO_RENDER_H    ((LOGO_H + 1) / 2) /* downsampled logo height (px) */
#define TEXT_LINE_H      12                 /* vertical step between lines  */

/* Status screen word-wrap limits. */
#define STATUS_MAX_W        (SH1107_WIDTH - 8) /* max wrapped line width    */
#define STATUS_MAX_LINE_LEN 32                 /* max chars per line        */
#define STATUS_MAX_LINES    3                  /* max wrapped lines         */

/* -------------------------------------------------------------------------
 * Internal state (private)
 * ------------------------------------------------------------------------- */
static bool s_initialized = false;

/* Horizontal slide transition tuning. */
#define SLIDE_STEP_PX  4  /* pixels advanced per animation frame  */
#define SLIDE_FRAME_MS 10 /* delay between frames (ms)            */
#define FB_PAGES       (SH1107_HEIGHT / 8) /* framebuffer pages   */

/* Off-screen buffers for the slide animation. The two source screens are
 * snapshotted from the SH1107 framebuffer; the composed frame is written back
 * with sh1107_restore() and flushed. */
static uint8_t s_snap_a[SH1107_FB_SIZE];
static uint8_t s_snap_b[SH1107_FB_SIZE];
static uint8_t s_snap_out[SH1107_FB_SIZE];

/* -------------------------------------------------------------------------
 * Icons (private, drawn with primitives)
 * ------------------------------------------------------------------------- */
static void draw_check(int x, int y, int s) {
    /* Check mark: two 2px strokes at 45° meeting at the bottom vertex, drawn
     * with the same stroke style as draw_cross(). The left leg is a short tick
     * and the right leg the long stroke, so it reads as a check (not a "V"). */
    int vx = x + s / 2 - 2;      /* bottom vertex, just left of center */
    int vy = y + s - 1;
    int arm_short = s * 4 / 10;  /* short left leg  */
    int arm_long  = s * 8 / 10;  /* long right leg  */
    for (int t = 0; t < 2; t++) {
        sh1107_line(vx + t, vy, vx - arm_short + t, vy - arm_short, true);
        sh1107_line(vx + t, vy, vx + arm_long + t, vy - arm_long, true);
    }
}

static void draw_cross(int x, int y, int s) {
    for (int t = 0; t < 2; t++) {
        sh1107_line(x + t, y, x + s - 1 + t, y + s - 1, true);
        sh1107_line(x + t, y + s - 1, x + s - 1 + t, y, true);
    }
}

/* Signal-strength icon: 4 bars side by side, growing taller from left to
 * right and bottom-aligned. When connected the `bars` (1..4) leftmost bars are
 * filled. When disconnected a short row of three small dots is drawn instead,
 * so a lost link stays visible without the icon silently disappearing. */
static void draw_signal(int x, int y, bool connected, uint8_t bars) {
    static const uint8_t heights[4] = {2, 4, 7, 10};

    if (bars > 4) {
        bars = 4;
    }
    int base = y + 10; /* bars are bottom-aligned; last row is base-1 */

    if (!connected) {
        /* "No signal": three 2x2 dots in a row (an ellipsis). */
        for (uint8_t i = 0; i < 3; i++) {
            sh1107_rect(x + 1 + i * 4, y + 4, 2, 2, true);
        }
        return;
    }

    for (uint8_t i = 0; i < bars; i++) {
        sh1107_rect(x + i * 3, base - heights[i], 2, heights[i], true);
    }
}

/* Page indicator (private): a row of `count` small circles used as a
 * pagination hint. The `active` dot (0-based) is filled; the rest are
 * outlined. `cx`/`cy` give the horizontal/vertical center of the whole row. */
static void draw_page_dots(int cx, int cy, uint8_t count, uint8_t active) {
    const int d = 5;   /* dot diameter (odd for a symmetric dot) */
    const int r = d / 2;
    const int gap = 4; /* horizontal gap between adjacent dots */

    if (count == 0) {
        return;
    }
    int total = (int)count * d + (int)(count - 1) * gap;
    int x0 = cx - total / 2;

    for (uint8_t i = 0; i < count; i++) {
        int dx = x0 + r + (int)i * (d + gap);
        if (i == active) {
            sh1107_fill_circle(dx, cy, r, true);
        } else {
            sh1107_circle(dx, cy, r, true);
        }
    }
}

/* Position indicator (private): with up to 3 actions draw one dot per action
 * (the `active` one filled); with more, draw an "active+1/total" counter so
 * the position stays unambiguous with only three dots of room. `cx` is the
 * horizontal center of the indicator band. */
static void draw_page_indicator(uint8_t total, uint8_t active, int cx) {
    if (total <= 3) {
        draw_page_dots(cx, 8, total, active);
        return;
    }

    char buf[8];
    snprintf(buf, sizeof(buf), "%u/%u", (unsigned)active + 1, (unsigned)total);
    sh1107_text(cx - sh1107_text_width(buf, 1) / 2, 5, buf, true, 1);
}

/* Circular-arrow "refresh" icon (used to label the update interval). The ring
 * is broken at the top, so the arc has two open ends; the arrowhead originates
 * from the LEFT open end and points clockwise (tangential to the ring), like a
 * reload arrow. */
static void draw_refresh(int x, int y, int s) {
    int cx = x + s / 2;
    int cy = y + s / 2;
    int r = s / 2 - 1;

    sh1107_circle(cx, cy, r, true);                   /* ring */
    sh1107_rect(cx - r, cy - r, 2 * r + 1, 2, false); /* gap at the top */

    /* Arrowhead: tip points up-right (clockwise); the two base points sit on
     * the arc's left open end (one re-entering the gap), so the arrow grows
     * out of the broken end of the ring. */
    int tip_x = cx - r + 3;
    int tip_y = cy - r - 1;
    sh1107_line(cx - r + 2, cy - r + 2, tip_x, tip_y, true); /* base1 -> tip */
    sh1107_line(cx - r,     cy - r,     tip_x, tip_y, true); /* base2 -> tip */
}

/* Symmetric isosceles triangle pointing up. */
static void draw_triangle_up(int x, int y, int s) {
    for (int r = 0; r < s; r++) {
        int half = r / 2;
        sh1107_hline(x + (s - 1) / 2 - half, x + s / 2 + half, y + r, true);
    }
}

/* Symmetric isosceles triangle pointing down (mirror of triangle_up). */
static void draw_triangle_down(int x, int y, int s) {
    for (int r = 0; r < s; r++) {
        int half = (s - 1 - r) / 2;
        sh1107_hline(x + (s - 1) / 2 - half, x + s / 2 + half, y + r, true);
    }
}

/* Draw the brand logo (1-bit bitmap) downsampled to half resolution: each 2x2
 * source block maps to one output pixel (OR of the four source pixels). This
 * keeps the logo compact on the 128x128 panel. */
static void draw_logo(int x, int y) {
    for (int row = 0; row < LOGO_H; row += 2) {
        for (int col = 0; col < LOGO_W; col += 2) {
            bool lit = false;
            for (int dy = 0; dy < 2 && !lit; dy++) {
                for (int dx = 0; dx < 2 && !lit; dx++) {
                    int sx = col + dx;
                    int sy = row + dy;
                    if (sx < LOGO_W && sy < LOGO_H &&
                        (logo_bits[sy][sx / 8] & (0x80 >> (sx & 7)))) {
                        lit = true;
                    }
                }
            }
            if (lit) {
                sh1107_pixel(x + col / 2, y + row / 2, true);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Sparkline (private)
 * ------------------------------------------------------------------------- */
/* Draws a line chart of `days` daily prices inside the graph box, with a 3x3
 * marker per day. Values are normalized between the series min and max. */
static void draw_sparkline(const int *data, uint8_t days) {
    const int x0 = GRAPH_X + 4;               /* plot area (inset by 4px) */
    const int x1 = GRAPH_X + GRAPH_W - 1 - 4;
    const int y0 = GRAPH_Y + 13;              /* below the "Nd" label */
    const int y1 = GRAPH_Y + GRAPH_H - 1 - 4;

    if (data == NULL || days == 0) {
        return;
    }

    int min = data[0];
    int max = data[0];
    for (uint8_t i = 1; i < days; i++) {
        if (data[i] < min) {
            min = data[i];
        }
        if (data[i] > max) {
            max = data[i];
        }
    }
    int range = max - min;
    if (range <= 0) {
        range = 1;
    }

    int px = 0;
    int py = 0;
    for (uint8_t i = 0; i < days; i++) {
        int x = (days == 1) ? x0 : x0 + (int)i * (x1 - x0) / (int)(days - 1);
        int y = y1 - (data[i] - min) * (y1 - y0) / range;

        if (i > 0) {
            sh1107_line(px, py, x, y, true);
        }
        sh1107_rect(x - 1, y - 1, 3, 3, true); /* 3x3 marker per day */

        px = x;
        py = y;
    }
}

/* -------------------------------------------------------------------------
 * Screens (private)
 * ------------------------------------------------------------------------- */
/* Draws a stacked, horizontally-centered block of `n` text lines. The block is
 * vertically centered between the bottom of the logo and the bottom edge of
 * the screen, so the layout adapts to the number of lines instead of relying
 * on hard-coded rows. */
static void draw_text_block(const char **lines, int n) {
    if (n <= 0) {
        return;
    }
    const int glyph_h = 8; /* 5x7 font at scale 1 (7px + 1px advance) */
    int block_h = (n - 1) * TEXT_LINE_H + glyph_h;
    int logo_bottom = LOGO_Y + LOGO_RENDER_H;
    int y = logo_bottom + (SH1107_HEIGHT - logo_bottom - block_h) / 2;

    for (int i = 0; i < n; i++) {
        sh1107_text_center(y, lines[i], true, 1);
        y += TEXT_LINE_H;
    }
}

static void draw_boot(const char *name, const char *model, const char *version,
                      const char *hint) {
    char buf[48];

    sh1107_clear(false);
    draw_logo((SH1107_WIDTH - LOGO_RENDER_W) / 2, LOGO_Y);

    snprintf(buf, sizeof(buf), "%s -- %s", model, version);
    const char *lines[3] = {name, buf, hint};
    draw_text_block(lines, 3);
}

/* Greedy word-wrap: fills each line with as many words as fit within
 * STATUS_MAX_W pixels (scale 1). A word that overflows the current line starts
 * a new one; a word longer than a full line is truncated to fit. Returns the
 * number of lines produced (at most `max_lines`). */
static int wrap_text(const char *str, char lines[][STATUS_MAX_LINE_LEN],
                     int max_lines) {
    int nlines = 0;
    char line[STATUS_MAX_LINE_LEN] = {0};
    size_t line_len = 0;
    const char *p = str ? str : "";

    while (*p != '\0' && nlines < max_lines) {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        const char *word_start = p;
        while (*p != '\0' && *p != ' ') {
            p++;
        }
        size_t word_len = (size_t)(p - word_start);
        if (word_len > STATUS_MAX_LINE_LEN - 1) {
            word_len = STATUS_MAX_LINE_LEN - 1;
        }

        /* Truncate a word wider than a full line by *pixels* (the buffer cap
         * above is a buffer bound, not a width bound). */
        char word[STATUS_MAX_LINE_LEN];
        memcpy(word, word_start, word_len);
        word[word_len] = '\0';
        while (word_len > 1 && sh1107_text_width(word, 1) > STATUS_MAX_W) {
            word[--word_len] = '\0';
        }

        /* Keep the candidate inside the line buffer. */
        size_t sep = (line_len > 0) ? 1 : 0;
        if (line_len + sep + word_len >= STATUS_MAX_LINE_LEN) {
            strlcpy(lines[nlines++], line, STATUS_MAX_LINE_LEN);
            line[0] = '\0';
            line_len = 0;
            sep = 0;
        }

        char candidate[STATUS_MAX_LINE_LEN];
        memcpy(candidate, line, line_len);
        if (sep) {
            candidate[line_len] = ' ';
        }
        memcpy(candidate + line_len + sep, word, word_len);
        size_t candidate_len = line_len + sep + word_len;
        candidate[candidate_len] = '\0';

        if (line_len == 0 || sh1107_text_width(candidate, 1) <= STATUS_MAX_W) {
            memcpy(line, candidate, candidate_len + 1);
            line_len = candidate_len;
        } else {
            strlcpy(lines[nlines++], line, STATUS_MAX_LINE_LEN);
            memcpy(line, word, word_len);
            line[word_len] = '\0';
            line_len = word_len;
        }
    }

    if (line_len > 0 && nlines < max_lines) {
        strlcpy(lines[nlines++], line, STATUS_MAX_LINE_LEN);
    }

    return nlines;
}

/* Status screen: brand logo (same position as the boot screen) + a centered,
 * wrapped message below it. */
static void draw_status(const char *message) {
    char lines[STATUS_MAX_LINES][STATUS_MAX_LINE_LEN];
    const char *ptrs[STATUS_MAX_LINES];

    int n = wrap_text(message, lines, STATUS_MAX_LINES);
    for (int i = 0; i < n; i++) {
        ptrs[i] = lines[i];
    }

    sh1107_clear(false);
    draw_logo((SH1107_WIDTH - LOGO_RENDER_W) / 2, LOGO_Y);
    draw_text_block(ptrs, n);
}

/* Fixed header: status bar + page indicator + divider. Kept static during the
 * slide transition — only the body below the divider scrolls. */
static void draw_header(const display_stock_data_t *d, uint8_t total,
                        uint8_t active) {
    char buf[16];

    /* Top status bar: update interval (left, with a refresh icon), signal
     * strength and last-update status (right). */
    draw_refresh(4, 3, 10);
    snprintf(buf, sizeof(buf), "%um", (unsigned)d->update_interval_min);
    sh1107_text(18, 5, buf, true, 1);
    if (d->last_update_ok) {
        draw_check(97, 4, 9);
    } else {
        draw_cross(97, 4, 9);
    }
    draw_signal(113, 3, d->wifi_connected, d->wifi_bars);

    /* Position indicator centered between the update time and the status
     * icon: dots (<= 3 actions) or a "n/N" counter (> 3 actions). */
    int time_w = sh1107_text_width(buf, 1);
    int indicator_cx = (18 + time_w + 97) / 2;
    draw_page_indicator(total, active, indicator_cx);

    /* Divider under the status bar (part of the fixed header). */
    sh1107_hline(0, SH1107_WIDTH - 1, DIVIDER_1_Y, true);
}

static void draw_stock(const display_stock_data_t *d, uint8_t total,
                       uint8_t active) {
    char buf[16];

    sh1107_clear(false);
    draw_header(d, total, active);

    /* Ticker (left, bold) + day change (right). */
    sh1107_text_bold(4, TICKER_Y, d->symbol ? d->symbol : "", true, 1);
    sh1107_text_right(SH1107_WIDTH - 4, CHANGE_Y,
                      d->change_pct ? d->change_pct : "", true, 1);

    /* Current price (left-aligned with the ticker above) + currency code. */
    const char *price = d->price ? d->price : "--";
    sh1107_text(4, PRICE_Y, price, true, PRICE_SCALE);
    sh1107_text(4 + sh1107_text_width(price, PRICE_SCALE) + 6, CURRENCY_Y,
                d->currency ? d->currency : "", true, 1);

    /* Day high (left-aligned) / day low (right-aligned). The text is offset by
     * one row so it is vertically centered with the 10px triangle (the 5x7
     * font is only 7px tall). The low value's right edge lines up with the
     * right margin, mirroring the left-aligned triangle for symmetry. */
    draw_triangle_up(4, MAXMIN_Y, 10);
    sh1107_text(17, MAXMIN_Y + 1, d->day_high ? d->day_high : "", true, 1);

    const char *low = d->day_low ? d->day_low : "";
    sh1107_text_right(SH1107_WIDTH - 4, MAXMIN_Y + 1, low, true, 1);
    draw_triangle_down(SH1107_WIDTH - 4 - sh1107_text_width(low, 1) - 3 - 10,
                       MAXMIN_Y, 10);

    sh1107_hline(0, SH1107_WIDTH - 1, DIVIDER_2_Y, true);

    /* Weekly graph: box + dynamic "Nd" label + sparkline. */
    sh1107_rect_outline(GRAPH_X, GRAPH_Y, GRAPH_W, GRAPH_H, true);
    snprintf(buf, sizeof(buf), "%uD", (unsigned)d->history_days);
    sh1107_text(GRAPH_X + 4, GRAPH_Y + 3, buf, true, 1);
    draw_sparkline(d->price_history, d->history_days);
}

/* Composes one animation frame by shifting two page-major framebuffers
 * horizontally. `offset` is in pixels; in this layout one column equals one
 * byte per page, so a pixel shift is a byte shift. For `forward`, `from`
 * slides out to the left while `to` slides in from the right; otherwise the
 * motion is mirrored. The composed frame is written to `out`. */
static void slide_frame(const uint8_t *from, const uint8_t *to, int offset,
                        bool forward, uint8_t *out) {
    const int w = SH1107_WIDTH; /* 128 columns/bytes per page */

    for (int page = 0; page < FB_PAGES; page++) {
        const uint8_t *pf = from + page * w;
        const uint8_t *pt = to + page * w;
        uint8_t *po = out + page * w;

        for (int col = 0; col < w; col++) {
            if (forward) {
                po[col] = (col < w - offset) ? pf[col + offset]
                                             : pt[col + offset - w];
            } else {
                po[col] = (col < offset) ? pt[col + w - offset]
                                         : pf[col - offset];
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */
esp_err_t display_init(const sh1107_config_t *config) {
    if (s_initialized) {
        return ESP_OK;
    }
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(sh1107_init(config), TAG, "sh1107_init failed");
    s_initialized = true;
    return ESP_OK;
}

esp_err_t display_clear(void) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    sh1107_clear(false);
    sh1107_flush();
    return ESP_OK;
}

esp_err_t display_render_boot(uint32_t hold_ms, const char *name,
                              const char *model, const char *version,
                              const char *hint) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    draw_boot(name, model, version, hint);
    sh1107_flush();
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    return ESP_OK;
}

esp_err_t display_render_status(const char *message) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    draw_status(message);
    sh1107_flush();
    return ESP_OK;
}

esp_err_t display_render_stock(const display_stock_data_t *data, uint8_t total,
                               uint8_t active) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    if (data == NULL || total == 0 || active >= total) {
        return ESP_ERR_INVALID_ARG;
    }
    draw_stock(data, total, active);
    sh1107_flush();
    return ESP_OK;
}

esp_err_t display_render_stock_transition(const display_stock_data_t *from,
                                          uint8_t from_active,
                                          const display_stock_data_t *to,
                                          uint8_t to_active, uint8_t total,
                                          bool forward) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    if (from == NULL || to == NULL || total == 0 || from_active >= total ||
        to_active >= total) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Capture both screens off-screen. */
    draw_stock(from, total, from_active);
    sh1107_snapshot(s_snap_a);
    draw_stock(to, total, to_active);
    sh1107_snapshot(s_snap_b);

    /* Slide `from` out and `to` in, one step per frame. The fixed header is
     * cleared and redrawn from the target screen each frame, so the status bar
     * and divider stay put while only the body scrolls. */
    for (int offset = 0; offset <= SH1107_WIDTH; offset += SLIDE_STEP_PX) {
        slide_frame(s_snap_a, s_snap_b, offset, forward, s_snap_out);
        sh1107_restore(s_snap_out);
        sh1107_rect(0, 0, SH1107_WIDTH, HEADER_H, false);
        draw_header(to, total, to_active);
        sh1107_flush();
        if (offset + SLIDE_STEP_PX <= SH1107_WIDTH) {
            vTaskDelay(pdMS_TO_TICKS(SLIDE_FRAME_MS));
        }
    }
    return ESP_OK;
}
