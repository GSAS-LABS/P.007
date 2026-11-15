/**
 * @file display.h
 * @brief Public API of the application display layer (P.007).
 *
 * Thin UI layer on top of the reusable `sh1107` driver. It knows nothing about
 * SPI or the panel: it only composes screens (boot + stock ticker) by calling
 * the sh1107_* drawing primitives and pushing the framebuffer.
 *
 * Consumers only need to:
 *   - call display_init() once with the pin mapping,
 *   - call display_render_boot() / display_render_stock() to update the screen,
 *   - call display_clear() to blank it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sh1107.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Mutable data rendered by the stock ticker screen.
 *
 * Values are rendered as-is (strings are not validated). `price_history`
 * holds one closing price per day, oldest first; `history_days` is its length
 * in days.
 */
typedef struct {
    const char *symbol;              /**< Ticker, e.g. "PETR4".          */
    const char *price;               /**< Current price, e.g. "34,56".   */
    const char *currency;            /**< Currency code, e.g. "BRL".     */
    const char *change_pct;          /**< Day change, e.g. "+1,24%".     */
    const char *day_high;            /**< Day high, e.g. "35,10".        */
    const char *day_low;             /**< Day low, e.g. "33,90".         */
    uint16_t    update_interval_min; /**< Refresh interval in minutes.   */
    bool        last_update_ok;      /**< true = draw a check mark.      */
    bool        wifi_connected;      /**< true = draw signal bars.       */
    uint8_t     wifi_bars;           /**< Signal strength, 0..4 (filled bars). */
    const int  *price_history;       /**< One closing price per day.     */
    uint8_t     history_days;        /**< Days in `price_history`.       */
} display_stock_data_t;

/**
 * @brief Initializes the underlying SH1107 driver (idempotent).
 *
 * @param pins Pin mapping (must not be NULL).
 * @return ESP_OK on success.
 */
esp_err_t display_init(const sh1107_pins_t *pins);

/**
 * @brief Clears the screen (all pixels off).
 */
esp_err_t display_clear(void);

/**
 * @brief Renders the boot screen (brand logo + name, model/version and a hint
 *        line) and keeps it on screen for `hold_ms`.
 *
 * @param hold_ms How long the screen stays visible (ms).
 * @param name    Brand/device name (e.g. APP_DEFAULT_NAME).
 * @param model   Hardware model (e.g. APP_HW_MODEL).
 * @param version Firmware version (e.g. APP_FW_VERSION).
 * @param hint    Bottom hint line (e.g. "Starting...").
 */
esp_err_t display_render_boot(uint32_t hold_ms, const char *name,
                              const char *model, const char *version,
                              const char *hint);

/**
 * @brief Renders the stock ticker screen with the given data.
 */
esp_err_t display_render_stock(const display_stock_data_t *data);

#ifdef __cplusplus
}
#endif
