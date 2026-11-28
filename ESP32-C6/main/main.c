/**
 * @file main.c
 * @brief P.007 (GSAS-LABS) — application entry point.
 *
 * Boot flow:
 *   - initialize the system layer (NVS + default event loop),
 *   - initialize the display and the action button,
 *   - show the boot screen,
 *   - connect to Wi-Fi (retrying until success),
 *   - fetch the stock data from the local API (retrying until success),
 *   - render the first stock screen,
 *   - cycle through the actions on button gestures, refreshing the data on the
 *     configured interval and reconnecting when the Wi-Fi link is lost.
 *
 * The HTTP fetch runs asynchronously on a background task: the main loop never
 * blocks on the network, so the button stays responsive while data is being
 * fetched.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "cJSON.h"

#include "display.h"
#include "button.h"
#include "wifi.h"
#include "network.h"

#include "app_config.h"
#include "app_strings.h"

static const char *TAG = "MAIN";

/* Refresh interval (ms) and first-fetch retry delay. */
#define REFRESH_MS     ((uint32_t)APP_UPDATE_INTERVAL_MIN * 60u * 1000u)
#define FETCH_RETRY_MS APP_RETRY_DELAY_MS

/* How often the Wi-Fi signal bars are re-read and redrawn (ms). */
#define WIFI_REFRESH_MS 1500

/* Maximum string lengths (excluding the NUL terminator) for the owned stock
 * buffers. These are lengths, not counts: APP_STOCK_MAX (app_config.h) is the
 * number of tickers and sizes the arrays instead. */
#define STOCK_SYMBOL_LEN   8
#define STOCK_VALUE_LEN    16
#define STOCK_CURRENCY_LEN 8

/* One stock's owned data, filled from the API and rendered through the
 * `display_stock_data_t` view below. */
typedef struct {
    char   symbol[STOCK_SYMBOL_LEN + 1];
    char   price[STOCK_VALUE_LEN + 1];
    char   currency[STOCK_CURRENCY_LEN + 1];
    char   change_pct[STOCK_VALUE_LEN + 1];
    char   day_high[STOCK_VALUE_LEN + 1];
    char   day_low[STOCK_VALUE_LEN + 1];
    int    price_history[APP_HISTORY_DAYS];
    uint8_t history_days;
} stock_t;

/* What the display is currently showing. Kept so the stock screen is not
 * re-rendered (and a status screen clobbered) while a status is on screen. */
typedef enum {
    SCREEN_BOOT,
    SCREEN_STATUS,
    SCREEN_STOCK,
} screen_t;

/* Live dataset (rendered) + the view the display component reads. */
static stock_t              s_live[APP_STOCK_MAX];
static display_stock_data_t s_stocks[APP_STOCK_MAX];
static uint8_t              s_stock_count = 0;
static uint8_t              s_active = 0;

/* Pending dataset: written by the HTTP callback, applied by the main loop.
 * The double buffer keeps the callback from racing a concurrent render. */
static stock_t s_pending[APP_STOCK_MAX];
static uint8_t s_pending_count = 0;
static bool    s_fetch_ok = false;

/* Async fetch synchronization. The callback writes its result and then gives
 * the semaphore; the main loop takes it before reading that result. */
static SemaphoreHandle_t s_fetch_done = NULL;
static bool              s_fetch_in_flight = false;
static bool              s_discard_result = false;
static TickType_t        s_next_fetch_at = 0;

/* When the Wi-Fi signal bars were last refreshed (polled at 1 Hz, not every
 * loop tick, to avoid hammering the Wi-Fi driver and the SPI bus). */
static TickType_t s_last_wifi_refresh = 0;

/* Current screen (see screen_t). */
static screen_t s_screen = SCREEN_BOOT;

/* -------------------------------------------------------------------------
 * System & screen helpers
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

/** Renders the active stock screen and marks the screen state. */
static void render_stock(void) {
    ESP_ERROR_CHECK(display_render_stock(&s_stocks[s_active], s_stock_count,
                                         s_active));
    s_screen = SCREEN_STOCK;
}

/** Renders a status screen and marks the screen state. */
static void show_status(const char *message) {
    ESP_ERROR_CHECK(display_render_status(message));
    s_screen = SCREEN_STATUS;
}

/** Connects to Wi-Fi, retrying until success. Shows the "connecting" status
 *  before each attempt and the "error" status after each failure, so the
 *  screen always reflects what the firmware is doing. */
