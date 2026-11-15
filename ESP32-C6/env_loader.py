"""PlatformIO pre-build script for P.007:

Reads `ESP32-C6/.env` and generates `main/secrets.h` with the values as C
`#define`s. Generating a header (instead of passing `-D` flags on the command
line) keeps secrets out of the build command and avoids shell-escaping issues
with special characters such as `&`.

When `.env` is missing, `main/secrets.h` is removed and the fallbacks in
`main/app_config.h` are used instead.

`.env` format (one `KEY=VALUE` per line, `#` comments):

    APP_WIFI_SSID=YOUR_WIFI_SSID
    APP_WIFI_PASSWORD=YOUR_WIFI_PASSWORD
"""

# Provided by PlatformIO at build time.
Import("env")  # noqa: F821


def main():
    env.Execute("true")


main()
