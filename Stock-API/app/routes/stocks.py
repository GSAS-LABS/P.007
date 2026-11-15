"""Stock endpoints.

`GET /stocks` queries brapi.dev (quote + historical) and returns the data in
the shape the P.007 firmware expects: values as formatted strings, price
history as scaled integers (oldest first).

Tickers without data are omitted from the response (partial success). Only
when every requested ticker is missing does the endpoint return 404.
"""

import logging
from typing import Annotated

import httpx
from fastapi import APIRouter, Depends, HTTPException, Query

from app.dependencies import get_client
from app.schemas.stocks import StockResponse
from app.services import brapi

logger = logging.getLogger(__name__)

router = APIRouter(
    prefix="/stocks",
    tags=["Stocks"],
)


def _to_response(symbol: str, quote: dict, history: list[int]) -> StockResponse:
    """Builds a `StockResponse` from one ticker's quote and price history."""
    return StockResponse(
        symbol=symbol,
        price=brapi.format_brl(quote.get("regularMarketPrice")),
        currency=quote.get("currency") or "BRL",
        change_pct=brapi.format_pct(quote.get("regularMarketChangePercent")),
        day_high=brapi.format_brl(quote.get("regularMarketDayHigh")),
        day_low=brapi.format_brl(quote.get("regularMarketDayLow")),
        price_history=history,
    )


@router.get(
    "",
    response_model=list[StockResponse],
    summary="Get stock data",
    description="Returns the current quote and daily price history for the "
    "requested tickers. `symbols` is a comma-separated list and `days` is the "
    "number of days of price history (max 30). Tickers with no data are "
    "omitted; the response is 404 only when none of the requested tickers "
    "have data.",
    responses={
        404: {"description": "No data for any of the requested tickers"},
        422: {"description": "Invalid `symbols` or `days`"},
        502: {"description": "Stock service unavailable"},
    },
)
def get_stocks(
    symbols: Annotated[
        str, Query(description="Comma-separated tickers, e.g. 'PETR4,VALE3,ITUB4'.")
    ],
    client: Annotated[httpx.Client, Depends(get_client)],
    days: Annotated[
        int, Query(ge=1, le=30, description="Days of price history (1..30).")
    ] = 30,
):
    try:
        parsed = brapi.parse_symbols(symbols)
    except brapi.InvalidTickerError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc

    try:
        quote = brapi.fetch_quote(parsed, client)
        history = brapi.fetch_history(parsed, days, client)
    except brapi.NoDataError as exc:
        names = ", ".join(f'"{symbol}"' for symbol in parsed)
        raise HTTPException(
            status_code=404, detail=f"unknown ticker(s): {names}"
        ) from exc
    except brapi.UpstreamError as exc:
        raise HTTPException(status_code=502, detail=str(exc)) from exc

    present = [symbol for symbol in parsed if symbol in quote and symbol in history]
    missing = [symbol for symbol in parsed if symbol not in present]

    if missing:
        logger.info("omitting tickers without data: %s", ", ".join(missing))

    if not present:
        names = ", ".join(f'"{symbol}"' for symbol in missing)
        raise HTTPException(status_code=404, detail=f"unknown ticker(s): {names}")

    return [_to_response(symbol, quote[symbol], history[symbol]) for symbol in present]


@router.get(
    "/free",
    response_model=list[StockResponse],
    summary="Get stock data (free plan)",
    description="Returns the current quote and daily price history for the "
    "requested tickers by fetching one ticker per brapi.dev request (free-plan "
    "compatible). `symbols` is a comma-separated list (max 5) and `days` is "
    "the number of days of price history (max 30). Tickers with no data are "
    "omitted; the response is 404 only when none of the requested tickers "
    "have data.",
    responses={
        404: {"description": "No data for any of the requested tickers"},
        422: {"description": "Invalid `symbols` or `days`"},
        502: {"description": "Stock service unavailable"},
    },
)
def get_stocks_free(
    symbols: Annotated[
        str, Query(description="Comma-separated tickers, e.g. 'PETR4,VALE3,ITUB4'.")
    ],
    client: Annotated[httpx.Client, Depends(get_client)],
    days: Annotated[
        int, Query(ge=1, le=30, description="Days of price history (1..30).")
    ] = 30,
):
    try:
        parsed = brapi.parse_symbols(symbols, brapi.FREE_MAX_SYMBOLS)
    except brapi.InvalidTickerError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc

    results = []
    missing = []
    for symbol in parsed:
        try:
            quote = brapi.fetch_quote([symbol], client)
            history = brapi.fetch_history([symbol], days, client)
        except brapi.NoDataError:
            missing.append(symbol)
            continue
        except brapi.UpstreamError as exc:
            raise HTTPException(status_code=502, detail=str(exc)) from exc

        if symbol not in quote or symbol not in history:
            missing.append(symbol)
            continue

        results.append(_to_response(symbol, quote[symbol], history[symbol]))

    if missing:
        logger.info("omitting tickers without data: %s", ", ".join(missing))

    if not results:
        names = ", ".join(f'"{symbol}"' for symbol in missing)
        raise HTTPException(status_code=404, detail=f"unknown ticker(s): {names}")

    return results
