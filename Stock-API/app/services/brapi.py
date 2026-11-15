"""brapi.dev client service.

Fetches quotes and daily price history from brapi.dev and formats them for the
P.007 display. This module contains no HTTP/FastAPI concerns: it raises domain
exceptions (``UpstreamError``, ``InvalidTickerError``, ``NoDataError``) that
the route layer translates into HTTP responses.
"""

import logging
import re

import httpx

from app.config import BRAPI_TOKEN, BRAPI_URL

logger = logging.getLogger(__name__)


class BrapiError(Exception):
    """Base class for every error raised by this module."""


class UpstreamError(BrapiError):
    """The upstream brapi.dev service failed or returned an error."""


class InvalidTickerError(BrapiError):
    """The requested ticker list is empty, invalid, or too large."""


class NoDataError(BrapiError):
    """The upstream service has no data for any requested ticker."""


# B3/BRL tickers are short alphanumeric codes with at least one letter
# (e.g. PETR4, VALE3, ITUB4, BOVA11, IBOV). Kept lenient on purpose.
_TICKER_RE = re.compile(r"^(?=.*[A-Z])[A-Z0-9]{4,8}$")

# Upper bound on the number of tickers per request (matches the firmware's
# watchlist size and keeps the upstream URL small).
MAX_SYMBOLS = 10

# brapi.dev V2 endpoints (paths relative to BRAPI_URL).
_QUOTE_PATH = "/v2/stocks/quote"
_HISTORICAL_PATH = "/v2/stocks/historical"

# `3mo` with daily candles always yields more points than the 30 the display
# can show; the caller slices the last `days`.
_HISTORY_RANGE = "3mo"
_HISTORY_INTERVAL = "1d"


_client: httpx.Client | None = None


def _get_client() -> httpx.Client:
    """Returns a shared ``httpx.Client`` for connection pooling across calls."""
    global _client
    if _client is None:
        _client = httpx.Client(timeout=10.0)
    return _client


def _headers() -> dict[str, str]:
    """Builds the brapi.dev authorization headers."""
    return {"Authorization": f"Bearer {BRAPI_TOKEN}"}


def _get_json(path: str, params: dict) -> dict:
    """GETs `{BRAPI_URL}{path}` and returns the decoded JSON.

    Maps upstream failures to domain exceptions with a stable message: network/
    5xx/429 -> `UpstreamError` (generic), auth (401/403) -> `UpstreamError`
    (auth), bad request (400) -> `UpstreamError` (rejected). A 404 (no data at
    all) raises `NoDataError`.
    """
    try:
        response = _get_client().get(
            f"{BRAPI_URL}{path}", params=params, headers=_headers()
        )
    except httpx.HTTPError as exc:
        logger.warning("brapi %s %s failed: %s", path, params, exc)
        raise UpstreamError("Failed to fetch stock data") from exc

    if response.status_code != 200:
        logger.warning(
            "brapi %s -> %s: %s",
            path,
            response.status_code,
            response.text[:500],
        )

    if response.status_code in (401, 403):
        raise UpstreamError("Stock service auth failed")
    if response.status_code == 400:
        raise UpstreamError("Stock service rejected request")
    if response.status_code == 404:
        raise NoDataError()
    if response.status_code != 200:
        raise UpstreamError("Failed to fetch stock data")

    try:
        return response.json()
    except ValueError as exc:
        raise UpstreamError("Failed to fetch stock data") from exc


def parse_symbols(raw: str) -> list[str]:
    """Parses a comma-separated ticker list, validating each entry.

    Strips whitespace, uppercases and drops duplicates. Raises
    `InvalidTickerError` with a clear message when the list is empty, exceeds
    `MAX_SYMBOLS`, or any ticker is invalid.
    """
    if not raw.strip():
        raise InvalidTickerError('"symbols" must not be empty')

    symbols = []
    for item in raw.split(","):
        ticker = item.strip().upper()
        if not ticker:
            raise InvalidTickerError('empty ticker in "symbols"')
        if not _TICKER_RE.match(ticker):
            raise InvalidTickerError(f'invalid ticker "{ticker}"')
        if ticker not in symbols:
            symbols.append(ticker)

    if len(symbols) > MAX_SYMBOLS:
        raise InvalidTickerError(f'"symbols" accepts at most {MAX_SYMBOLS} tickers')

    return symbols


def format_brl(value: float | None) -> str:
    """Formats a BRL float as '41,18' (or '--' when missing)."""
    if value is None:
        return "--"
    return f"{value:.2f}".replace(".", ",")


def format_pct(value: float | None) -> str:
    """Formats a signed percent as '+1,24%' / '-1,39%' (or '--' when missing)."""
    if value is None:
        return "--"
    sign = "+" if value >= 0 else "-"
    return f"{sign}{abs(value):.2f}".replace(".", ",") + "%"


def fetch_quote(symbols: list[str]) -> dict[str, dict]:
    """Returns `{ticker: quote data}` from brapi.dev."""
    data = _get_json(_QUOTE_PATH, {"symbols": ",".join(symbols)})
    quote = {}
    for item in data.get("results", []):
        ticker = item.get("requestedSymbol") or item.get("symbol")
        quote[ticker] = item.get("data") or {}
    return quote


def fetch_history(symbols: list[str], days: int) -> dict[str, list[int]]:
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
