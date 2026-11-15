/**
 * @file sh1107.c
 * @brief Implementation of the reusable SH1107 OLED driver (P.007).
 *
 * Drives a 1.5" 128x128 monochrome OLED (SH1107 controller) over 4-wire SPI.
 * The panel RAM is organized in 16 pages of 128 bytes (8 rows each); the
 * framebuffer mirrors that layout and is pushed page by page on flush().
 *
 * References:
 *   - SH1107 datasheet (128x128): command set, DC-DC (0xAD), power sequence.
 *   - Adafruit SH110X library (init + page/column addressing).
 *   - ESP-IDF SPI master driver (driver/spi_master.h).
 */

#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sh1107.h"
#include "sh1107_font.h"

#define TAG "SH1107"

#define SPI_HOST_ID SPI2_HOST
#define SPI_CLK_HZ  (10 * 1000 * 1000) /* 10 MHz; lower to 4-8 MHz if unstable */

#define SH1107_PAGES (SH1107_HEIGHT / 8) /* 16 pages of 8 rows each */

#define SH1107_CONTRAST 0x70 /* 0x00..0xFF; 0x80 = datasheet default, lowered
                                a bit for a softer look */

/* Orientation. If the picture looks MIRRORED left/right, flip SEG_REMAP
 * between 0xA1 and 0xA0. If it looks UPSIDE DOWN, flip COM_SCAN between 0xC8
 * and 0xC0. To rotate 180 degrees (upside down + mirrored), flip BOTH. */
#define SH1107_SEG_REMAP 0xA0 /* segment (column) direction */
#define SH1107_COM_SCAN  0xC0 /* common (row) scan direction */

/* SH1107 command codes. */
#define CMD_DISPLAYOFF    0xAE
#define CMD_DISPLAYON     0xAF
#define CMD_CLOCKDIV      0xD5
#define CMD_MULTIPLEX     0xA8
#define CMD_DISPOFFSET    0xD3
#define CMD_STARTLINE     0xDC /* SH1107 uses 0xDC (not 0x40 like SSD1306) */
#define CMD_DCDC          0xAD /* SH1107 internal DC-DC converter */
#define CMD_SETCOMPINS    0xDA
#define CMD_CONTRAST      0x81
#define CMD_PRECHARGE     0xD9
#define CMD_VCOMDETECT    0xDB
#define CMD_ALLON_RESUME  0xA4
#define CMD_NORMALDISPLAY 0xA6
#define CMD_PAGEADDR      0xB0 /* page 0..15: 0xB0..0xBF */
#define CMD_LOWCOLUMN     0x00 /* column low nibble : 0x00..0x0F */
#define CMD_HIGHCOLUMN    0x10 /* column high nibble: 0x10..0x17 */

/* -------------------------------------------------------------------------
 * Internal state (private)
 * ------------------------------------------------------------------------- */
static spi_device_handle_t s_spi = NULL;
static sh1107_pins_t     s_pins;
static bool              s_initialized = false;

static uint8_t s_fb[SH1107_WIDTH * SH1107_PAGES]; /* 128 * 16 = 2048 bytes */

/* -------------------------------------------------------------------------
 * Low-level SPI helpers (private)
 * ------------------------------------------------------------------------- */
static void sh1107_cmd(uint8_t cmd) {
    gpio_set_level(s_pins.dc, 0); /* D/C# low  -> command */
    spi_transaction_t t = {
        .length    = 8,
        .tx_buffer = &cmd,
    };
    spi_device_polling_transmit(s_spi, &t);
}

static void sh1107_data(const uint8_t *data, size_t len) {
    gpio_set_level(s_pins.dc, 1); /* D/C# high -> data */
    spi_transaction_t t = {
        .length    = len * 8,
        .tx_buffer = data,
    };
    spi_device_polling_transmit(s_spi, &t);
}

/* -------------------------------------------------------------------------
 * Initialization (private)
 * ------------------------------------------------------------------------- */
