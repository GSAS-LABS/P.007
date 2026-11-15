/**
 * @file button.h
 * @brief Public API of the two-button input (P.007).
 *
 * Watches two momentary push-buttons wired between their GPIO and GND
 * (active-low, internal pull-up) and reports a click on release:
 *   - BUTTON_EVENT_NEXT: the "next" button was clicked (advance).
 *   - BUTTON_EVENT_PREV: the "previous" button was clicked (go back).
 *
 * A dedicated FreeRTOS task samples both pins, debounces them and delivers
 * events through a queue. Consumers poll with button_poll() — non-blocking,
 * so an animation loop can keep running.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Button events delivered to the application. */
typedef enum {
    BUTTON_EVENT_NEXT, /**< Next button clicked: advance to the next ticker. */
    BUTTON_EVENT_PREV, /**< Previous button clicked: go back to the previous ticker. */
} button_event_t;

/**
 * @brief Configures both button GPIOs (input + internal pull-up) and starts
 *        the debounce task (idempotent).
 *
 * @param next_pin GPIO of the "next" button (active-low: button between the
 *                 pin and GND).
 * @param prev_pin GPIO of the "previous" button (active-low: button between
 *                 the pin and GND).
 * @return ESP_OK on success.
 */
esp_err_t button_init(uint8_t next_pin, uint8_t prev_pin);

/**
 * @brief Non-blocking read of the next queued event.
 *
 * @param[out] event Receives the event (only valid when true is returned).
 * @return true if an event was available and has been written to `event`.
 */
bool button_poll(button_event_t *event);

#ifdef __cplusplus
}
#endif
