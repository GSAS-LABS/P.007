/**
 * @file main.c
 * @brief OLED 1.5" 128x128 (SH1107, SPI) — full self-test for P.007.
 *
 * Cycles through a sequence of test patterns so you can visually confirm that
 * every pixel, every row and every column works, and so you can tell which
 * physical side is LEFT / RIGHT / TOP / BOTTOM (and detect a mirrored or
 * rotated picture).
 *
 * Board : Seeed XIAO ESP32-C6 (ESP32-C6, ESP-IDF 6.x)
 * Panel : 1.5" OLED 128x128, SH1107 controller, 4-wire SPI
 *
 * Wiring (already defined in app_config.h):
 *   OLED VCC -> 3V3          OLED GND -> GND
 *   OLED CLK -> D8  (GPIO19)   OLED DIN -> D10 (GPIO18 = MOSI)
 *   OLED RES -> D1  (GPIO1)    OLED DC  -> D2  (GPIO2)
 *   OLED CS  -> D3  (GPIO21)
 *
 * References:
 *   - SH1107 datasheet (128x128): command set, DC-DC (0xAD), power sequence
 *   - Adafruit SH110X library (init + page/column addressing, no column offset)
 *   - ESP-IDF SPI master driver (driver/spi_master.h)
 */

#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"

#include "app_config.h"

static const char *TAG = "oled_test";

/* ------------------------------------------------------------------------- */
/* Display geometry and tuning                                                */
/* ------------------------------------------------------------------------- */
#define DISP_W      128          /* horizontal pixels (columns)               */
#define DISP_H      128          /* vertical pixels (rows)                    */
#define DISP_PAGES  (DISP_H / 8) /* SH1107 RAM is organized in 8-row pages    */

#define SH1107_CONTRAST 0x80     /* 0x00..0xFF; 0x80 is the datasheet default */
#define SPI_CLK_HZ (10 * 1000 * 1000) /* 10 MHz; lower to 4-8 MHz if unstable */

/* Orientation. If the picture looks MIRRORED left/right, flip SEG_REMAP
 * between 0xA1 and 0xA0. If it looks UPSIDE DOWN, flip COM_SCAN between 0xC8
 * and 0xC0. To rotate 180 degrees (upside down + mirrored), flip BOTH.
 * Leave the rest of the code untouched. */
#define SH1107_SEG_REMAP 0xA0    /* segment (column) direction               */
#define SH1107_COM_SCAN  0xC0    /* common (row) scan direction              */

/* ------------------------------------------------------------------------- */
/* SH1107 command codes (single-byte and double-byte commands)                */
/* ------------------------------------------------------------------------- */
#define CMD_DISPLAYOFF    0xAE
#define CMD_DISPLAYON     0xAF
#define CMD_CLOCKDIV      0xD5
#define CMD_MULTIPLEX     0xA8
#define CMD_DISPOFFSET    0xD3
#define CMD_STARTLINE     0xDC   /* SH1107 uses 0xDC (not 0x40 like SSD1306) */
#define CMD_DCDC          0xAD   /* SH1107 internal DC-DC converter           */
#define CMD_SETCOMPINS    0xDA
#define CMD_CONTRAST      0x81
#define CMD_PRECHARGE     0xD9
#define CMD_VCOMDETECT    0x0DB
#define CMD_ALLON_RESUME  0xA4
#define CMD_NORMALDISPLAY 0xA6
#define CMD_PAGEADDR      0xB0   /* page 0..15: 0xB0..0xBF                   */
#define CMD_LOWCOLUMN     0x00   /* column low nibble : 0x00..0x0F           */
#define CMD_HIGHCOLUMN    0x10   /* column high nibble: 0x10..0x17           */

/* ------------------------------------------------------------------------- */
/* Global state                                                              */
/* ------------------------------------------------------------------------- */
static uint8_t s_fb[DISP_W * DISP_PAGES];  /* framebuffer: 128 * 16 = 2048 B  */
static spi_device_handle_t s_spi;

/* ------------------------------------------------------------------------- */
/* Low-level SPI helpers                                                     */
/* ------------------------------------------------------------------------- */
static void sh1107_cmd(uint8_t cmd)
{
    gpio_set_level(DISPLAY_PIN_DC, 0);           /* D/C# low  -> command */
    spi_transaction_t t = {0};
    t.length = 8;
    t.tx_buffer = &cmd;
    spi_device_polling_transmit(s_spi, &t);
}

static void sh1107_data(const uint8_t *data, size_t len)
{
    gpio_set_level(DISPLAY_PIN_DC, 1);           /* D/C# high -> data */
    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = data;
    spi_device_polling_transmit(s_spi, &t);
}

