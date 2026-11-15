.PHONY: help install update clean build upload monitor debug

PIO := pio

help:
	@echo "Available commands:"
	@echo "  make install       Install PlatformIO via Homebrew"
	@echo "  make update        Update PlatformIO via Homebrew"
	@echo "  make clean         Clean build artifacts"
	@echo "  make build         Build the firmware"
	@echo "  make upload        Upload the firmware"
	@echo "  make monitor       Open the serial monitor"
	@echo "  make debug         Upload the firmware and open the serial monitor"

install:
	@echo "==> Installing PlatformIO..."
	@if ! command -v brew >/dev/null 2>&1; then \
		echo "ERROR: Homebrew is not installed."; \
		echo "Install Homebrew first: https://brew.sh"; \
		exit 1; \
	fi

	@if ! command -v $(PIO) >/dev/null 2>&1; then \
		echo "==> PlatformIO not found. Installing..."; \
		brew install platformio; \
	else \
		echo "==> PlatformIO already installed."; \
	fi

	@echo "==> PlatformIO version:"
	@$(PIO) --version

update:
	@echo "==> Updating PlatformIO..."
	@brew upgrade platformio
	@echo "==> PlatformIO version:"
	@$(PIO) --version

clean:
	@echo "==> Cleaning build artifacts..."
	@$(PIO) run -t clean

build:
	@echo "==> Building firmware..."
	@$(PIO) run

upload:
	@echo "==> Uploading firmware..."
	@$(PIO) run -t upload

monitor:
	@echo "==> Opening serial monitor..."
	@$(PIO) device monitor

debug:
	@echo "==> Uploading firmware and opening serial monitor..."
	@$(PIO) run -t upload -t monitor
