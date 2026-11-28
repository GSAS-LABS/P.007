<p align="center">
  <img src="Images/gsas_logo_white.svg" alt="GSAS-LABS Logo" width="100">
</p>

<h1 align="center">GSAS-LABS </br> P.007-V.1.0.0 </h1>

<p align="center">
  <img src="https://img.shields.io/badge/PlatformIO-Embedded-orange" alt="PlatformIO">
  <img src="https://img.shields.io/badge/Board-XIAO_ESP32C6-blue" alt="XIAO ESP32C6">
  <img src="https://img.shields.io/badge/FastAPI-0.141-009688?logo=fastapi&logoColor=white" alt="FastAPI">
  <img src="https://img.shields.io/badge/Docker-2496ED?logo=docker&logoColor=white" alt="Docker">
  <img src="https://img.shields.io/badge/Status-Ready-brightgreen" alt="Ready">
</p>

<p align="center">
  <a href="https://buymeacoffee.com/gsas.labs">
    <img
      src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png"
      alt="Buy Me a Coffee"
      width="130"
    />
  </a>
</p>

<p align="center">
  A compact, desk-friendly stock ticker that runs on a Seeed XIAO ESP32-C6
  dev board, drives a 1.5" OLED display and fetches live quotes over Wi-Fi
  from a self-hosted local API.
</p>

---

# 📈 OLED Stock Ticker

<p align="center">
  <img src="Images/display_1.png" alt="Init Display" width="250">
  &nbsp;&nbsp;&nbsp;
  <img src="Images/display_2.png" alt="Wifi Display" width="250">
  &nbsp;&nbsp;&nbsp;
  <img src="Images/display_3.png" alt="Stock Display" width="250">
</p>

P.007 is a compact, desk-friendly stock ticker built around the Seeed XIAO
ESP32-C6.

It drives a 1.5" 128×128 OLED display that shows live quotes and a short price
history for the configured tickers, and it fetches its data over Wi-Fi from a
self-hosted local API — the [`Stock-API/`](Stock-API/) service included in this
repository.

The whole system is designed to be simple to build, configure and run at home.

## 🎮 How to Use

The device works fully automatically after it is flashed and powered:

1. **Boot** — the OLED shows the boot screen with the device name and firmware
   version.
2. **Wi-Fi** — the firmware connects to the network configured in `.env`,
   retrying automatically until it succeeds.
3. **First fetch** — it requests the stock quotes from the local API and renders
   the first ticker.
4. **Auto refresh** — the screen updates every `APP_UPDATE_INTERVAL_MIN`
   minute(s) and reconnects to Wi-Fi if the connection is lost.
5. **Navigate** — two buttons switch between tickers: one advances to the next
   ticker, the other goes back to the previous one (with a slide animation).

