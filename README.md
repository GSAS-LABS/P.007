<p align="center">
  <img src="Images/gsas_logo_white.svg" alt="GSAS-LABS Logo" width="100">
</p>

<h1 align="center">GSAS-LABS </br> P.007-V.1.0.0 </h1>

<p align="center">
  <img src="https://img.shields.io/badge/PlatformIO-Embedded-orange" alt="PlatformIO">
  <img src="https://img.shields.io/badge/Board-XIAO_ESP32C6-blue" alt="XIAO ESP32C6">
  <img src="https://img.shields.io/badge/FastAPI-0.141-009688?logo=fastapi&logoColor=white" alt="FastAPI">
  <img src="https://img.shields.io/badge/Docker-2496ED?logo=docker&logoColor=white" alt="Docker">
  <img src="https://img.shields.io/badge/Status-Development-yellow" alt="Development">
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
  A simplified, home-friendly.....
</p>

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
| `GET` | `/stocks` | Queries brapi.dev and returns the formatted stock data. |

### GET /health

Returns `200` when the API is running.

```json
{
  "status": "OK"
}
```

### GET /stocks

Queries brapi.dev and returns the current quote and daily price history for
the requested tickers, formatted for the display.

| Parameter | Type | Description |
|---|---|---|
| `symbols` | string | Comma-separated tickers, e.g. `PETR4,VALE3,ITUB4`. |
| `range` | int | Number of days of price history (1–30, default 30). |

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
| `422` | Invalid or missing `symbols`/`range`. | `Field required`, `invalid ticker "XYZ"` |
| `404` | A requested ticker has no quote or history. | `unknown ticker(s): "XYZ"` |
| `502` | brapi.dev unreachable, rejected the request, or bad token. | `Failed to fetch stock data`, `Stock service auth failed` |

> The firmware consumes this API via `GET {APP_API_BASE_URL}/stocks`; set
> `APP_API_BASE_URL` in `ESP32-C6/.env`, e.g. `http://192.168.1.100:8000`.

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
