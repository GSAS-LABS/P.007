PYTHON ?= python3
VENV := .venv
RUFF := $(VENV)/bin/ruff

.PHONY: help install-dev lint format build up up-d down clean

help:
	@echo "Available commands:"
	@echo "  make install-dev   Create venv and install dev dependencies (ruff)"
	@echo "  make lint          Run ruff checks (no changes)"
	@echo "  make format        Format and fix code with ruff"
	@echo "  make build         Build the Docker image"
	@echo "  make up            Start the service (build + up, attached)"
	@echo "  make up-d          Start the service (build + up, detached)"
	@echo "  make down          Stop the service"
	@echo "  make clean         Stop and remove images/volumes/orphans"

install-dev:
	$(PYTHON) -m venv $(VENV)
	$(VENV)/bin/pip install -r requirements-dev.txt

lint:
	$(RUFF) check .
	$(RUFF) format --check .

format:
	$(RUFF) format .
	$(RUFF) check --fix .

build:
	docker compose build

up:
	docker compose up --build

up-d:
	docker compose up -d --build

down:
	docker compose down

clean:
	docker compose down --rmi all --volumes --remove-orphans
