/**
 * @file network.h
 * @brief Public API of the reusable HTTP client module (ESP-IDF).
 *
 * Thin, self-contained wrapper over esp_http_client that performs HTTP GET
 * requests (HTTP or HTTPS via the ESP-IDF certificate bundle) and returns the
 * status code and body. Supports both blocking and background (async)
 * execution.
 *
 * The module does not own the network connection: the caller is responsible
 * for bringing up the link (e.g. via the `wifi` component) before issuing a
 * request.
 *
 * The URL is passed in full, including any query string (e.g.
 * "https://host/api/quote?symbol=PETR4"); the caller builds it (snprintf is
 * fine for simple alphanumeric parameters). No URL encoding is performed.
 *
 * The `extern "C"` block allows the component to be consumed from both C and
 * C++ code.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief HTTP GET response.
 */
typedef struct {
    int    status_code;      /**< HTTP status code (e.g. 200).          */
    char  *body;             /**< Response body (allocated buffer).     */
    size_t body_len;         /**< Body size in bytes.                   */
} network_http_response_t;

/**
 * @brief Application callback for async HTTP GET completion.
 *
 * The response is valid only during the callback; its body is freed right
 * after the callback returns.
 *
 * @param resp     Response (status code + body). On error the fields are 0.
 * @param err      ESP_OK on success, otherwise the failure reason.
 * @param user_ctx Opaque context passed to network_http_get_async().
 */
typedef void (*network_http_done_cb_t)(const network_http_response_t *resp,
                                       esp_err_t err, void *user_ctx);

/**
 * @brief Performs a blocking HTTP GET and returns status + body.
 *
 * The body is dynamically allocated and must be released with
 * network_http_response_free().
 *
 * @param url        Full URL, including any query string (http/https).
 * @param resp       Response pointer (must be zero-initialized).
 * @param timeout_ms Request timeout (0 = 10000 ms).
 * @return ESP_OK on success.
 */
esp_err_t network_http_get(const char *url, network_http_response_t *resp,
                           uint16_t timeout_ms);

/**
 * @brief Performs an HTTP GET in the background and delivers the result via
 *        `cb`.
 *
 * A short-lived task runs the request and calls `cb` on completion. The
 * response pointer passed to `cb` is valid only during the callback.
 *
 * @param url        Full URL, including any query string (http/https).
 * @param cb         Completion callback (must not be NULL).
 * @param user_ctx   Opaque context forwarded to the callback.
 * @param timeout_ms Request timeout (0 = 10000 ms).
 * @return ESP_OK on success, otherwise an error code.
 */
esp_err_t network_http_get_async(const char *url, network_http_done_cb_t cb,
                                 void *user_ctx, uint16_t timeout_ms);

/**
 * @brief Releases the memory allocated by network_http_get().
 *
 * Safe to call on a zero-initialized or already-freed response.
 */
void network_http_response_free(network_http_response_t *resp);

#ifdef __cplusplus
}
#endif