static void connect_wifi(const wifi_conn_config_t *cfg) {
    for (;;) {
        show_status(STR_WIFI_CONNECTING);
        ESP_LOGI(TAG, "Connecting to Wi-Fi...");
        if (wifi_connect(cfg) == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi connected.");
            return;
        }
        show_status(STR_WIFI_ERROR);
        ESP_LOGW(TAG, "Wi-Fi connection failed; retrying in %u ms.",
                 (unsigned)APP_RETRY_DELAY_MS);
        vTaskDelay(pdMS_TO_TICKS(APP_RETRY_DELAY_MS));
    }
}

/* -------------------------------------------------------------------------
 * Stock data (fetch + parse + apply)
 * ------------------------------------------------------------------------- */

/** Points every display view at its owned live buffer. Called once at boot. */
static void stocks_init_views(void) {
    for (uint8_t i = 0; i < APP_STOCK_MAX; i++) {
        s_stocks[i].symbol              = s_live[i].symbol;
        s_stocks[i].price               = s_live[i].price;
        s_stocks[i].currency            = s_live[i].currency;
        s_stocks[i].change_pct          = s_live[i].change_pct;
        s_stocks[i].day_high            = s_live[i].day_high;
        s_stocks[i].day_low             = s_live[i].day_low;
        s_stocks[i].update_interval_min = APP_UPDATE_INTERVAL_MIN;
        s_stocks[i].last_update_ok      = false;
        s_stocks[i].wifi_connected      = false;
        s_stocks[i].wifi_bars           = 0;
        s_stocks[i].price_history       = s_live[i].price_history;
        s_stocks[i].history_days        = 0;
    }
}

/** Builds the GET URL, e.g.
 *  "http://192.168.1.100:8000/stocks/free?symbols=PETR4,VALE3,ITUB4&days=7". */
static void stocks_build_url(char *buf, size_t len) {
    snprintf(buf, len, "%s%s?symbols=%s&days=%u",
             APP_API_BASE_URL, APP_API_STOCKS_PATH, APP_STOCK_SYMBOLS,
             (unsigned)APP_HISTORY_DAYS);
}

/** Copies a JSON string field into `dst`. Returns true only when the field is
 *  present and is a string. */
static bool json_string_field(const cJSON *obj, const char *key,
                              char *dst, size_t dst_len) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsString(item) || item->valuestring == NULL) {
        return false;
    }
    strlcpy(dst, item->valuestring, dst_len);
    return true;
}

/** Parses one stock object into `out`. Returns true when every field is valid
 *  (the price history may be shorter than APP_HISTORY_DAYS). */
static bool parse_stock(const cJSON *item, stock_t *out) {
    if (!cJSON_IsObject(item)) {
        return false;
    }

    bool ok =
        json_string_field(item, "symbol", out->symbol, sizeof(out->symbol)) &&
        json_string_field(item, "price", out->price, sizeof(out->price)) &&
        json_string_field(item, "currency", out->currency,
                          sizeof(out->currency)) &&
        json_string_field(item, "change_pct", out->change_pct,
                          sizeof(out->change_pct)) &&
        json_string_field(item, "day_high", out->day_high,
                          sizeof(out->day_high)) &&
        json_string_field(item, "day_low", out->day_low,
                          sizeof(out->day_low));
    if (!ok) {
        return false;
    }

    const cJSON *history =
        cJSON_GetObjectItemCaseSensitive(item, "price_history");
    if (!cJSON_IsArray(history)) {
        return false;
    }
    int n = cJSON_GetArraySize(history);
    if (n > APP_HISTORY_DAYS) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        const cJSON *value = cJSON_GetArrayItem(history, i);
        if (!cJSON_IsNumber(value)) {
            return false;
        }
        out->price_history[i] = value->valueint;
    }
    out->history_days = (uint8_t)n;
    return true;
}

/** Parses the JSON array response into `out`. Returns true (and sets *count)
 *  when the whole array is well-formed. */
