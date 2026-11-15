/**
 * @file wifi.c
 * @brief Implementation of the reusable Wi-Fi STA module (ESP-IDF).
 *
 * All the ESP-IDF complexity (netif, wifi driver, event handling) is isolated
 * here. Consumers only see the API from wifi.h. System-level initialization
 * (NVS + default event loop) is intentionally left to the caller.
 */

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_wifi.h"

#include "wifi.h"

#define TAG "WIFI"

/* Field limits of the ESP-IDF STA configuration structure. */
#define WIFI_SSID_MAX_LEN     32
#define WIFI_PASSWORD_MAX_LEN 63

/* Signal-bars hysteresis (dBm): the level only changes once the RSSI has moved
 * this far past a threshold, so a hovering signal doesn't make the bars flap. */
#define WIFI_RSSI_HYSTERESIS_DBM 3

/* -------------------------------------------------------------------------
 * Internal state (private)
 * ------------------------------------------------------------------------- */
static esp_netif_t        *s_sta_netif = NULL;
static SemaphoreHandle_t   s_got_ip_sem = NULL;
static wifi_conn_event_cb_t s_event_cb = NULL;
static void               *s_event_ctx = NULL;
static bool                s_connected = false;
static bool                s_initialized = false;

/* -------------------------------------------------------------------------
 * Internal handlers (private)
 * ------------------------------------------------------------------------- */

/**
 * @brief Handles Wi-Fi and IP events.
 *
 * - WIFI_EVENT_STA_DISCONNECTED -> marks the connection as down and notifies
 *                                  the application (no auto-reconnect; the app
 *                                  drives reconnection via wifi_connect()).
 * - IP_EVENT_STA_GOT_IP         -> signals the "IP obtained" semaphore.
 *
 * Connection events are forwarded to the application callback (if any).
 */
static void wifi_event_handler(
    void *arg, esp_event_base_t base,
    int32_t id, void *data
) {
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        if (s_event_cb != NULL) {
            s_event_cb(WIFI_CONN_EVENT_DISCONNECTED, s_event_ctx);
        }
        ESP_LOGW(TAG, "Wi-Fi disconnected.");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *evt = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "IP address obtained: " IPSTR, IP2STR(&evt->ip_info.ip));
        s_connected = true;
        if (s_event_cb != NULL) {
            s_event_cb(WIFI_CONN_EVENT_CONNECTED, s_event_ctx);
        }
        if (s_got_ip_sem != NULL) {
            xSemaphoreGive(s_got_ip_sem);
        }
    }
}

/**
 * @brief Validates and applies the SSID/password from `cfg` to the STA
 *        interface.
 *
 * The SSID/password lengths are validated up front so that invalid input is
 * rejected with ESP_ERR_INVALID_ARG instead of being silently truncated by
 * strlcpy().
 */
static esp_err_t apply_wifi_config(const wifi_conn_config_t *cfg) {
    if (cfg->ssid == NULL || cfg->ssid[0] == '\0') {
        ESP_LOGE(TAG, "SSID is empty");
        return ESP_ERR_INVALID_ARG;
    }
    if (strlen(cfg->ssid) > WIFI_SSID_MAX_LEN) {
        ESP_LOGE(TAG, "SSID longer than %d bytes", WIFI_SSID_MAX_LEN);
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->password != NULL && strlen(cfg->password) > WIFI_PASSWORD_MAX_LEN) {
        ESP_LOGE(TAG, "Password longer than %d bytes", WIFI_PASSWORD_MAX_LEN);
        return ESP_ERR_INVALID_ARG;
    }

    /* Bring the STA to an idle state first: esp_wifi_set_config() fails with
     * "sta is connecting" while a connection attempt is in progress. */
    (void)esp_wifi_disconnect();

    wifi_config_t wifi_cfg = {0};
    strlcpy((char *)wifi_cfg.sta.ssid, cfg->ssid, sizeof(wifi_cfg.sta.ssid));
    if (cfg->password != NULL) {
        strlcpy((char *)wifi_cfg.sta.password, cfg->password,
                sizeof(wifi_cfg.sta.password));
    }
    return esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
}

/* -------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */

esp_err_t wifi_stack_init(void) {
    if (s_initialized) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "esp_netif_init failed");

    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif == NULL) {
        return ESP_ERR_NO_MEM;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "esp_wifi_init failed");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   &wifi_event_handler, NULL),
                        TAG, "register wifi event handler failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   &wifi_event_handler, NULL),
                        TAG, "register ip event handler failed");

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG,
                        "esp_wifi_set_mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "esp_wifi_start failed");

    s_initialized = true;
    return ESP_OK;
}