static void sh1107_reset(void) {
    gpio_set_level(s_pins.rst, 0);
    vTaskDelay(pdMS_TO_TICKS(20)); /* hold RES low > 10us */
    gpio_set_level(s_pins.rst, 1);
    vTaskDelay(pdMS_TO_TICKS(100)); /* datasheet: wait 100ms */
}

static void sh1107_init_seq(void) {
    sh1107_reset();

    /* Init sequence for the 128x128 SH1107. The panel must be OFF while the
     * DC-DC and panel settings are written. */
    sh1107_cmd(CMD_DISPLAYOFF);
    sh1107_cmd(CMD_CLOCKDIV);   sh1107_cmd(0x51); /* oscillator / clock div */
    sh1107_cmd(CMD_MULTIPLEX);  sh1107_cmd(0x7F); /* 128 MUX (full 128 rows) */
    sh1107_cmd(CMD_DISPOFFSET); sh1107_cmd(0x00); /* display offset = 0 */
    sh1107_cmd(CMD_STARTLINE);  sh1107_cmd(0x00); /* start line = 0 */
    sh1107_cmd(CMD_DCDC);       sh1107_cmd(0x8A); /* internal DC-DC ON */
    sh1107_cmd(SH1107_SEG_REMAP);                 /* left/right orientation */
    sh1107_cmd(SH1107_COM_SCAN);                  /* top/bottom orientation */
    sh1107_cmd(CMD_SETCOMPINS); sh1107_cmd(0x12); /* 128x128 COM pins */
    sh1107_cmd(CMD_CONTRAST);   sh1107_cmd(SH1107_CONTRAST);
    sh1107_cmd(CMD_PRECHARGE);  sh1107_cmd(0x22);
    sh1107_cmd(CMD_VCOMDETECT); sh1107_cmd(0x35);
    sh1107_cmd(CMD_ALLON_RESUME);                 /* show RAM, not "all on" */
    sh1107_cmd(CMD_NORMALDISPLAY);                /* not inverted */
    sh1107_cmd(CMD_DISPLAYON);
}

/* -------------------------------------------------------------------------
 * Framebuffer primitives
 * ------------------------------------------------------------------------- */
static inline void fb_pixel(int x, int y, bool on) {
    if (x < 0 || x >= SH1107_WIDTH || y < 0 || y >= SH1107_HEIGHT) {
        return;
    }
    uint8_t *byte = &s_fb[(y / 8) * SH1107_WIDTH + x];
    if (on) {
        *byte |= (uint8_t)(1u << (y % 8));
    } else {
        *byte &= (uint8_t)~(1u << (y % 8));
    }
}

/* -------------------------------------------------------------------------
 * Text (private)
 * ------------------------------------------------------------------------- */
static void draw_char(int x, int y, char c, bool on, int scale, bool bold) {
    if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7E) {
        c = ' ';
    }
    const uint8_t *glyph = sh1107_font_5x7[(unsigned char)c - 0x20];
    for (int col = 0; col < SH1107_FONT_CHAR_W; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < SH1107_FONT_CHAR_H; row++) {
            if (!(bits & (1u << row))) {
                continue;
            }
            /* Scale each lit font pixel into a `scale` x `scale` block; in
             * bold mode the block is duplicated one `scale` step to the right
             * so vertical strokes are twice as wide. */
            for (int dy = 0; dy < scale; dy++) {
                for (int dx = 0; dx < scale; dx++) {
                    fb_pixel(x + col * scale + dx, y + row * scale + dy, on);
                    if (bold) {
                        fb_pixel(x + col * scale + dx + scale,
                                 y + row * scale + dy, on);
                    }
                }
            }
        }
    }
}

static void draw_text(int x, int y, const char *str, bool on, int scale,
                      bool bold) {
    while (*str) {
        draw_char(x, y, *str, on, scale, bold);
        /* Bold glyphs are one `scale` step wider (the extra stroke spills into
         * the column to the right), so advance one extra step to keep the
         * inter-character gap and prevent letters from touching. */
        x += (SH1107_FONT_CHAR_W + 1) * scale + (bold ? scale : 0);
        str++;
    }
}

