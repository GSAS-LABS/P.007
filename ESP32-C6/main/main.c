/**
 * @file main.c
 * @brief P.007 (GSAS-LABS) — application entry point.
 *
 * Boot flow (for now, layout only — no Wi-Fi / API yet):
 *   - initialize the display,
 *   - show the boot screen,
 *   - render the stock ticker screen with mock data.
 *
 * The network layer (Wi-Fi + stock API) will be added in a future step; the
 * screen is rendered with placeholder data so the layout can be validated.
 */

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_log.h"

#include "display.h"

#include "app_config.h"
#include "app_strings.h"

static const char *TAG = "MAIN";

/* Mock daily closing prices, in BRL cents (one point per day, oldest first),
 * used to validate the sparkline. The real series will come from the API. */
static const int s_price_history[] = {3390, 3405, 3420, 3380, 3435, 3450, 3456};

/* Placeholder stock data (B3 / BRL). The update interval comes from the build
 * configuration; the ticker is hard-coded and the rest is mocked until the
 * API lands. */
static const display_stock_data_t s_stock = {
    .symbol              = "PETR4",
    .price               = "34,56",
    .currency            = "BRL",
    .change_pct          = "+1,24%",
    .day_high            = "35,10",
    .day_low             = "33,90",
    .update_interval_min = APP_UPDATE_INTERVAL_MIN,
    .last_update_ok      = true,
    .wifi_connected      = true,
    .wifi_bars           = 4,
    .price_history       = s_price_history,
    .history_days        = sizeof(s_price_history) / sizeof(s_price_history[0]),
};

void app_main(void) {
    const sh1107_pins_t pins = {
        .mosi = DISPLAY_PIN_MOSI,
        .clk  = DISPLAY_PIN_CLK,
        .cs   = DISPLAY_PIN_CS,
        .dc   = DISPLAY_PIN_DC,
        .rst  = DISPLAY_PIN_RST,
    };

    ESP_LOGI(TAG, "Initializing display...");
    ESP_ERROR_CHECK(display_init(&pins));

    ESP_LOGI(TAG, "Rendering boot screen...");
    ESP_ERROR_CHECK(display_render_boot(DISPLAY_BOOT_MS, APP_DEFAULT_NAME,
                                        APP_HW_MODEL, APP_FW_VERSION,
                                        STR_BOOT_STARTING));

    ESP_LOGI(TAG, "Rendering stock screen...");
    ESP_ERROR_CHECK(display_render_stock(&s_stock));

    /* Steady state: nothing to update yet. The periodic refresh loop will be
     * added together with the network/API layer. */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
