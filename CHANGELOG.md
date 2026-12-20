# Changelog

## 1.0.0 — first public release

* ESP32-S3 firmware with a custom MTProto 2.0 client (abridged, AES-IGE, DH, layer 233).
* Music hunting with per-source watermark, batched sending (25), adaptive page size, numbered captions and caption rules.
* MTProto proxy (plain / dd / ee) and SOCKS5; autonomous proxy pool from GitHub (ping, rank, auto-switch, refresh).
* On-device Telegram bot over its own MTProto link (pairing code, commands, notifications, daily report, watchdog).
* Tile-based settings page: ON/OFF switch, running indicator, *Start now*, copyable live log, system card (flash, index, RAM, PSRAM, temperature, uptime, Wi-Fi, internet usage).
* Jalali dates and Tehran time (configurable offset).
* PC companion app (`esp32_manager.py`) and host-side test-suite.
* Wi-Fi setup access point when no network is configured.
* Large FATFS partition support for ~700 000-song indexes.
