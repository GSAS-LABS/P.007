/**
 * @file display.c
 * @brief Implementation of the application display layer (P.007).
 *
 * Composes two screens — the boot screen and the stock ticker screen — on top
 * of the reusable SH1107 driver. All drawing is done with the sh1107_*
 * primitives; this file has no knowledge of SPI or the panel itself.
 */

#include <stdio.h>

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
#define TICKER_Y     26 /* ticker baseline (scale 1, bold)         */
#define CHANGE_Y     26 /* change % baseline (scale 1)             */
#define PRICE_Y      43 /* price baseline                          */
#define PRICE_SCALE   2 /* price text scale                        */
#define CURRENCY_Y   46 /* currency baseline (scale 1)             */
#define MAXMIN_Y     67 /* day high/low baseline (scale 1)         */
#define DIVIDER_2_Y  87 /* line above the graph                    */
#define GRAPH_X       4 /* graph box top-left                      */
#define GRAPH_Y      91
#define GRAPH_W     120
#define GRAPH_H      33

/* -------------------------------------------------------------------------
 * Internal state (private)
 * ------------------------------------------------------------------------- */
static bool s_initialized = false;

/* -------------------------------------------------------------------------
 * Icons (private, drawn with primitives)
 * ------------------------------------------------------------------------- */
static void draw_check(int x, int y, int s) {
    /* Check mark: two 2px strokes meeting at the bottom vertex. The left leg
     * (short arm) goes up-left and the right leg (long arm) up-right. All
     * dimensions scale with `s`; the mark spans the full `s`x`s` box. */
    int vx = x + s / 2 - 2;    /* bottom vertex */
    int vy = y + s - 1;
    int arm_short = s * 4 / 10;   /* left leg (slightly longer) */
    int arm_long  = s * 7 / 10;   /* right leg */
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
 * right and bottom-aligned. When disconnected nothing is drawn; otherwise the
 * `bars` (1..4) leftmost bars are filled. */
static void draw_signal(int x, int y, bool connected, uint8_t bars) {
    static const uint8_t heights[4] = {4, 6, 8, 10};

    if (!connected) {
        return;
    }
    if (bars > 4) {
        bars = 4;
    }
    int base = y + 10; /* bottom edge of the tallest bar */
    for (uint8_t i = 0; i < bars; i++) {
        sh1107_rect(x + i * 3, base - heights[i], 2, heights[i], true);
    }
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
static void draw_boot(const char *name, const char *model, const char *version,
                      const char *hint) {
    char buf[48];

    sh1107_clear(false);

    /* Brand logo (downsampled to 20x31), centered. */
    draw_logo((SH1107_WIDTH - LOGO_W / 2) / 2, 30);

    /* Text block, centered (below the logo). */
    sh1107_text_center(74, name, true, 1);
    snprintf(buf, sizeof(buf), "%s -- %s", model, version);
    sh1107_text_center(86, buf, true, 1);
    sh1107_text_center(98, hint, true, 1);
}

static void draw_stock(const display_stock_data_t *d) {
    char buf[16];

    sh1107_clear(false);

    /* Top status bar: update interval (left, with a refresh icon), signal
     * strength and last-update status (right). */
    draw_refresh(4, 2, 12);
    snprintf(buf, sizeof(buf), "%um", (unsigned)d->update_interval_min);
    sh1107_text(20, 7, buf, true, 1);
    if (d->last_update_ok) {
        draw_check(97, 6, 8);
    } else {
        draw_cross(97, 6, 8);
    }
    draw_signal(113, 3, d->wifi_connected, d->wifi_bars);
    sh1107_hline(0, SH1107_WIDTH - 1, DIVIDER_1_Y, true);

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

/* -------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */
esp_err_t display_init(const sh1107_pins_t *pins) {
    if (s_initialized) {
        return ESP_OK;
    }
    if (pins == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(sh1107_init(pins), TAG, "sh1107_init failed");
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

esp_err_t display_render_stock(const display_stock_data_t *data) {
    ESP_RETURN_ON_FALSE(s_initialized, ESP_ERR_INVALID_STATE, TAG,
                        "not initialized");
    if (data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    draw_stock(data);
    sh1107_flush();
    return ESP_OK;
}
