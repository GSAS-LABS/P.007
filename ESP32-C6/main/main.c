/**
 * @file main.c
 * @brief P.007 (GSAS-LABS) — application entry point.
 *
 * Boot flow:
 *   - initialize the system layer (NVS + default event loop),
 *   - initialize the display and the action button,
 *   - show the boot screen,
 *   - connect to Wi-Fi (retrying until success),
 *   - render the first stock screen,
 *   - cycle through the actions on button gestures (single click = next,
 *     double click = previous), animating a horizontal slide between screens.
 *
 * The stock data is still mocked; the network/API layer that fills it (and the
 * periodic refresh) will be added in a future step. The Wi-Fi link is already
 * live and mirrored on the screen (connected flag + signal bars).
 */

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "display.h"
#include "button.h"
#include "wifi.h"

#include "app_config.h"
#include "app_strings.h"

static const char *TAG = "MAIN";

/* Mock daily closing prices, in BRL cents (one point per day, oldest first),
 * used to validate the sparkline. The real series will come from the API. */
static const int s_history_petr4[] = {3390, 3405, 3420, 3380, 3435, 3450, 3456};
static const int s_history_vale3[] = {6100, 6150, 6080, 6200, 6250, 6300, 6280};
static const int s_history_itub4[] = {3200, 3180, 3220, 3250, 3300, 3280, 3320};

/* Placeholder stock data (B3 / BRL), one entry per action. The update interval
 * comes from the build configuration; the tickers are hard-coded and the rest
 * is mocked until the API lands. Add or remove entries here to change the
 * number of actions — the page indicator adapts automatically. */
static display_stock_data_t s_stocks[] = {
    {
        .symbol              = "PETR4",
        .price               = "34,56",
        .currency            = "BRL",
        .change_pct          = "+1,24%",
        .day_high            = "35,10",
        .day_low             = "33,90",
        .update_interval_min = APP_UPDATE_INTERVAL_MIN,
        .last_update_ok      = false,
        .wifi_connected      = false,
        .wifi_bars           = 0,
        .price_history       = s_history_petr4,
        .history_days        = sizeof(s_history_petr4) / sizeof(s_history_petr4[0]),
    },
    {
        .symbol              = "VALE3",
        .price               = "62,80",
        .currency            = "BRL",
        .change_pct          = "-0,87%",
        .day_high            = "63,45",
        .day_low             = "61,90",
        .update_interval_min = APP_UPDATE_INTERVAL_MIN,
        .last_update_ok      = false,
        .wifi_connected      = false,
        .wifi_bars           = 0,
        .price_history       = s_history_vale3,
        .history_days        = sizeof(s_history_vale3) / sizeof(s_history_vale3[0]),
    },
    {
        .symbol              = "ITUB4",
        .price               = "33,20",
        .currency            = "BRL",
        .change_pct          = "+0,42%",
        .day_high            = "33,60",
        .day_low             = "32,80",
        .update_interval_min = APP_UPDATE_INTERVAL_MIN,
        .last_update_ok      = false,
        .wifi_connected      = false,
        .wifi_bars           = 0,
        .price_history       = s_history_itub4,
        .history_days        = sizeof(s_history_itub4) / sizeof(s_history_itub4[0]),
    },
};

#define STOCK_COUNT ((uint8_t)(sizeof(s_stocks) / sizeof(s_stocks[0])))

static uint8_t s_active = 0;

/* -------------------------------------------------------------------------
 * System & Wi-Fi helpers
 * ------------------------------------------------------------------------- */

/**
 * @brief Initializes the system layer (NVS + default event loop).
 *
 * Kept in the application (not in a component) so that no component owns the
 * shared system services.
 */
static void system_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(esp_event_loop_create_default());
}

/** Connects to Wi-Fi, retrying until success. Shows the "connecting" status
 *  before each attempt and the "error" status after each failure, so the
 *  screen always reflects what the firmware is doing. */