static bool parse_response(const char *body, stock_t *out, uint8_t *count) {
    cJSON *root = cJSON_Parse(body ? body : "");
    if (root == NULL) {
        return false;
    }

    bool ok = false;
    if (cJSON_IsArray(root)) {
        int n = cJSON_GetArraySize(root);
        if (n <= 0) {
            ESP_LOGW(TAG, "Empty stock list in response.");
        } else if (n > APP_STOCK_MAX) {
            ESP_LOGW(TAG, "Response has %d stocks but APP_STOCK_MAX is %d.",
                     n, APP_STOCK_MAX);
        } else {
            bool all = true;
            for (int i = 0; i < n; i++) {
                if (!parse_stock(cJSON_GetArrayItem(root, i), &out[i])) {
                    all = false;
                    break;
                }
            }
            if (all) {
                *count = (uint8_t)n;
                ok = true;
            }
        }
    }

    cJSON_Delete(root);
    return ok;
}

/** Copies the pending dataset into the live buffers and refreshes the view. */
static void stocks_apply_pending(void) {
    for (uint8_t i = 0; i < s_pending_count; i++) {
        s_live[i] = s_pending[i]; /* struct copy of the owned buffers */
        s_stocks[i].history_days = s_live[i].history_days;
        s_stocks[i].last_update_ok = true;
    }
    s_stock_count = s_pending_count;
    /* The list can shrink between refreshes (e.g. a ticker disappears from the
     * API response). Re-clamp the active index so the next render never passes
     * an out-of-range index to display_render_stock(). */
    if (s_active >= s_stock_count) {
        s_active = 0;
    }
}

/** Marks every live stock as stale (the last refresh failed). */
static void stocks_mark_stale(void) {
    for (uint8_t i = 0; i < s_stock_count; i++) {
        s_stocks[i].last_update_ok = false;
    }
}

/* -------------------------------------------------------------------------
 * Async fetch
 * ------------------------------------------------------------------------- */

/** HTTP completion callback (runs on the short-lived HTTP task). Parses the
 *  response into the pending buffers and signals the main loop. The response
 *  body is only valid during this call. */
static void on_fetch_done(const network_http_response_t *resp, esp_err_t err,
                          void *user_ctx) {
    (void)user_ctx;

    s_fetch_ok = (err == ESP_OK && resp->status_code == 200 &&
                  parse_response(resp->body, s_pending, &s_pending_count));
    xSemaphoreGive(s_fetch_done);
}

/** Fires one background stock fetch. Returns ESP_OK when the request started
 *  (the result arrives via on_fetch_done). */
static esp_err_t stocks_request_async(void) {
    char url[256];

    stocks_build_url(url, sizeof(url));
    esp_err_t err =
        network_http_get_async(url, on_fetch_done, NULL, APP_HTTP_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start fetch: %s", esp_err_to_name(err));
        return err;
    }
    s_fetch_in_flight = true;
    return ESP_OK;
}

/** Mirrors the radio state (connected flag + signal bars) into every live
 *  stock and re-renders the active screen when it changed — but only while the
 *  stock screen is actually visible (a status screen is left untouched). */
static void refresh_wifi_status(void) {
    bool connected = wifi_is_connected();
    uint8_t bars = (uint8_t)wifi_rssi_to_bars(wifi_get_rssi());

    bool changed = false;
    for (uint8_t i = 0; i < s_stock_count; i++) {
        if (s_stocks[i].wifi_connected != connected ||
            s_stocks[i].wifi_bars != bars) {
            s_stocks[i].wifi_connected = connected;
            s_stocks[i].wifi_bars = bars;
            changed = true;
        }
    }

    if (changed && s_screen == SCREEN_STOCK) {
        render_stock();
    }
}

/* -------------------------------------------------------------------------
 * Entry point
 * ------------------------------------------------------------------------- */

