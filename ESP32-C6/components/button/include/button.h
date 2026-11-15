/**
 * @file button.h
 * @brief Public API of the debounced push-button input (P.007).
 *
 * Watches a single momentary push-button wired between its GPIO and GND
 * (active-low, internal pull-up) and reports two gesture events, both
 * confirmed only when the button is released:
 *   - BUTTON_EVENT_NEXT: a single short click.
 *   - BUTTON_EVENT_PREV: a double click (two short clicks in quick succession).
 *
 * A long press (held past the long-press threshold) is not a click and is
 * ignored.
 *
 * A dedicated FreeRTOS task samples the pin, debounces it and classifies the
 * gesture; events are delivered through a queue. Consumers poll with
 * button_poll() — non-blocking, so an animation loop can keep running.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Button gestures delivered to the application. */
typedef enum {
    BUTTON_EVENT_NEXT, /**< Single click: advance to the next action. */
    BUTTON_EVENT_PREV, /**< Double click: go back to the previous action. */
} button_event_t;

/**
 * @brief Configures the button GPIO (input + internal pull-up) and starts the
 *        debounce/gesture task (idempotent).
 *
 * @param pin GPIO number (active-low: button between the pin and GND).
 * @return ESP_OK on success.
 */
esp_err_t button_init(uint8_t pin);

/**
 * @brief Non-blocking read of the next queued gesture.
 *
 * @param[out] event Receives the gesture (only valid when true is returned).
 * @return true if an event was available and has been written to `event`.
 */
bool button_poll(button_event_t *event);

#ifdef __cplusplus
}
#endif
