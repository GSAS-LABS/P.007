"""Application configuration.

Values are read from environment variables (see `.env.example`). `BRAPI_TOKEN`
is required and fails fast on startup when missing or empty.
"""

import os


def _required(name: str) -> str:
    """Returns an environment variable, raising when it is missing/empty."""
    value = os.getenv(name)
    if not value:
        raise RuntimeError(f"Missing required environment variable: {name}")
    return value


# --- brapi.dev ---
BRAPI_URL = os.getenv(
    "BRAPI_URL",
    "https://brapi.dev/api",
)

BRAPI_TOKEN = _required("BRAPI_TOKEN")
