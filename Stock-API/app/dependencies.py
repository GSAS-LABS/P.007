"""Shared FastAPI dependencies."""

import httpx
from fastapi import Request


def get_client(request: Request) -> httpx.Client:
    """Returns the shared HTTP client created by the app lifespan."""
    return request.app.state.client