esp_err_t wifi_stack_deinit(void) {
    if (!s_initialized) {
        return ESP_OK;
    }

    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                 &wifi_event_handler);
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                 &wifi_event_handler);

    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();

    if (s_sta_netif != NULL) {
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = NULL;
    }
    if (s_got_ip_sem != NULL) {
        vSemaphoreDelete(s_got_ip_sem);
        s_got_ip_sem = NULL;
    }

    s_event_cb = NULL;
    s_event_ctx = NULL;
    s_connected = false;
    s_initialized = false;
    return ESP_OK;
}

esp_err_t wifi_register_event_handler(wifi_conn_event_cb_t cb, void *user_ctx) {
    s_event_cb = cb;
    s_event_ctx = user_ctx;
    return ESP_OK;
}

esp_err_t wifi_connect(const wifi_conn_config_t *cfg) {
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = apply_wifi_config(cfg);
    if (err != ESP_OK) {
        return err;
    }

    if (s_got_ip_sem == NULL) {
        s_got_ip_sem = xSemaphoreCreateBinary();
        if (s_got_ip_sem == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    /* Discard any pending signal from previous connections. */
    xSemaphoreTake(s_got_ip_sem, 0);

    uint8_t attempts = (cfg->retries == 0) ? 1 : cfg->retries;
    TickType_t timeout =
        pdMS_TO_TICKS((cfg->timeout_ms == 0) ? 15000 : cfg->timeout_ms);

    for (uint8_t i = 0; i < attempts; i++) {
        ESP_LOGI(TAG, "Connecting to '%s' (attempt %u/%u)...",
                 cfg->ssid, (unsigned)(i + 1), (unsigned)attempts);

        esp_err_t ret = esp_wifi_connect();
        if (ret != ESP_OK && ret != ESP_ERR_WIFI_CONN) {
            ESP_LOGE(TAG, "esp_wifi_connect() failed: %s",
                     esp_err_to_name(ret));
            return ret;
        }

        if (xSemaphoreTake(s_got_ip_sem, timeout) == pdTRUE) {
            ESP_LOGI(TAG, "Connected successfully.");
            return ESP_OK;
        }
        ESP_LOGW(TAG, "Timed out waiting for IP (attempt %u/%u).",
                 (unsigned)(i + 1), (unsigned)attempts);
    }

    return ESP_ERR_TIMEOUT;
}

esp_err_t wifi_connect_async(const wifi_conn_config_t *cfg) {
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = apply_wifi_config(cfg);
    if (err != ESP_OK) {
        return err;
    }

    esp_err_t ret = esp_wifi_connect();
    if (ret != ESP_OK && ret != ESP_ERR_WIFI_CONN) {
        ESP_LOGE(TAG, "esp_wifi_connect() failed: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

esp_err_t wifi_disconnect(void) {
    s_connected = false;
    return esp_wifi_disconnect();
}

bool wifi_is_connected(void) {
    return s_connected;
}

int wifi_get_rssi(void) {
    if (!s_connected) {
        return 0;
    }
    wifi_ap_record_t ap_info;
    if (esp_wifi_sta_get_ap_info(&ap_info) != ESP_OK) {
        return 0;
    }
    return ap_info.rssi;
}

/* RSSI (dBm) at or above which each bar level is granted. Index 1..4 map to
 * 1..4 bars; level 0 is anything weaker than the index-1 threshold. */
static const int s_bar_threshold[5] = { 0, -80, -70, -60, -50 };

/* Last adopted level (-1 = no valid reading yet). */
static int s_prev_bars = -1;

int wifi_rssi_to_bars(int rssi) {
    /* 0 is the "no signal" sentinel returned by wifi_get_rssi(): reset so the
     * next valid reading is adopted directly (no hysteresis to latch onto). */
    if (rssi == 0) {
        s_prev_bars = -1;
        return 0;
    }

    int raw;
    if (rssi >= -50) {
        raw = 4;
    } else if (rssi >= -60) {
        raw = 3;
    } else if (rssi >= -70) {
        raw = 2;
    } else if (rssi >= -80) {
        raw = 1;
    } else {
        raw = 0;
    }

    if (s_prev_bars < 0) {
        s_prev_bars = raw; /* first reading: adopt directly */
    } else if (raw > s_prev_bars &&
               rssi >= s_bar_threshold[raw] + WIFI_RSSI_HYSTERESIS_DBM) {
        s_prev_bars = raw; /* improved past the threshold by the margin */
    } else if (raw < s_prev_bars &&
               rssi < s_bar_threshold[s_prev_bars] - WIFI_RSSI_HYSTERESIS_DBM) {
        s_prev_bars = raw; /* degraded past the threshold by the margin */
    }

    return s_prev_bars;
}

esp_err_t wifi_get_ip_str(char *buf, size_t len) {
    if (buf == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_sta_netif == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_netif_ip_info_t ip_info;
    esp_err_t err = esp_netif_get_ip_info(s_sta_netif, &ip_info);
    if (err != ESP_OK) {
        return err;
    }
    snprintf(buf, len, IPSTR, IP2STR(&ip_info.ip));
    return ESP_OK;
}
