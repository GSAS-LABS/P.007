"""Stock endpoints.

`GET /stocks` queries brapi.dev (quote + historical) and returns the data in
the shape the P.007 firmware expects: values as formatted strings, price
history as scaled integers (oldest first).
"""

import re

import httpx
from fastapi import APIRouter, HTTPException, Query

from app.config import BRAPI_TOKEN, BRAPI_URL
from app.schemas.stocks import StockResponse

router = APIRouter(
    prefix="/stocks",
    tags=["Stocks"],
)

# B3/BRL tickers are short alphanumeric codes (e.g. PETR4, VALE3, ITUB4,
# BOVA11). Kept lenient on purpose; tighten later if needed.
_TICKER_RE = re.compile(r"^[A-Z0-9]{4,8}$")

# brapi.dev V2 endpoints (paths relative to BRAPI_URL).
_QUOTE_PATH = "/v2/stocks/quote"
_HISTORICAL_PATH = "/v2/stocks/historical"

# `3mo` with daily candles always yields more points than the 30 the display
# can show; the route slices the last `range` days.
_HISTORY_RANGE = "3mo"
_HISTORY_INTERVAL = "1d"


def _headers() -> dict:
    """Builds the brapi.dev authorization headers."""
    return {"Authorization": f"Bearer {BRAPI_TOKEN}"}


def _get_json(path: str, params: dict) -> dict:
    """GETs `{BRAPI_URL}{path}` and returns the decoded JSON.

    Maps upstream failures to our error contract: network/5xx/429 -> 502,
    auth (401/403) -> 502, bad request (400) -> 502. A 404 (no data at all)
    is returned as an empty result set; the caller turns that into a 404 with
    the missing tickers.
    """
    try:
        with httpx.Client(timeout=10.0) as client:
            response = client.get(
                f"{BRAPI_URL}{path}", params=params, headers=_headers()
            )
    except httpx.HTTPError:
        raise HTTPException(status_code=502, detail="Failed to fetch stock data")

    if response.status_code in (401, 403):
        raise HTTPException(status_code=502, detail="Stock service auth failed")
    if response.status_code == 400:
        raise HTTPException(status_code=502, detail="Stock service rejected request")
    if response.status_code == 404:
        return {"results": []}
    if response.status_code != 200:
        raise HTTPException(status_code=502, detail="Failed to fetch stock data")

    try:
        return response.json()
    except ValueError:
        raise HTTPException(status_code=502, detail="Failed to fetch stock data")


def _parse_symbols(raw: str) -> list[str]:
    """Parses a comma-separated ticker list, validating each entry.

    Strips whitespace, uppercases and drops duplicates. Raises
    `HTTPException(422)` with a clear message when the list is empty or any
    ticker is invalid.
    """
    if not raw.strip():
        raise HTTPException(status_code=422, detail='"symbols" must not be empty')

    symbols = []
    for item in raw.split(","):
        ticker = item.strip().upper()
        if not ticker:
            raise HTTPException(status_code=422, detail='empty ticker in "symbols"')
        if not _TICKER_RE.match(ticker):
            raise HTTPException(status_code=422, detail=f'invalid ticker "{ticker}"')
        if ticker not in symbols:
            symbols.append(ticker)

    return symbols


def _format_brl(value: float | None) -> str:
    """Formats a BRL float as '41,18' (or '--' when missing)."""
    if value is None:
        return "--"
    return f"{value:.2f}".replace(".", ",")


def _format_pct(value: float | None) -> str:
    """Formats a signed percent as '+1,24%' / '-1,39%' (or '--' when missing)."""
    if value is None:
        return "--"
    sign = "+" if value >= 0 else "-"
    return f"{sign}{abs(value):.2f}".replace(".", ",") + "%"


def _fetch_quote(symbols: list[str]) -> dict[str, dict]:
    """Returns `{ticker: quote data}` from brapi.dev."""
    data = _get_json(_QUOTE_PATH, {"symbols": ",".join(symbols)})
    quote = {}
    for item in data.get("results", []):
        ticker = item.get("requestedSymbol") or item.get("symbol")
        quote[ticker] = item.get("data") or {}
    return quote


def _fetch_history(symbols: list[str], days: int) -> dict[str, list[int]]:
    """Returns `{ticker: [scaled closes, oldest first]}` for the last `days`."""
    data = _get_json(
        _HISTORICAL_PATH,
        {
            "symbols": ",".join(symbols),
            "range": _HISTORY_RANGE,
            "interval": _HISTORY_INTERVAL,
            "sortOrder": "asc",
        },
    )
    history = {}
    for item in data.get("results", []):
        ticker = item.get("requestedSymbol") or item.get("symbol")
        candles = (item.get("data") or {}).get("historicalDataPrice") or []
        closes = [
            int(round(candle["close"] * 100))
            for candle in candles
            if candle.get("close") is not None
        ]
        history[ticker] = closes[-days:]
    return history


@router.get(
    "",
    response_model=list[StockResponse],
    summary="Get stock data",
    description="Returns the current quote and daily price history for the "
    "requested tickers. `symbols` is a comma-separated list and `range` is the "
    "number of days of price history (max 30).",
    responses={
        404: {"description": "One or more tickers were not found"},
        422: {"description": "Invalid `symbols` or `range`"},
        502: {"description": "Stock service unavailable"},
    },
)
def get_stocks(
    symbols: str = Query(
        ..., description="Comma-separated tickers, e.g. 'PETR4,VALE3,ITUB4'."
    ),
    range: int = Query(30, ge=1, le=30, description="Days of price history (1..30)."),
):
    parsed = _parse_symbols(symbols)

    quote = _fetch_quote(parsed)
    history = _fetch_history(parsed, range)

    missing = [
        symbol for symbol in parsed if symbol not in quote or symbol not in history
    ]
    if missing:
        names = ", ".join(f'"{symbol}"' for symbol in missing)
        raise HTTPException(status_code=404, detail=f"unknown ticker(s): {names}")

    return [
        StockResponse(
            symbol=symbol,
            price=_format_brl(quote[symbol].get("regularMarketPrice")),
            currency=quote[symbol].get("currency") or "BRL",
            change_pct=_format_pct(quote[symbol].get("regularMarketChangePercent")),
            day_high=_format_brl(quote[symbol].get("regularMarketDayHigh")),
            day_low=_format_brl(quote[symbol].get("regularMarketDayLow")),
            price_history=history[symbol],
        )
        for symbol in parsed
    ]
