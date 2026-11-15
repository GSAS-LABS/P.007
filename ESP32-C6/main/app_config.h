/**
 * @file app_config.h
 * @brief Application-level constants for P.007.
 *
 * Fixed device identity (hardware model and firmware version), the display
 * pin mapping and machine-specific settings (stock symbol, API URL, refresh
 * interval). Secrets and machine-specific values are generated at build time
 * from `.env` (see `.env.example`) into `main/secrets.h`.
 */

#pragma once

#include <stdbool.h>

/* Fixed device identity — edit here. */
#define APP_HW_MODEL     "P.007"
#define APP_FW_VERSION   "V.1.0.0"
#define APP_DEFAULT_NAME "GSAS - Labs"

/* ---------------------------------------------------------------------------
 * Secrets & machine-specific settings.
 *
 * These values are generated at build time from `.env` (see `.env.example`)
 * into `main/secrets.h` by `env_loader.py`. The `#ifndef` fallbacks below keep
 * the firmware compiling when `.env` is missing — never commit real
 * credentials.
 * --------------------------------------------------------------------------- */

#if defined(__has_include)
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#endif

#ifndef APP_WIFI_SSID
#define APP_WIFI_SSID "YOUR_WIFI_SSID"
#endif

#ifndef APP_WIFI_PASSWORD
#define APP_WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#endif

#ifndef APP_API_BASE_URL
#define APP_API_BASE_URL "http://192.168.1.100:8000"
#endif

#ifndef APP_UPDATE_INTERVAL_MIN
#define APP_UPDATE_INTERVAL_MIN 5
#endif

/* Wi-Fi connection parameters (consumed by the `wifi` component). */
#define APP_WIFI_TIMEOUT_MS 15000
#define APP_WIFI_RETRIES    2

/* Delay between connection retries (ms). */
#define APP_RETRY_DELAY_MS 30000

/* Display (1.5" OLED 128x128, SH1107, SPI) — XIAO ESP32C6 mapping.
 * OLED VCC->3V3, GND->GND, CLK->D8, DIN->D10, RES->D1, DC->D2, CS->D3. */
#define DISPLAY_PIN_MOSI 18 /* D10 */
#define DISPLAY_PIN_CLK  19 /* D8  */
#define DISPLAY_PIN_CS   21 /* D3  */
#define DISPLAY_PIN_DC   2  /* D2  */
#define DISPLAY_PIN_RST  1  /* D1  */

/* How long the boot screen stays visible (ms). */
#define DISPLAY_BOOT_MS 3000

/* Action button (next/previous). Momentary push-button wired between the pin
 * and GND, active-low, read with the internal pull-up. D0 (GPIO0) is free;
 * D6 (GPIO16) or D7 (GPIO17) also work. */
#define BUTTON_PIN 0 /* D0 / GPIO0 */
