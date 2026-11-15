/**
 * @file wifi.h
 * @brief Public API of the reusable Wi-Fi STA module (ESP-IDF).
 *
 * Self-contained C component that isolates all the ESP-IDF Wi-Fi complexity
 * (netif, Wi-Fi driver and event handling) behind a small, high-level API:
 *   - initialize / deinitialize the Wi-Fi stack (STA only),
 *   - connect / disconnect from a network (blocking or async),
 *   - query connection state, RSSI and IP address.
 *
 * The component is single-instance (one radio, one STA interface). Connection
 * events are delivered through a typed callback. There is deliberately no
 * automatic reconnection: the application drives retries via wifi_connect().
 *
 * System-level initialization (NVS + default event loop) is owned by the
 * caller and must be done before wifi_stack_init().
 *
 * The `extern "C"` block allows the component to be consumed from both C and
 * C++ code.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Wi-Fi STA connection configuration.
 */
typedef struct {
    const char *ssid;        /**< Network SSID (1..32 bytes).            */
    const char *password;    /**< Password (NULL for an open network).   */
    uint16_t    timeout_ms;  /**< IP acquisition timeout (0 = 15000 ms). */
    uint8_t     retries;     /**< Connection attempts (0 = 1).           */
} wifi_conn_config_t;

/**
 * @brief Connection events delivered to the application callback.
 */
typedef enum {
    WIFI_CONN_EVENT_CONNECTED,    /**< An IP address was obtained.        */
    WIFI_CONN_EVENT_DISCONNECTED, /**< The Wi-Fi link was lost.           */
} wifi_conn_event_t;

/**
 * @brief Application callback for connection events.
 *
 * @param event    The event that occurred.
 * @param user_ctx Opaque context passed to wifi_register_event_handler().
 */
typedef void (*wifi_conn_event_cb_t)(wifi_conn_event_t event, void *user_ctx);

/**
 * @brief Initializes the Wi-Fi stack (idempotent).
 *
 * Prerequisite: NVS and the default event loop must already be initialized by
 * the system layer (e.g. a `system_init()` in the application). Performs:
 * esp_netif_init, STA interface creation, esp_wifi_init and esp_wifi_start.
 *
 * @return ESP_OK on success.
 */
esp_err_t wifi_stack_init(void);

/**
 * @brief Deinitializes the Wi-Fi stack (idempotent).
 *
 * Stops Wi-Fi, unregisters event handlers, destroys the STA interface and
 * releases the internal semaphore. NVS and the default event loop are NOT
 * released here — they are owned by the system layer.
 *
 * @return ESP_OK on success.
 */
esp_err_t wifi_stack_deinit(void);

/**
 * @brief Registers the application callback for connection events.
 *
 * Only one callback is supported; registering again replaces the previous
 * one. Pass `cb = NULL` to unregister.
 *
 * @param cb       Callback (NULL to unregister).
 * @param user_ctx Opaque context forwarded to the callback.
 * @return ESP_OK.
 */
esp_err_t wifi_register_event_handler(wifi_conn_event_cb_t cb, void *user_ctx);

/**
 * @brief Connects to a Wi-Fi network and blocks until an IP is obtained.
 *
 * @param cfg Configuration (SSID/password/timeout/retries). Must not be NULL.
 * @return ESP_OK on success, otherwise an error code (e.g. ESP_ERR_TIMEOUT if
 *         no IP was obtained within the configured attempts).
 */
esp_err_t wifi_connect(const wifi_conn_config_t *cfg);

/**
 * @brief Connects to a Wi-Fi network without blocking.
 *
 * The result is delivered through the callback registered with
 * wifi_register_event_handler() (WIFI_CONN_EVENT_CONNECTED / DISCONNECTED).
 * `timeout_ms` and `retries` are ignored in async mode.
 *
 * @param cfg Configuration (SSID/password). Must not be NULL.
 * @return ESP_OK on success, otherwise an error code.
 */
esp_err_t wifi_connect_async(const wifi_conn_config_t *cfg);

/**
 * @brief Disconnects from the current Wi-Fi network.
 *
 * @return ESP_OK on success.
 */
esp_err_t wifi_disconnect(void);

/**
 * @brief Returns whether there is an active Wi-Fi connection (IP obtained).
 */
bool wifi_is_connected(void);

/**
 * @brief Returns the RSSI of the connected AP in dBm.
 *
 * @return RSSI in dBm (a negative value), or `0` when not connected or the AP
 *         information cannot be read. `0` is used as the "no signal" sentinel.
 */
int wifi_get_rssi(void);

/**
 * @brief Converts an RSSI value into a signal-strength level of 0..4 bars.
 *
 * The level is smoothed with a small hysteresis so that a signal hovering near
 * a threshold does not make the bars flap: it only changes once the RSSI has
 * moved a few dBm past the relevant threshold. When there is no signal the
 * state is reset, so the next reading is adopted immediately.
 *
 * @param rssi RSSI in dBm, as returned by wifi_get_rssi() (`0` = no signal).
 * @return Number of bars (0 = disconnected, 4 = excellent).
 */
int wifi_rssi_to_bars(int rssi);

/**
 * @brief Copies the current IPv4 address into `buf` (e.g. "192.168.0.79").
 *
 * @param buf Destination buffer (must not be NULL).
 * @param len Destination buffer size in bytes.
 * @return ESP_OK on success, ESP_ERR_INVALID_STATE if no IP is available.
 */
esp_err_t wifi_get_ip_str(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