The on-screen status messages ("Connecting to Wi-Fi", "Could not connect to
server", …) are defined in
[`ESP32-C6/main/app_strings.h`](ESP32-C6/main/app_strings.h).

The boot, refresh and navigation flow, from the user/display perspective:

```mermaid
flowchart TD
    Start([Power on]) --> Boot[Show boot screen]
    Boot --> Connect{Connected to Wi-Fi?}

    Connect -- yes --> First{First fetch succeeded?}
    Connect -- no --> WifiErr[Show Wi-Fi error]
    WifiErr --> Wait1[Wait retry delay]
    Wait1 --> Connect

    First -- no --> SvrErr[Show server error]
    SvrErr --> Wait2[Wait retry delay]
    Wait2 --> First

    First -- yes --> Render[Render stock screen]
    Render --> Loop{Idle}

    Loop -- next button --> Next[Slide to next stock]
    Next --> Loop
    Loop -- previous button --> Prev[Slide to previous stock]
    Prev --> Loop

    Loop -- Wi-Fi lost --> Connect
    Loop -- refresh due --> Refresh{Refresh succeeded?}
    Refresh -- yes --> Render
    Refresh -- no --> Keep[Keep last data, mark stale]
    Keep --> Loop
```

On startup the device keeps retrying until it gets data; on refresh, a failed
request keeps the last data (marked as stale) until the next interval.

## 🛠 Development Environment

The project is split into two parts, each with its own toolchain:

- **ESP32-C6 firmware** — developed and built with PlatformIO (ESP-IDF).
- **Stock-API** — a FastAPI service packaged with Docker.

Each folder includes a Makefile that wraps the most common tasks; run
`make help` inside either folder to list them.

### Requirements

- macOS
- Homebrew
- PlatformIO
- Docker & Docker Compose

> Python 3 is only needed for the optional Stock-API dev tooling
> (`make install-dev`, `make lint`, `make format`).

---

# 💾 ESP32-C6 Firmware

The firmware lives in [`ESP32-C6/`](ESP32-C6/). It is an ESP-IDF project
managed with PlatformIO.

## 🚀 Getting Started

```bash
cd ESP32-C6
cp .env.example .env   # fill in your Wi-Fi and API settings
make build             # compiles the firmware
make upload            # flashes the firmware to the board
make monitor           # opens the serial monitor (115200 baud)
```

## ⚙️ Makefile

Run `make help` to list all available commands.

| Command | Description |
|---|---|
| `make install` | Install PlatformIO via Homebrew. |
| `make update` | Update PlatformIO via Homebrew. |
| `make clean` | Remove build artifacts. |
| `make build` | Compile the firmware. |
| `make upload` | Flash the firmware to the board. |
| `make monitor` | Open the serial monitor (115200 baud). |
| `make debug` | Upload the firmware and open the serial monitor. |

## 🔐 Configuration (.env)

Secrets and machine-specific settings are kept out of the source code.

```bash
cp .env.example .env
```

| Variable | Description |
|---|---|
| `APP_WIFI_SSID` | Wi-Fi network name. |
| `APP_WIFI_PASSWORD` | Wi-Fi password. |
| `APP_API_BASE_URL` | Base URL of the local API, e.g. `http://192.168.1.100:8000`. |
| `APP_API_STOCKS_PATH` | Stocks endpoint path: `/stocks` (batched) or `/stocks/free` (free plan). |

These values are generated by
[`ESP32-C6/env_loader.py`](ESP32-C6/env_loader.py) into `main/secrets.h` at
build time, and override the fallbacks defined in `main/app_config.h`. The
`.env` file is git-ignored — never commit real credentials.

## 📄 app_config.h

Non-secret, application-level constants live in
[`ESP32-C6/main/app_config.h`](ESP32-C6/main/app_config.h):

| Macro | Purpose |
|---|---|
| `APP_HW_MODEL` | Hardware model (`"P.007"`). |
| `APP_FW_VERSION` | Firmware version. |
| `APP_DEFAULT_NAME` | Device/brand name shown on the boot screen. |
| `APP_UPDATE_INTERVAL_MIN` | Quote refresh interval in minutes. |
| `APP_STOCK_SYMBOLS` | Tickers to display, comma-separated, in display order. |
| `APP_HISTORY_DAYS` | Days of price history to request and plot (1–30). |
| `APP_STOCK_MAX` | Hard cap on the number of tickers the firmware can hold. |
| `APP_HTTP_TIMEOUT_MS` | HTTP request timeout for the quote fetch (ms). |
| `APP_WIFI_TIMEOUT_MS` | IP acquisition timeout in ms. |
| `APP_WIFI_RETRIES` | Connection attempts per `wifi_connect()`. |
| `APP_RETRY_DELAY_MS` | Delay between retries (ms). |
| `DISPLAY_PIN_*` | GPIO mapping for the OLED panel. |
| `DISPLAY_BOOT_MS` | How long the boot screen stays visible (ms). |
| `DISPLAY_CONTRAST` | OLED contrast/brightness (0x00–0xFF, 0x80 = default). |
| `BUTTON_NEXT_PIN` | GPIO of the "next" button. |
| `BUTTON_PREV_PIN` | GPIO of the "previous" button. |

## 💬 app_strings.h

All user-facing text is centralized in
[`ESP32-C6/main/app_strings.h`](ESP32-C6/main/app_strings.h), so the on-screen
messages can be edited without touching the display or application logic:

| Macro | Value |
|---|---|
| `STR_BOOT_STARTING` | `Starting...` |
| `STR_WIFI_CONNECTING` | `Connecting to Wi-Fi` |
| `STR_WIFI_ERROR` | `Error connecting to Wi-Fi` |
| `STR_SERVER_ERROR` | `Could not connect to server` |

---

# 🌐 Stock-API

The device fetches its data from a local API — the
[`Stock-API/`](Stock-API/) folder — a FastAPI server packaged with Docker
that queries [brapi.dev](https://brapi.dev/) and returns the stock data
already formatted for the display.

## 🚀 Getting Started

```bash
cd Stock-API
cp .env.example .env   # set your BRAPI_TOKEN
make build             # builds the Docker image
make up                # starts the service (or: docker compose up --build)
```

- API: `http://localhost:8000`
- Swagger UI: `http://localhost:8000/docs`

## ⚙️ Makefile

Run `make help` to list all available commands.

| Command | Description |
|---|---|
| `make install-dev` | Create the virtualenv and install dev dependencies (ruff). |
| `make lint` | Run ruff checks (no changes). |
| `make format` | Format and fix code with ruff. |
| `make build` | Build the Docker image. |
| `make up` | Start the service (build + up, attached). |
| `make up-d` | Start the service (build + up, detached). |
| `make down` | Stop the service. |
| `make clean` | Stop and remove images, volumes and orphans. |

## 🔐 Configuration (.env)

The service reads its settings from environment variables, loaded from a
`.env` file.

```bash
cp .env.example .env
```

| Variable | Description |
|---|---|
| `BRAPI_URL` | brapi.dev base URL (optional — has a default). |
| `BRAPI_TOKEN` | brapi.dev API token from [brapi.dev/dashboard](https://brapi.dev/dashboard) (required). |

These values are read by the service via `docker-compose.yml` (`env_file`).
The `.env` file is git-ignored — never commit real credentials.

## 🛣️ Routes

| Method | Route | Description |
|---|---|---|
| `GET` | `/health` | Health check. |
| `GET` | `/stocks` | Queries brapi.dev (batched) and returns the formatted stock data. |
| `GET` | `/stocks/free` | Same data, fetching one ticker per request (free-plan compatible). |

### GET /health

Returns `200` when the API is running.

```json
{
  "status": "OK"
}
```

### GET /stocks

Queries brapi.dev and returns the current quote and daily price history for
the requested tickers, formatted for the display. All tickers are sent in a
single brapi.dev request (requires a plan that allows multiple tickers per
request).

| Parameter | Type | Description |
|---|---|---|
| `symbols` | string | Comma-separated tickers (max 10), e.g. `PETR4,VALE3,ITUB4`. |
| `days` | int | Number of days of price history (1–30, default 30). |

```json
[
  {
    "symbol": "PETR4",
    "price": "34,56",
    "currency": "BRL",
    "change_pct": "+1,24%",
    "day_high": "35,10",
    "day_low": "33,90",
    "price_history": [3400, 3380, 3420, 3456]
  }
]
```

> `price_history` is an array of integers in **cents** (e.g. `3456` = `34,56`),
> ordered **oldest → newest**. The firmware plots the values **left → right**,
> so the oldest day sits at the left of the sparkline and the newest at the
> right. No fractional precision is lost: the values are already scaled to
> cents.

### GET /stocks/free

Same response shape as `/stocks`, but fetches each ticker in its own brapi.dev
request — compatible with the brapi.dev free plan (1 ticker per request).

| Parameter | Type | Description |
|---|---|---|
| `symbols` | string | Comma-separated tickers (max 5), e.g. `PETR4,VALE3,ITUB4`. |
| `days` | int | Number of days of price history (1–30, default 30). |

### Error responses

Every error returns the same shape — a single `detail` string — so the
firmware can always read the message the same way:

```json
{
  "detail": "message"
}
```

| Status | Meaning | Example `detail` |
|---|---|---|
| `422` | Invalid or missing `symbols`/`days`. | `Field required`, `invalid ticker "XYZ"` |
| `404` | A requested ticker has no quote or history. | `unknown ticker(s): "XYZ"` |
| `502` | brapi.dev unreachable, rejected the request, bad token, or plan limit exceeded. | `Failed to fetch stock data`, `Stock service auth failed`, `Stock service rejected request` |

> The firmware consumes this API via `GET {APP_API_BASE_URL}{APP_API_STOCKS_PATH}`;
> set both in `ESP32-C6/.env`. On the brapi.dev free plan use `/stocks/free`,
> otherwise `/stocks`.

---

# 📐 Schematic

The KiCad project (schematic) lives in
[`P.007 - Schematic/`](<P.007 - Schematic/>), with the schematic in
[`P.007 - Schematic/P.007 - Schematic.kicad_sch`](<P.007 - Schematic/P.007 - Schematic.kicad_sch>).

<p align="center">
  <img src="Images/schematic.png" alt="Schematic" width="800">
</p>

## 📟 Display (1.5" OLED, SH1107)

Monochrome 128×128 OLED, `SH1107` controller, 4-wire SPI (no MISO, no BUSY
line).

### Wiring — XIAO ESP32C6 ↔ Display

| XIAO ESP32C6 | Display 1.5" OLED (SH1107) |
|---|---|
| 3V3 | VCC |
| GND | GND |
| D10 (GPIO18) | SDA / DIN (MOSI) |
| D8  (GPIO19) | SLC / CLK (SCK) |
| D3  (GPIO21) | DC |
| D2  (GPIO2)  | CS |
| D1  (GPIO1)  | RST |

> MISO is not used — the panel is write-only. Pins are configurable in
> [`ESP32-C6/main/app_config.h`](ESP32-C6/main/app_config.h) (`DISPLAY_PIN_*`).

## 🔘 Buttons

Two momentary push-buttons navigate between tickers. Each is wired active-low
between its pin and GND and read with the internal pull-up.

| XIAO ESP32C6 | Button |
|---|---|
| D5 (GPIO23) | Next (advance) — one terminal |
| D4 (GPIO22) | Previous (go back) — one terminal |

> The button pins are configurable via `BUTTON_NEXT_PIN` / `BUTTON_PREV_PIN` in
> [`ESP32-C6/main/app_config.h`](ESP32-C6/main/app_config.h).

---

# 🐧 GSAS-LABS

GSAS-LABS is an independent engineering laboratory dedicated to the design, development, and exploration of electronics and software projects. It combines hardware and software engineering to create practical projects focused on embedded systems, microcontrollers, PCB design, and software development.

Areas of interest include:

- Embedded systems
- Microcontrollers
- PCB design
- Hardware prototyping
- Electronics
- Software engineering

---

# 📜 License

This project combines software and hardware, with each part released under its corresponding open-source license.

## 💻 Firmware

The firmware is licensed under the [GNU General Public License v3.0 (GPLv3)](https://www.gnu.org/licenses/gpl-3.0.html).

The firmware can be used, studied, modified, and redistributed. Any distributed modifications must remain open-source and be released under the GPLv3.

## 🔧 Hardware

The hardware design is licensed under the [CERN Open Hardware Licence v2 (CERN-OHL-S)](https://ohwr.org/licences/).

This includes the hardware design files, such as:

- Schematics
- PCB layouts
- KiCad project files
- Manufacturing files

The hardware design can be used, studied, modified, manufactured, and distributed. Hardware designs based on this project must preserve the same open and strongly reciprocal principles when distributed.

## 🐧 GSAS-LABS Name and Logo

The **GSAS-LABS name, logo, and visual identity are not covered by the software or hardware licenses**.

All rights to the GSAS-LABS name and logo are reserved by their respective owner.

Use of the GSAS-LABS name or logo does not imply endorsement, affiliation, or approval of derivative projects.

---

<p align="center">
  <strong>Experiment · Build · Learn · Share</strong>
</p>

<p align="center">
  Made with ❤️ by GSAS-LABS
</p>

<p align="center">
  <a href="https://buymeacoffee.com/gsas.labs">
    <img
      src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png"
      alt="Buy Me a Coffee"
      width="130"
    />
  </a>
</p>