void app_main(void) {
    const sh1107_config_t config = {
        .mosi     = DISPLAY_PIN_MOSI,
        .clk      = DISPLAY_PIN_CLK,
        .cs       = DISPLAY_PIN_CS,
        .dc       = DISPLAY_PIN_DC,
        .rst      = DISPLAY_PIN_RST,
        .contrast = DISPLAY_CONTRAST,
    };

    system_init();

    ESP_LOGI(TAG, "Initializing display...");
    ESP_ERROR_CHECK(display_init(&config));

    ESP_LOGI(TAG, "Initializing button...");
    ESP_ERROR_CHECK(button_init(BUTTON_NEXT_PIN, BUTTON_PREV_PIN));

    ESP_LOGI(TAG, "Rendering boot screen...");
    ESP_ERROR_CHECK(display_render_boot(DISPLAY_BOOT_MS, APP_DEFAULT_NAME,
                                        APP_HW_MODEL, APP_FW_VERSION,
                                        STR_BOOT_STARTING));
    s_screen = SCREEN_BOOT;

    ESP_LOGI(TAG, "Initializing Wi-Fi...");
    ESP_ERROR_CHECK(wifi_stack_init());

    const wifi_conn_config_t wifi_cfg = {
        .ssid       = APP_WIFI_SSID,
        .password   = APP_WIFI_PASSWORD,
        .timeout_ms = APP_WIFI_TIMEOUT_MS,
        .retries    = APP_WIFI_RETRIES,
    };
    connect_wifi(&wifi_cfg);

    stocks_init_views();
    s_fetch_done = xSemaphoreCreateBinary();
    if (s_fetch_done == NULL) {
        ESP_LOGE(TAG, "Failed to create fetch semaphore");
        abort();
    }

    /* Fire the first fetch immediately. */
    s_next_fetch_at = xTaskGetTickCount();

    /* Main loop: poll the button, consume async fetch results, keep the Wi-Fi
     * link alive and refresh the data on the configured interval. The loop
     * never blocks on the network (the fetch runs on a background task). */
    for (;;) {
        TickType_t now = xTaskGetTickCount();

        /* 1. Consume a finished fetch (non-blocking). */
        if (s_fetch_in_flight && xSemaphoreTake(s_fetch_done, 0) == pdTRUE) {
            s_fetch_in_flight = false;
            if (s_discard_result) {
                /* Stale result from before a reconnect: ignore it. */
                s_discard_result = false;
            } else if (s_fetch_ok) {
                stocks_apply_pending();
                ESP_LOGI(TAG, "Fetched %u stocks.", (unsigned)s_stock_count);
                render_stock();
                s_next_fetch_at = now + pdMS_TO_TICKS(REFRESH_MS);
            } else if (s_stock_count > 0) {
                ESP_LOGW(TAG, "Refresh failed; keeping last data.");
                stocks_mark_stale();
                render_stock();
                s_next_fetch_at = now + pdMS_TO_TICKS(REFRESH_MS);
            } else {
                ESP_LOGW(TAG, "First fetch failed; retrying in %u ms.",
                         (unsigned)FETCH_RETRY_MS);
                show_status(STR_SERVER_ERROR);
                s_next_fetch_at = now + pdMS_TO_TICKS(FETCH_RETRY_MS);
            }
        }

        /* 2. Button navigation (only while the stock screen is visible). */
        button_event_t event;
        if (button_poll(&event) &&
            s_screen == SCREEN_STOCK && s_stock_count > 1) {
            uint8_t next;
            bool forward;

            if (event == BUTTON_EVENT_NEXT) {
                next = (uint8_t)((s_active + 1) % s_stock_count);
                forward = true;
            } else {
                next = (uint8_t)((s_active + s_stock_count - 1) % s_stock_count);
                forward = false;
            }

            ESP_LOGI(TAG, "Switching action %u -> %u", (unsigned)s_active,
                     (unsigned)next);
            display_render_stock_transition(&s_stocks[s_active], s_active,
                                            &s_stocks[next], next,
                                            s_stock_count, forward);
            s_active = next;
        }

        /* 3. Wi-Fi lost -> reconnect (blocking) and force a fresh fetch. */
        if (!wifi_is_connected()) {
            ESP_LOGW(TAG, "Wi-Fi lost; reconnecting...");
            connect_wifi(&wifi_cfg);
            if (s_fetch_in_flight) {
                s_discard_result = true; /* drop the stale in-flight result */
            }
            s_next_fetch_at = xTaskGetTickCount();
        }

        /* 4. Fire a fetch when due and no request is in flight. The signed
         * cast makes the deadline check safe across the FreeRTOS tick
         * wraparound (valid while the deadline stays within 2^31 ticks). */
        if (!s_fetch_in_flight && (int32_t)(now - s_next_fetch_at) >= 0) {
            if (stocks_request_async() != ESP_OK) {
                s_next_fetch_at = now + pdMS_TO_TICKS(FETCH_RETRY_MS);
            }
        }

        /* 5. Keep the signal bars in sync with the radio. */
        if (now - s_last_wifi_refresh >= pdMS_TO_TICKS(WIFI_REFRESH_MS)) {
            s_last_wifi_refresh = now;
            refresh_wifi_status();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