/* ------------------------------------------------------------------------- */
/* Initialization                                                            */
/* ------------------------------------------------------------------------- */
static void sh1107_reset(void)
{
    gpio_set_level(DISPLAY_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));               /* hold RES low > 10us */
    gpio_set_level(DISPLAY_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));              /* datasheet: wait 100ms */
}

static void sh1107_init(void)
{
    sh1107_reset();

    /* Init sequence for the 128x128 SH1107. The panel must be OFF while the
     * DC-DC and panel settings are written. */
    sh1107_cmd(CMD_DISPLAYOFF);
    sh1107_cmd(CMD_CLOCKDIV);    sh1107_cmd(0x51); /* oscillator / clock div */
    sh1107_cmd(CMD_MULTIPLEX);   sh1107_cmd(0x7F); /* 128 MUX (full 128 rows) */
    sh1107_cmd(CMD_DISPOFFSET);  sh1107_cmd(0x00); /* display offset = 0 */
    sh1107_cmd(CMD_STARTLINE);   sh1107_cmd(0x00); /* start line = 0 */
    sh1107_cmd(CMD_DCDC);        sh1107_cmd(0x8A); /* internal DC-DC ON */
    sh1107_cmd(SH1107_SEG_REMAP);                  /* left/right orientation */
    sh1107_cmd(SH1107_COM_SCAN);                   /* top/bottom orientation */
    sh1107_cmd(CMD_SETCOMPINS);  sh1107_cmd(0x12); /* 128x128 COM pins */
    sh1107_cmd(CMD_CONTRAST);    sh1107_cmd(SH1107_CONTRAST);
    sh1107_cmd(CMD_PRECHARGE);   sh1107_cmd(0x22);
    sh1107_cmd(CMD_VCOMDETECT);  sh1107_cmd(0x35);
    sh1107_cmd(CMD_ALLON_RESUME);                  /* show RAM, not "all on" */
    sh1107_cmd(CMD_NORMALDISPLAY);                 /* not inverted */
    sh1107_cmd(CMD_DISPLAYON);
}

/* Send the whole framebuffer to the panel, page by page. */
static void sh1107_flush(const uint8_t *fb)
{
    for (int page = 0; page < DISP_PAGES; page++) {
        sh1107_cmd(CMD_PAGEADDR | page);
        sh1107_cmd(CMD_LOWCOLUMN);                 /* start at column 0 */
        sh1107_cmd(CMD_HIGHCOLUMN);
        sh1107_data(fb + (size_t)page * DISP_W, DISP_W);
    }
}

/* ------------------------------------------------------------------------- */
/* Framebuffer drawing primitives                                            */
/* ------------------------------------------------------------------------- */
static void fb_clear(uint8_t *fb, bool on)
{
    memset(fb, on ? 0xFF : 0x00, DISP_W * DISP_PAGES);
}

static void fb_pixel(uint8_t *fb, int x, int y, bool on)
{
    if (x < 0 || x >= DISP_W || y < 0 || y >= DISP_H) {
        return;
    }
    uint8_t *byte = &fb[(y / 8) * DISP_W + x];
    if (on) {
        *byte |= (uint8_t)(1u << (y % 8));
    } else {
        *byte &= (uint8_t)~(1u << (y % 8));
    }
}

static void fb_hline(uint8_t *fb, int x0, int x1, int y, bool on)
{
    for (int x = x0; x <= x1; x++) {
        fb_pixel(fb, x, y, on);
    }
}

static void fb_vline(uint8_t *fb, int x, int y0, int y1, bool on)
{
    for (int y = y0; y <= y1; y++) {
        fb_pixel(fb, x, y, on);
    }
}

static void fb_rect(uint8_t *fb, int x, int y, int w, int h, bool on)
{
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            fb_pixel(fb, x + dx, y + dy, on);
        }
    }
}

static void fb_rect_outline(uint8_t *fb, int x, int y, int w, int h, bool on)
{
    fb_hline(fb, x, x + w - 1, y, on);
    fb_hline(fb, x, x + w - 1, y + h - 1, on);
    fb_vline(fb, x, y, y + h - 1, on);
    fb_vline(fb, x + w - 1, y, y + h - 1, on);
}

/* ------------------------------------------------------------------------- */
/* 5x7 font (public-domain style, LSB = top row) and text drawing            */
/* ------------------------------------------------------------------------- */
/* Glyphs for ASCII 0x20..0x5A (space, '-' and '0'..'9', 'A'..'Z'). Each glyph
 * is 5 bytes; every byte is one column and bit 0 is the top pixel row. */