/* -------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */
esp_err_t sh1107_init(const sh1107_pins_t *pins) {
    if (s_initialized) {
        return ESP_OK;
    }
    if (pins == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_pins = *pins;

    /* SPI bus: MOSI / CLK, no MISO, hardware CS on the `cs` pin. */
    spi_bus_config_t bus = {
        .mosi_io_num     = s_pins.mosi,
        .miso_io_num     = -1,
        .sclk_io_num     = s_pins.clk,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = SH1107_WIDTH * SH1107_PAGES + 16,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO),
                        TAG, "spi_bus_initialize failed");

    spi_device_interface_config_t dev = {
        .clock_speed_hz = SPI_CLK_HZ,
        .mode           = 0, /* SH1107 uses SPI mode 0 */
        .spics_io_num   = s_pins.cs,
        .queue_size     = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(SPI_HOST_ID, &dev, &s_spi),
                        TAG, "spi_bus_add_device failed");

    /* DC and RST are plain GPIO outputs. */
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << s_pins.dc) | (1ULL << s_pins.rst),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "gpio_config failed");

    s_initialized = true;
    sh1107_init_seq();
    sh1107_clear(false);
    sh1107_flush();
    return ESP_OK;
}

void sh1107_clear(bool on) {
    memset(s_fb, on ? 0xFF : 0x00, sizeof(s_fb));
}

void sh1107_flush(void) {
    for (int page = 0; page < SH1107_PAGES; page++) {
        sh1107_cmd(CMD_PAGEADDR | page);
        sh1107_cmd(CMD_LOWCOLUMN); /* start at column 0 */
        sh1107_cmd(CMD_HIGHCOLUMN);
        sh1107_data(&s_fb[(size_t)page * SH1107_WIDTH], SH1107_WIDTH);
    }
}

void sh1107_snapshot(uint8_t *dst) {
    memcpy(dst, s_fb, sizeof(s_fb));
}

void sh1107_restore(const uint8_t *src) {
    memcpy(s_fb, src, sizeof(s_fb));
}

void sh1107_pixel(int x, int y, bool on) {
    fb_pixel(x, y, on);
}

void sh1107_hline(int x0, int x1, int y, bool on) {
    for (int x = x0; x <= x1; x++) {
        fb_pixel(x, y, on);
    }
}

void sh1107_vline(int x, int y0, int y1, bool on) {
    for (int y = y0; y <= y1; y++) {
        fb_pixel(x, y, on);
    }
}

void sh1107_rect(int x, int y, int w, int h, bool on) {
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            fb_pixel(x + dx, y + dy, on);
        }
    }
}

void sh1107_rect_outline(int x, int y, int w, int h, bool on) {
    sh1107_hline(x, x + w - 1, y, on);
    sh1107_hline(x, x + w - 1, y + h - 1, on);
    sh1107_vline(x, y, y + h - 1, on);
    sh1107_vline(x + w - 1, y, y + h - 1, on);
}

void sh1107_line(int x0, int y0, int x1, int y1, bool on) {
    int dx = abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        fb_pixel(x0, y0, on);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void sh1107_circle(int cx, int cy, int r, bool on) {
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        fb_pixel(cx + x, cy + y, on);
        fb_pixel(cx + y, cy + x, on);
        fb_pixel(cx - y, cy + x, on);
        fb_pixel(cx - x, cy + y, on);
        fb_pixel(cx - x, cy - y, on);
        fb_pixel(cx - y, cy - x, on);
        fb_pixel(cx + y, cy - x, on);
        fb_pixel(cx + x, cy - y, on);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void sh1107_fill_circle(int cx, int cy, int r, bool on) {
    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            if (x * x + y * y <= r * r) {
                fb_pixel(cx + x, cy + y, on);
            }
        }
    }
}

int sh1107_text_width(const char *str, int scale) {
    return (int)strlen(str) * (SH1107_FONT_CHAR_W + 1) * scale - scale;
}

int sh1107_text_bold_width(const char *str, int scale) {
    return sh1107_text_width(str, scale) + (int)strlen(str) * scale;
}

