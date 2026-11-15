"""Application configuration.

Values are read from environment variables (see `.env.example`). `BRAPI_TOKEN`
and `BRAPI_URL` are required and fail fast on startup when missing or empty.
"""

import os


def _required(name: str) -> str:
    """Returns an environment variable, raising when it is missing/empty."""
    value = os.getenv(name)
    if not value:
        raise RuntimeError(f"Missing required environment variable: {name}")
    return value


# --- brapi.dev ---
BRAPI_URL = _required("BRAPI_URL")

BRAPI_TOKEN = _required("BRAPI_TOKEN")
