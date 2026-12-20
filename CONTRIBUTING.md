# Contributing

Thanks for helping! Bug reports, translations, docs and code are all welcome.

## Ground rules

* Be kind. Keep issues focused.
* **Never paste secrets** (session, bot token, api_hash, Wi-Fi password) into issues, PRs or screenshots.
* Only discuss/handle content you are allowed to share; see the disclaimer in the README.

## Reporting a bug

Include: board and exact model (e.g. ESP32-S3 N16R8), esp32 core version, Arduino *Tools* settings, firmware version/commit, the **copied live log**, and what you expected.

## Development setup

```bash
# firmware syntax check (no hardware)
g++ -std=c++17 -fsyntax-only -w -DARDUINO -Idev/stubs -Itg_hunter_esp32 -x c++ tg_hunter_esp32/tg_hunter_esp32.ino

# host tests
cd dev
g++ -std=c++17 -O1 -w -I. host_test.cpp -o host_test -lcrypto
python3 run_e2e.py && python3 test_fw_mtp.py && python3 test_bot.py && python3 test_mtproxy.py
```

Requirements for the tests: g++ with OpenSSL headers (`libssl-dev`), Python 3 with `cryptography`.

Before opening a PR: the syntax check and all four test scripts must pass.

## Translating the UI

All user-visible text is inline:

* page: the `PAGE` raw string in `tg_hunter_esp32/app.h`
* bot: `botHelp()`, `botStatus()`, command replies in `app.h`; formatting helpers in `botfmt.h`
* log messages: `hunter.h`, `app.h`

A first goal is an `en`/`fa` switch (`lang` config key). If you start on it, open an issue so we don't duplicate effort. RTL/LTR: the page uses `dir="rtl"`; an English mode needs `dir="ltr"` and mirrored layout.

## Code style

* Keep it dependency-free (only the Arduino-ESP32 core).
* Prefer small, bounded buffers; watch internal RAM (~340 KB). Large buffers → PSRAM.
* Don't block `loop()`; long work belongs in the hunter/bot tasks.
* New settings: add to `Config`, load/save, the page, and (if useful) the bot `/set`.

## Commit messages

Short imperative subject (`Fix watermark commit on partial round`), details in the body if needed.
