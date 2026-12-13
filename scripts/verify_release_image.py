#!/usr/bin/env python3
"""Refuse to ship a firmware image that carries private deployment data.

The 1.5.11 candidate image leaked this on 2026-12-13:

    http://192.168.31.103:8768/xiaozhi/ota/<53-char bootstrap>/

`CONFIG_OTA_URL` in `sdkconfig` is baked into the binary at build time, and the
value held the family's LAN address plus the per-device OTA bootstrap token.
Anyone holding that string can call `/xiaozhi/ota/<bootstrap>/` on the bridge and
receive the device's websocket token, i.e. impersonate the device.

Run this against every image before publishing:

    python3 scripts/verify_release_image.py path/to/stack-chan.bin

Exit 0 = clean, exit 1 = leak found (do not publish).
"""
from __future__ import annotations

import json
import pathlib
import re
import sys

CONFIG = pathlib.Path.home() / "Library/Application Support/StackChanHermes/config.json"
MIN_SECRET_LEN = 12
# ESP-IDF's own SoftAP captive-portal address. Every ESP32 image carries it, so
# it is not deployment data and must not fail the check.
ALLOWED_PREFIXES = (b"http://192.168.4.1", b"http://10.0.0.1")
# Anything that looks like a private LAN endpoint is refused even if the config
# file has moved on: hub addresses, or an OTA path with an inline token.
PRIVATE_PATTERNS = (
    re.compile(rb"https?://192\.168\.\d{1,3}\.\d{1,3}"),
    re.compile(rb"https?://10\.\d{1,3}\.\d{1,3}\.\d{1,3}"),
    re.compile(rb"https?://172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3}"),
    re.compile(rb"/xiaozhi/ota/[A-Za-z0-9_\-]{20,}/"),
)


def secrets_from_config() -> list[tuple[str, bytes]]:
    found: list[tuple[str, bytes]] = []
    if not CONFIG.is_file():
        return found
    cfg = json.loads(CONFIG.read_text())
    for value in (cfg.get("public_host"), cfg.get("bind")):
        if isinstance(value, str) and value and value not in ("0.0.0.0", "127.0.0.1"):
            if not re.fullmatch(r"[\w.\-]+", value) or re.fullmatch(r"\d+\.\d+\.\d+\.\d+", value):
                found.append((f"endpoint:{value}", value.encode()))
    for mac, record in (cfg.get("devices") or {}).items():
        for key in ("bootstrap", "token"):
            value = record.get(key)
            if isinstance(value, str) and len(value) >= MIN_SECRET_LEN:
                found.append((f"{mac}:{key}", value.encode()))
    return found


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    image = pathlib.Path(sys.argv[1])
    if not image.is_file():
        print(f"FAIL  image not found: {image}")
        return 2
    blob = image.read_bytes()
    problems: list[str] = []

    for label, needle in secrets_from_config():
        if needle in blob:
            problems.append(f"config secret present in image: {label}")

    for pattern in PRIVATE_PATTERNS:
        for match in pattern.finditer(blob):
            hit = match.group(0)
            if hit.startswith(ALLOWED_PREFIXES):
                continue
            snippet = hit[:24].decode("latin-1")
            problems.append(f"private endpoint pattern in image: {snippet}…")

    if problems:
        print(f"FAIL  {image.name} ({len(blob)} bytes) must not be published:")
        for item in dict.fromkeys(problems):
            print("  -", item)
        return 1

    print(f"PASS  {image.name} ({len(blob)} bytes): no config secret, no private endpoint")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
