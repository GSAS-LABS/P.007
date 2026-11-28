/**
 * @file app_config.h
 * @brief Application-level constants for P.007.
 *
 * Fixed device identity, the stock ticker list, refresh settings and the
 * display pin mapping. Secrets and machine-specific values (Wi-Fi credentials,
 * API URL) are generated at build time from `.env` (see `.env.example`) into
 * `main/secrets.h`.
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

#ifndef APP_API_STOCKS_PATH
#define APP_API_STOCKS_PATH "/stocks/free"
#endif

/* ---------------------------------------------------------------------------
 * Fixed application settings (edit here — not secret, not from `.env`).
 * --------------------------------------------------------------------------- */

/* Server refresh interval (minutes). */
#define APP_UPDATE_INTERVAL_MIN 5

/* Stock tickers to display, comma-separated (no spaces), in display order. */
#define APP_STOCK_SYMBOLS "PETR4,VALE3,ITUB4,MGLU3,BBAS3"

/* Days of price history to request and plot (1..30, the API limit). */
#define APP_HISTORY_DAYS 7

/* Hard cap on the number of tickers the firmware can hold. Must be >= the
 * number of symbols in APP_STOCK_SYMBOLS and <= the API free-plan limit
 * (5 tickers per /stocks/free request). */
#define APP_STOCK_MAX 5

/* HTTP request timeout (ms) for the stock fetch. */
#define APP_HTTP_TIMEOUT_MS 10000

/* Wi-Fi connection parameters (consumed by the `wifi` component). */
#define APP_WIFI_TIMEOUT_MS 15000
#define APP_WIFI_RETRIES    2

/* Delay between retries (ms): Wi-Fi reconnect and first server fetch. */
#define APP_RETRY_DELAY_MS 30000

/* Display (1.5" OLED 128x128, SH1107, SPI) — XIAO ESP32C6 mapping.
 * OLED VCC->3V3, GND->GND, SDA(MOSI)->D10, SLC(SCK)->D8, RST->D1, DC->D3, CS->D2. */
#define DISPLAY_PIN_MOSI 18 /* D10 - SDA (MOSI) */
#define DISPLAY_PIN_CLK  19 /* D8  - SLC (SCK)  */
#define DISPLAY_PIN_DC   21 /* D3  */
#define DISPLAY_PIN_CS   2  /* D2  */
#define DISPLAY_PIN_RST  1  /* D1  */

/* SH1107 contrast (brightness) — 0x00..0xFF, higher = brighter.
 * Reference values: 0x40 = low · 0x80 = default (datasheet) · 0xC0 = high. */
#define DISPLAY_CONTRAST 0x80 /* default (datasheet) */

/* How long the boot screen stays visible (ms). */
#define DISPLAY_BOOT_MS 3000

/* Action buttons (next / previous). Two momentary push-buttons wired between
 * the pin and GND, active-low, read with the internal pull-up. NEXT advances
 * to the next ticker, PREVIOUS goes back to the previous one. */
#define BUTTON_NEXT_PIN 23 /* D5 / GPIO23 */
#define BUTTON_PREV_PIN 22 /* D4 / GPIO22 */
