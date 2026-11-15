from pydantic import BaseModel, Field


class HealthResponse(BaseModel):
    """Response body of the health-check endpoint."""

    status: str = Field(
        ...,
        description="Service status (always 'OK' when healthy).",
        examples=["OK"],
    )
