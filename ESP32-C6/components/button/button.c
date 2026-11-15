/**
 * @file button.c
 * @brief Implementation of the debounced push-button input (P.007).
 *
 * A single button is wired active-low (GPIO + GND) and read with the internal
 * pull-up. A task samples the pin every 10 ms, debounces the level and
 * classifies gestures. A "click" is only confirmed when the button is
 * released; the press duration decides its meaning:
 *   - short press (released before BUTTON_LONG_MS): a click —
 *     * the first one opens a "double-click window" (BUTTON_DOUBLE_MS),
 *     * a second one inside the window is a double click (PREV),
 *     * if the window expires with the button released, it is a single
 *       click (NEXT);
 *   - long press (released after BUTTON_LONG_MS): not a click, ignored.
 */

#include <stdbool.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "button.h"

#define TAG "BUTTON"

#define BUTTON_POLL_MS     10  /* sampling period                       */
#define BUTTON_DEBOUNCE_MS 30  /* required stable time before a change  */
#define BUTTON_DOUBLE_MS   300 /* double-click window (from 1st release)*/
#define BUTTON_LONG_MS     500 /* hold time that counts as a long press */
#define BUTTON_QUEUE_LEN   4

/* Number of consecutive equal samples required to accept a level change. */
#define BUTTON_DEBOUNCE_SAMPLES (BUTTON_DEBOUNCE_MS / BUTTON_POLL_MS)

static uint8_t       s_pin;
static QueueHandle_t s_queue;
static TaskHandle_t  s_task;

/* Debounce state (persistent across task iterations). */
static bool    s_stable = false; /* debounced level: true = pressed */
static uint8_t s_stable_cnt = 0;

/* Gesture state. */
static bool       s_was_pressed = false; /* previous debounced pressed state */
static TickType_t s_press_tick = 0;      /* when the current press started   */
static bool       s_waiting = false;     /* waiting for a possible 2nd click */
static TickType_t s_wait_tick = 0;       /* when the 1st click was released  */

static void button_task(void *arg) {
    (void)arg;
    const TickType_t poll_ticks = pdMS_TO_TICKS(BUTTON_POLL_MS);
    const TickType_t double_ticks = pdMS_TO_TICKS(BUTTON_DOUBLE_MS);
    const TickType_t long_ticks = pdMS_TO_TICKS(BUTTON_LONG_MS);

    for (;;) {
        TickType_t now = xTaskGetTickCount();

        /* Active-low: LOW (0) = pressed. */
        bool raw = (gpio_get_level(s_pin) == 0);

        /* Debounce: only accept a level change after enough equal samples. */
        if (raw != s_stable) {
            if (++s_stable_cnt >= BUTTON_DEBOUNCE_SAMPLES) {
                s_stable = raw;
                s_stable_cnt = 0;
            }
        } else {
            s_stable_cnt = 0;
        }

        bool pressed = s_stable;

        /* Press edge: remember when the press started. */
        if (pressed && !s_was_pressed) {
            s_press_tick = now;
        }

        /* Release edge: a click is only confirmed here, on release. */
        if (!pressed && s_was_pressed) {
            if (now - s_press_tick >= long_ticks) {
                /* Long press: not a click; cancel any pending click. */
                s_waiting = false;
            } else if (s_waiting) {
                /* Second short click -> double click (go back). */
                button_event_t ev = BUTTON_EVENT_PREV;
                xQueueSend(s_queue, &ev, 0);
                s_waiting = false;
            } else {
                /* First short click -> open the double-click window. */
                s_waiting = true;
                s_wait_tick = now;
            }
        }
        s_was_pressed = pressed;

        /* Single click: the window expired while the button is released. */
        if (s_waiting && !pressed && (now - s_wait_tick) >= double_ticks) {
            button_event_t ev = BUTTON_EVENT_NEXT;
            xQueueSend(s_queue, &ev, 0);
            s_waiting = false;
        }

        vTaskDelay(poll_ticks);
    }
}

esp_err_t button_init(uint8_t pin) {
    if (s_task != NULL) {
        return ESP_OK;
    }

    s_pin = pin;

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << pin,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "gpio_config failed");

    s_queue = xQueueCreate(BUTTON_QUEUE_LEN, sizeof(button_event_t));
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "failed to create event queue");
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(button_task, "button", 2048, NULL, 5, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "failed to create debounce task");
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "button ready on GPIO%u", (unsigned)pin);
    return ESP_OK;
}

bool button_poll(button_event_t *event) {
    button_event_t ev;

    if (event == NULL || s_queue == NULL) {
        return false;
    }
    if (xQueueReceive(s_queue, &ev, 0) != pdTRUE) {
        return false;
    }
    *event = ev;
    return true;
}
