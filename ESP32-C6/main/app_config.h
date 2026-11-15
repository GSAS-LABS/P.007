/**
 * @file app_config.h
 * @brief Application-level constants for P.007.
 *
 * Fixed device identity (hardware model and firmware version) and the display
 * pin mapping. There are no secrets in this project yet (no Wi-Fi / API), so
 * no `secrets.h` fallback block is needed.
 */

#pragma once

#include <stdbool.h>

/* Fixed device identity — edit here. */
#define APP_HW_MODEL     "P.007"
#define APP_FW_VERSION   "V.1.0.0"
#define APP_DEFAULT_NAME "GSAS - Labs"

/* Display (1.5" OLED 128x128, SH1107, SPI) — XIAO ESP32C6 mapping.
 * OLED VCC->3V3, GND->GND, CLK->D8, DIN->D10, RES->D1, DC->D2, CS->D3. */
#define DISPLAY_PIN_MOSI 18 /* D10 */
#define DISPLAY_PIN_CLK  19 /* D8  */
#define DISPLAY_PIN_CS   21 /* D3  */
#define DISPLAY_PIN_DC   2  /* D2  */
#define DISPLAY_PIN_RST  1  /* D1  */

/* How long the boot screen stays visible (ms). */
#define DISPLAY_BOOT_MS 3000