static void connect_wifi(const wifi_conn_config_t *cfg) {
    for (;;) {
        ESP_ERROR_CHECK(display_render_status(STR_WIFI_CONNECTING));
        ESP_LOGI(TAG, "Connecting to Wi-Fi...");
        if (wifi_connect(cfg) == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi connected.");
            return;
        }
        ESP_ERROR_CHECK(display_render_status(STR_WIFI_ERROR));
        ESP_LOGW(TAG, "Wi-Fi connection failed; retrying in %u ms.",
                 (unsigned)APP_RETRY_DELAY_MS);
        vTaskDelay(pdMS_TO_TICKS(APP_RETRY_DELAY_MS));
    }
}

/** Mirrors the radio state (connected flag + signal bars) into every stock
 *  screen and re-renders the active one when the status changed. */
static void refresh_wifi_status(void) {
    bool connected = wifi_is_connected();
    uint8_t bars = (uint8_t)wifi_rssi_to_bars(wifi_get_rssi());

    bool changed = false;
    for (uint8_t i = 0; i < STOCK_COUNT; i++) {
        if (s_stocks[i].wifi_connected != connected ||
            s_stocks[i].wifi_bars != bars) {
            s_stocks[i].wifi_connected = connected;
            s_stocks[i].wifi_bars = bars;
            changed = true;
        }
    }

    if (changed) {
        ESP_ERROR_CHECK(display_render_stock(&s_stocks[s_active], STOCK_COUNT,
                                             s_active));
    }
}

void app_main(void) {
    const sh1107_pins_t pins = {
        .mosi = DISPLAY_PIN_MOSI,
        .clk  = DISPLAY_PIN_CLK,
        .cs   = DISPLAY_PIN_CS,
        .dc   = DISPLAY_PIN_DC,
        .rst  = DISPLAY_PIN_RST,
    };

    system_init();

    ESP_LOGI(TAG, "Initializing display...");
    ESP_ERROR_CHECK(display_init(&pins));

    ESP_LOGI(TAG, "Initializing button...");
    ESP_ERROR_CHECK(button_init(BUTTON_PIN));

    ESP_LOGI(TAG, "Rendering boot screen...");
    ESP_ERROR_CHECK(display_render_boot(DISPLAY_BOOT_MS, APP_DEFAULT_NAME,
                                        APP_HW_MODEL, APP_FW_VERSION,
                                        STR_BOOT_STARTING));

    ESP_LOGI(TAG, "Initializing Wi-Fi...");
    ESP_ERROR_CHECK(wifi_stack_init());

    const wifi_conn_config_t wifi_cfg = {
        .ssid       = APP_WIFI_SSID,
        .password   = APP_WIFI_PASSWORD,
        .timeout_ms = APP_WIFI_TIMEOUT_MS,
        .retries    = APP_WIFI_RETRIES,
    };
    connect_wifi(&wifi_cfg);

    ESP_LOGI(TAG, "Rendering stock screen...");
    refresh_wifi_status();

    /* Steady state: cycle through the actions on button gestures and keep the
     * Wi-Fi status on screen in sync with the radio. The periodic API refresh
     * loop will be added together with the network/API layer. */
    for (;;) {
        button_event_t event;
        if (button_poll(&event)) {
            uint8_t next;
            bool forward;

            if (event == BUTTON_EVENT_NEXT) {
                next = (uint8_t)((s_active + 1) % STOCK_COUNT);
                forward = true;
            } else {
                next = (uint8_t)((s_active + STOCK_COUNT - 1) % STOCK_COUNT);
                forward = false;
            }

            ESP_LOGI(TAG, "Switching action %u -> %u", (unsigned)s_active,
                     (unsigned)next);
            display_render_stock_transition(&s_stocks[s_active], s_active,
                                            &s_stocks[next], next, STOCK_COUNT,
                                            forward);
            s_active = next;
        }

        if (!wifi_is_connected()) {
            ESP_LOGW(TAG, "Wi-Fi lost; reconnecting...");
            connect_wifi(&wifi_cfg);
        }
        refresh_wifi_status();

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
