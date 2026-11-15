/**
 * @file network.c
 * @brief Implementation of the reusable HTTP client module (ESP-IDF).
 *
 * Wraps esp_http_client to expose a small blocking/async HTTP GET API. TLS is
 * provided by the ESP-IDF certificate bundle (esp_crt_bundle).
 */

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"

#include "network.h"

/* Transport buffer size used by the internal esp_http_client. */
#define NETWORK_HTTP_BUFFER_SIZE 512

/* Hard cap on the accumulated response body. The stock payload is tiny (a few
 * hundred bytes); this bound keeps a malformed or hostile response from
 * exhausting the heap on the device. */
#define NETWORK_HTTP_MAX_BODY 16384

/* Stack size for the short-lived task that runs an async HTTP GET. TLS via
 * the certificate bundle needs a few KB; 8 KB is the size used by the
 * ESP-IDF HTTPS example. */
#define NETWORK_HTTP_TASK_STACK_SIZE 8192

/* -------------------------------------------------------------------------
 * Internal helpers (private)
 * ------------------------------------------------------------------------- */

/** Dynamic buffer that accumulates the HTTP response body. */
typedef struct {
    char   *buffer;
    size_t  len;
    size_t  cap;
} http_buffer_t;

/**
 * @brief esp_http_client event handler.
 *
 * Accumulates data chunks (HTTP_EVENT_ON_DATA) into a buffer that grows on
 * demand (incremental realloc).
 */
static esp_err_t http_event_handler(esp_http_client_event_t *evt) {
    http_buffer_t *buf = (http_buffer_t *)evt->user_data;

    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        size_t needed = buf->len + evt->data_len + 1;
        if (needed > NETWORK_HTTP_MAX_BODY) {
            return ESP_ERR_NO_MEM; /* abort the transfer */
        }
        if (needed > buf->cap) {
            size_t new_cap = (buf->cap == 0) ? 256 : buf->cap;
            while (new_cap < needed) {
                new_cap *= 2;
            }
            char *new_buf = realloc(buf->buffer, new_cap);
            if (new_buf == NULL) {
                return ESP_ERR_NO_MEM;
            }
            buf->buffer = new_buf;
            buf->cap = new_cap;
        }
        memcpy(buf->buffer + buf->len, evt->data, evt->data_len);
        buf->len += evt->data_len;
        buf->buffer[buf->len] = '\0';
    }

    return ESP_OK;
}

/* -------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */

esp_err_t network_http_get(const char *url, network_http_response_t *resp,
                           uint16_t timeout_ms) {
    if (url == NULL || resp == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    http_buffer_t buf = {0};

    esp_http_client_config_t cfg = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = (timeout_ms == 0) ? 10000 : timeout_ms,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler     = http_event_handler,
        .user_data         = &buf,
        .buffer_size       = NETWORK_HTTP_BUFFER_SIZE,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK) {
        resp->status_code = esp_http_client_get_status_code(client);
        resp->body        = buf.buffer;
        resp->body_len    = buf.len;
    } else {
        free(buf.buffer);
    }

    esp_http_client_cleanup(client);
    return err;
}

/* -------------------------------------------------------------------------
 * Async HTTP GET (private helper)
 * ------------------------------------------------------------------------- */

typedef struct {
    char                   *url;
    network_http_done_cb_t  cb;
    void                   *user_ctx;
    uint16_t                timeout_ms;
} http_async_req_t;

static void http_async_task(void *arg) {
    http_async_req_t *req = (http_async_req_t *)arg;

    network_http_response_t resp = {0};
    esp_err_t err = network_http_get(req->url, &resp, req->timeout_ms);

    if (req->cb != NULL) {
        req->cb(&resp, err, req->user_ctx);
    }

    network_http_response_free(&resp);
    free(req->url);
    free(req);
    vTaskDelete(NULL);
}

esp_err_t network_http_get_async(const char *url, network_http_done_cb_t cb,
                                 void *user_ctx, uint16_t timeout_ms) {
    if (url == NULL || cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    http_async_req_t *req = calloc(1, sizeof(*req));
    if (req == NULL) {
        return ESP_ERR_NO_MEM;
    }
    req->url = strdup(url);
    if (req->url == NULL) {
        free(req);
        return ESP_ERR_NO_MEM;
    }
    req->cb = cb;
    req->user_ctx = user_ctx;
    req->timeout_ms = timeout_ms;

    BaseType_t ret = xTaskCreate(http_async_task, "http_get",
                                 NETWORK_HTTP_TASK_STACK_SIZE, req, 5, NULL);
    if (ret != pdPASS) {
        free(req->url);
        free(req);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void network_http_response_free(network_http_response_t *resp) {
    if (resp == NULL) {
        return;
    }
    free(resp->body);
    resp->body        = NULL;
    resp->body_len    = 0;
    resp->status_code = 0;
}