static const uint8_t FONT5X7[][5] = {
    [0x20 - 0x20] = {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    [0x2D - 0x20] = {0x08, 0x08, 0x08, 0x08, 0x08}, /* '-' */
    [0x30 - 0x20] = {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* '0' */
    [0x31 - 0x20] = {0x00, 0x42, 0x7F, 0x40, 0x00}, /* '1' */
    [0x32 - 0x20] = {0x42, 0x61, 0x51, 0x49, 0x46}, /* '2' */
    [0x33 - 0x20] = {0x21, 0x41, 0x45, 0x4B, 0x31}, /* '3' */
    [0x34 - 0x20] = {0x18, 0x14, 0x12, 0x7F, 0x10}, /* '4' */
    [0x35 - 0x20] = {0x27, 0x45, 0x45, 0x45, 0x39}, /* '5' */
    [0x36 - 0x20] = {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* '6' */
    [0x37 - 0x20] = {0x01, 0x71, 0x09, 0x05, 0x03}, /* '7' */
    [0x38 - 0x20] = {0x36, 0x49, 0x49, 0x49, 0x36}, /* '8' */
    [0x39 - 0x20] = {0x06, 0x49, 0x49, 0x29, 0x1E}, /* '9' */
    [0x41 - 0x20] = {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 'A' */
    [0x42 - 0x20] = {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 'B' */
    [0x43 - 0x20] = {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 'C' */
    [0x44 - 0x20] = {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 'D' */
    [0x45 - 0x20] = {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 'E' */
    [0x46 - 0x20] = {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 'F' */
    [0x47 - 0x20] = {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 'G' */
    [0x48 - 0x20] = {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 'H' */
    [0x49 - 0x20] = {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 'I' */
    [0x4A - 0x20] = {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 'J' */
    [0x4B - 0x20] = {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 'K' */
    [0x4C - 0x20] = {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 'L' */
    [0x4D - 0x20] = {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 'M' */
    [0x4E - 0x20] = {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 'N' */
    [0x4F - 0x20] = {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 'O' */
    [0x50 - 0x20] = {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 'P' */
    [0x51 - 0x20] = {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 'Q' */
    [0x52 - 0x20] = {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 'R' */
    [0x53 - 0x20] = {0x46, 0x49, 0x49, 0x49, 0x31}, /* 'S' */
    [0x54 - 0x20] = {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 'T' */
    [0x55 - 0x20] = {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 'U' */
    [0x56 - 0x20] = {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 'V' */
    [0x57 - 0x20] = {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 'W' */
    [0x58 - 0x20] = {0x63, 0x14, 0x08, 0x14, 0x63}, /* 'X' */
    [0x59 - 0x20] = {0x07, 0x08, 0x70, 0x08, 0x07}, /* 'Y' */
    [0x5A - 0x20] = {0x61, 0x51, 0x49, 0x45, 0x43}, /* 'Z' */
};

static void fb_char(uint8_t *fb, int x, int y, char c, bool on, int scale)
{
    if (c < 0x20 || c > 0x5A) {
        c = 0x20;
    }
    const uint8_t *glyph = FONT5X7[c - 0x20];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 8; row++) {
            if (bits & (1u << row)) {
                fb_rect(fb, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static int fb_text_width(const char *s, int scale)
{
    return (int)strlen(s) * 6 * scale - scale; /* 5px glyph + 1px spacing */
}

static void fb_text(uint8_t *fb, int x, int y, const char *s, bool on, int scale)
{
    while (*s) {
        fb_char(fb, x, y, *s, on, scale);
        x += 6 * scale;
        s++;
    }
}

static void fb_text_center(uint8_t *fb, int y, const char *s, bool on, int scale)
{
    fb_text(fb, (DISP_W - fb_text_width(s, scale)) / 2, y, s, on, scale);
}

/* ------------------------------------------------------------------------- */
/* Test patterns                                                             */
/* ------------------------------------------------------------------------- */
typedef void (*pattern_fn)(uint8_t *fb);

static void test_all_on(uint8_t *fb)     /* every pixel lit */
{
    fb_clear(fb, true);
}

static void test_all_off(uint8_t *fb)    /* every pixel dark */
{
    fb_clear(fb, false);
}

static void test_h_lines(uint8_t *fb)    /* 1px horizontal lines, step 2 */
{
    fb_clear(fb, false);
    for (int y = 0; y < DISP_H; y += 2) {
        fb_hline(fb, 0, DISP_W - 1, y, true);
    }
}

static void test_v_lines(uint8_t *fb)    /* 1px vertical lines, step 2 */
{
    fb_clear(fb, false);
    for (int x = 0; x < DISP_W; x += 2) {
        fb_vline(fb, x, 0, DISP_H - 1, true);
    }
}

static void test_checker(uint8_t *fb)    /* 8x8 checkerboard */
{
    fb_clear(fb, false);
    for (int y = 0; y < DISP_H; y++) {
        for (int x = 0; x < DISP_W; x++) {
            fb_pixel(fb, x, y, ((x / 8) + (y / 8)) % 2 == 0);
        }
    }
}

/* Border + labeled sides + origin marker. This is the test that tells you
 * which side is which and whether the picture is mirrored/rotated. */
static void test_orientation(uint8_t *fb)
{
    fb_clear(fb, false);

    fb_rect_outline(fb, 0, 0, DISP_W, DISP_H, true); /* 1px border at edges */

    /* Filled square at the origin (0,0): this marks the TOP-LEFT corner. */
    fb_rect(fb, 2, 2, 8, 8, true);

    /* Crosshair through the exact center (64,64). */
    fb_hline(fb, 44, 83, 64, true);
    fb_vline(fb, 64, 44, 83, true);

    fb_text_center(fb, 14, "TOP", true, 2);
    fb_text_center(fb, DISP_H - 15, "BOTTOM", true, 1);
    fb_text(fb, 4, 61, "LEFT", true, 1);
    fb_text(fb, DISP_W - 4 - fb_text_width("RIGHT", 1), 61, "RIGHT", true, 1);
}

/* ------------------------------------------------------------------------- */
/* Animated sweeps (verify every single column, then every single row)       */
/* ------------------------------------------------------------------------- */
static void sweep_columns(void)
{
    ESP_LOGI(TAG, "Teste 7/8: VARREDURA VERTICAL -> confere cada coluna");
    for (int x = 0; x < DISP_W; x++) {
        fb_clear(s_fb, false);
        fb_vline(s_fb, x, 0, DISP_H - 1, true);
        sh1107_flush(s_fb);
        vTaskDelay(pdMS_TO_TICKS(6));
    }
}

static void sweep_rows(void)
{
    ESP_LOGI(TAG, "Teste 8/8: VARREDURA HORIZONTAL -> confere cada linha");
    for (int y = 0; y < DISP_H; y++) {
        fb_clear(s_fb, false);
        fb_hline(s_fb, 0, DISP_W - 1, y, true);
        sh1107_flush(s_fb);
        vTaskDelay(pdMS_TO_TICKS(6));
    }
}

/* ------------------------------------------------------------------------- */
/* Helpers and entry point                                                   */
/* ------------------------------------------------------------------------- */
static void run_test(uint8_t *fb, const char *msg, pattern_fn fn, uint32_t ms)
{
    ESP_LOGI(TAG, "%s", msg);
    fn(fb);
    sh1107_flush(fb);
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void show_title(void)
{
    fb_clear(s_fb, false);
    fb_text_center(s_fb, 40, "SH1107", true, 2);
    fb_text_center(s_fb, 70, "OLED TEST", true, 1);
    sh1107_flush(s_fb);
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_BOOT_MS));
}

void app_main(void)
{
    /* --- SPI bus: MOSI / CLK, no MISO, hardware CS on D3 ----------------- */
    spi_bus_config_t buscfg = {
        .mosi_io_num = DISPLAY_PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = DISPLAY_PIN_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISP_W * DISP_PAGES + 16,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = SPI_CLK_HZ,
        .mode = 0,               /* SH1107 uses SPI mode 0 */
        .spics_io_num = DISPLAY_PIN_CS,
        .queue_size = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &s_spi));

    /* --- DC and RST are plain GPIO outputs ------------------------------- */
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << DISPLAY_PIN_DC) | (1ULL << DISPLAY_PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));

    sh1107_init();

    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, " OLED 1.5\" 128x128 SH1107 - teste de tela");
    ESP_LOGI(TAG, " MOSI=D10(GPIO18) CLK=D8(GPIO19) CS=D3(GPIO21)");
    ESP_LOGI(TAG, " DC=D2(GPIO2) RES=D1(GPIO1)");
    ESP_LOGI(TAG, " Se a imagem sair ESPELHADA, troque SH1107_SEG_REMAP");
    ESP_LOGI(TAG, " Se sair DE CABECA PARA BAIXO, troque SH1107_COM_SCAN");
    ESP_LOGI(TAG, "==================================================");

    show_title();

    while (1) {
        run_test(s_fb,
                 "Teste 1/8: TUDO ACESO (branco) -> pixel apagado = pixel morto",
                 test_all_on, 1800);
        run_test(s_fb,
                 "Teste 2/8: TUDO APAGADO -> pixel aceso = pixel travado",
                 test_all_off, 1800);
        run_test(s_fb,
                 "Teste 3/8: LINHAS HORIZONTAIS -> linha escura = linha morta",
                 test_h_lines, 1800);
        run_test(s_fb,
                 "Teste 4/8: LINHAS VERTICAIS -> coluna escura = coluna morta",
                 test_v_lines, 1800);
        run_test(s_fb,
                 "Teste 5/8: XADREZ -> falhas isoladas de pixels",
                 test_checker, 1800);
        run_test(s_fb,
                 "Teste 6/8: BORDAS + LADOS -> quadrado = origem (0,0) = cima-esquerda",
                 test_orientation, 2500);
        sweep_columns();
        sweep_rows();
    }
}
