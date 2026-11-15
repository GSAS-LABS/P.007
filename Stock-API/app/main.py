from contextlib import asynccontextmanager

import httpx
from fastapi import FastAPI, Request
from fastapi.exceptions import RequestValidationError
from fastapi.responses import JSONResponse

from app.routes import health, stocks


@asynccontextmanager
async def lifespan(app: FastAPI):
    app.state.client = httpx.Client(timeout=10.0)
    try:
        yield
    finally:
        app.state.client.close()


app = FastAPI(
    title="P.007 Stock API",
    description="Local stock data API for the P.007 stock ticker display.",
    version="1.0.0",
    lifespan=lifespan,
)


@app.exception_handler(RequestValidationError)
async def validation_exception_handler(_: Request, exc: RequestValidationError):
    """Normalizes validation errors to a single `{"detail": "message"}`.

    Keeps every error response in the same shape so the firmware can always
    read the message from `detail` as a plain string. The request is unused
    but required by the FastAPI exception-handler signature.
    """
    messages = [error.get("msg", "invalid value") for error in exc.errors()]
    return JSONResponse(status_code=422, content={"detail": "; ".join(messages)})


app.include_router(health.router)
app.include_router(stocks.router)
