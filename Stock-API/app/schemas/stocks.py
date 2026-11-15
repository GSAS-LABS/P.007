from pydantic import BaseModel, ConfigDict, Field


class StockResponse(BaseModel):
    """Stock data formatted for the P.007 display.

    Mirrors the firmware's `display_stock_data_t`, minus the device-local
    fields (`update_interval_min`, `last_update_ok`, `wifi_*`). Values are
    rendered as-is (strings are not validated here); `price_history` holds one
    scaled closing price per day (e.g. 3456 = R$ 34,56), oldest first.
    """

    model_config = ConfigDict(
        json_schema_extra={
            "example": {
                "symbol": "PETR4",
                "price": "34,56",
                "currency": "BRL",
                "change_pct": "+1,24%",
                "day_high": "35,10",
                "day_low": "33,90",
                "price_history": [3400, 3380, 3420, 3456],
            }
        }
    )

    symbol: str = Field(..., description="Ticker, e.g. 'PETR4'.")
    price: str = Field(..., description="Current price, e.g. '34,56'.")
    currency: str = Field(..., description="Currency code, e.g. 'BRL'.")
    change_pct: str = Field(..., description="Day change, e.g. '+1,24%'.")
    day_high: str = Field(..., description="Day high, e.g. '35,10'.")
    day_low: str = Field(..., description="Day low, e.g. '33,90'.")
    price_history: list[int] = Field(
        ...,
        description="One scaled closing price per day, oldest first.",
    )