void sh1107_text(int x, int y, const char *str, bool on, int scale) {
    draw_text(x, y, str, on, scale, false);
}

void sh1107_text_bold(int x, int y, const char *str, bool on, int scale) {
    draw_text(x, y, str, on, scale, true);
}

void sh1107_text_center(int y, const char *str, bool on, int scale) {
    sh1107_text((SH1107_WIDTH - sh1107_text_width(str, scale)) / 2, y, str, on,
                scale);
}

void sh1107_text_right(int right, int y, const char *str, bool on, int scale) {
    sh1107_text(right - sh1107_text_width(str, scale), y, str, on, scale);
}

/* -------------------------------------------------------------------------
 * Self-test patterns
 * ------------------------------------------------------------------------- */
void sh1107_test_all_on(void) {
    ESP_LOGI(TAG, "Self-test: all pixels on (dark pixel = dead pixel)");
    sh1107_clear(true);
    sh1107_flush();
}

void sh1107_test_all_off(void) {
    ESP_LOGI(TAG, "Self-test: all pixels off (lit pixel = stuck pixel)");
    sh1107_clear(false);
    sh1107_flush();
}

void sh1107_test_h_lines(void) {
    ESP_LOGI(TAG, "Self-test: horizontal lines (dark line = dead line)");
    sh1107_clear(false);
    for (int y = 0; y < SH1107_HEIGHT; y += 2) {
        sh1107_hline(0, SH1107_WIDTH - 1, y, true);
    }
    sh1107_flush();
}

void sh1107_test_v_lines(void) {
    ESP_LOGI(TAG, "Self-test: vertical lines (dark column = dead column)");
    sh1107_clear(false);
    for (int x = 0; x < SH1107_WIDTH; x += 2) {
        sh1107_vline(x, 0, SH1107_HEIGHT - 1, true);
    }
    sh1107_flush();
}

void sh1107_test_checker(void) {
    ESP_LOGI(TAG, "Self-test: checkerboard (isolated pixel faults)");
    sh1107_clear(false);
    for (int y = 0; y < SH1107_HEIGHT; y++) {
        for (int x = 0; x < SH1107_WIDTH; x++) {
            fb_pixel(x, y, ((x / 8) + (y / 8)) % 2 == 0);
        }
    }
    sh1107_flush();
}

void sh1107_test_orientation(void) {
    ESP_LOGI(TAG, "Self-test: border + orientation markers");
    sh1107_clear(false);

    /* 1px border at the edges. */
    sh1107_rect_outline(0, 0, SH1107_WIDTH, SH1107_HEIGHT, true);

    /* Filled square at the origin (0,0): marks the TOP-LEFT corner. */
    sh1107_rect(2, 2, 8, 8, true);

    /* Crosshair through the exact center (64,64). */
    sh1107_hline(44, 83, 64, true);
    sh1107_vline(64, 44, 83, true);

    sh1107_text_center(14, "TOP", true, 2);
    sh1107_text_center(SH1107_HEIGHT - 15, "BOTTOM", true, 1);
    sh1107_text(4, 61, "LEFT", true, 1);
    sh1107_text(SH1107_WIDTH - 4 - sh1107_text_width("RIGHT", 1), 61, "RIGHT",
                true, 1);
    sh1107_flush();
}

void sh1107_test_sweep_columns(void) {
    ESP_LOGI(TAG, "Self-test: vertical sweep (each column)");
    for (int x = 0; x < SH1107_WIDTH; x++) {
        sh1107_clear(false);
        sh1107_vline(x, 0, SH1107_HEIGHT - 1, true);
        sh1107_flush();
        vTaskDelay(pdMS_TO_TICKS(6));
    }
}

void sh1107_test_sweep_rows(void) {
    ESP_LOGI(TAG, "Self-test: horizontal sweep (each row)");
    for (int y = 0; y < SH1107_HEIGHT; y++) {
        sh1107_clear(false);
        sh1107_hline(0, SH1107_WIDTH - 1, y, true);
        sh1107_flush();
        vTaskDelay(pdMS_TO_TICKS(6));
    }
}
