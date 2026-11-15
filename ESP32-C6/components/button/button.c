/**
 * @file button.c
 * @brief Implementation of the two-button input (P.007).
 *
 * Two momentary push-buttons are wired active-low (GPIO + GND) and read with
 * the internal pull-up. A task samples both pins every 10 ms, debounces each
 * level and reports a click when a button is released (a press only counts as
 * a click on release).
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
#define BUTTON_QUEUE_LEN   4

/* Number of consecutive equal samples required to accept a level change. */
#define BUTTON_DEBOUNCE_SAMPLES (BUTTON_DEBOUNCE_MS / BUTTON_POLL_MS)

/* One button's debounce state (persistent across task iterations). */
typedef struct {
    uint8_t        pin;         /* GPIO number (active-low)              */
    button_event_t event;       /* event emitted on release              */
    bool           stable;      /* debounced level: true = pressed       */
    uint8_t        stable_cnt;  /* consecutive equal raw samples         */
    bool           was_pressed; /* previous debounced pressed state      */
} button_chan_t;

static button_chan_t s_next;
static button_chan_t s_prev;
static QueueHandle_t s_queue;
static TaskHandle_t  s_task;

/* Samples and debounces one button; emits its event on the release edge. */
static void button_scan(button_chan_t *btn) {
    bool raw = (gpio_get_level(btn->pin) == 0); /* active-low */

    if (raw != btn->stable) {
        if (++btn->stable_cnt >= BUTTON_DEBOUNCE_SAMPLES) {
            btn->stable = raw;
            btn->stable_cnt = 0;
        }
    } else {
        btn->stable_cnt = 0;
    }

    bool pressed = btn->stable;

    /* Release edge: a click is only confirmed here, on release. */
    if (!pressed && btn->was_pressed) {
        xQueueSend(s_queue, &btn->event, 0);
    }
    btn->was_pressed = pressed;
}

static void button_task(void *arg) {
    (void)arg;
    const TickType_t poll_ticks = pdMS_TO_TICKS(BUTTON_POLL_MS);

    for (;;) {
        button_scan(&s_next);
        button_scan(&s_prev);
        vTaskDelay(poll_ticks);
    }
}

esp_err_t button_init(uint8_t next_pin, uint8_t prev_pin) {
    if (s_task != NULL) {
        return ESP_OK;
    }

    s_next.pin = next_pin;
    s_next.event = BUTTON_EVENT_NEXT;
    s_prev.pin = prev_pin;
    s_prev.event = BUTTON_EVENT_PREV;

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << next_pin) | (1ULL << prev_pin),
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

    ESP_LOGI(TAG, "buttons ready on GPIO%u (next) and GPIO%u (prev)",
             (unsigned)next_pin, (unsigned)prev_pin);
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
