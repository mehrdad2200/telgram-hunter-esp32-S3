<div align="center">

<img src="docs/img/bot_cover.png" alt="TG Hunter ESP32" width="720">

# TG Hunter ESP32

**A tiny always-on Telegram music hunter that runs on a $5 ESP32-S3 — no PC, no server.**

It watches the Telegram channels and groups you choose, finds songs that are *not yet* in your own channel, and adds them with clean numbered captions. A phone-friendly settings page and a Telegram bot control everything.

![platform](https://img.shields.io/badge/platform-ESP32--S3-blue)
![framework](https://img.shields.io/badge/framework-Arduino-00979D)
![protocol](https://img.shields.io/badge/Telegram-MTProto%202.0-2CA5E0)
![license](https://img.shields.io/badge/license-MIT-green)

</div>

> **Language note.** The documentation is in English. The on-device web page and the bot messages are in **Persian (RTL)**, the author's native language and the main audience. The UI strings are plain text in `tg_hunter_esp32/app.h`, `botfmt.h` and `hunter.h`, so translating them is a find-and-replace job — contributions are welcome (see [CONTRIBUTING](CONTRIBUTING.md)).
> A Persian quick-start is in [`docs/README.fa.md`](docs/README.fa.md).

---

## Table of contents

1. [What it does](#what-it-does)
2. [Screenshots](#screenshots)
3. [How it works](#how-it-works)
4. [What you need](#what-you-need)
5. [Quick start](#quick-start)
6. [Using it](#using-it)
7. [Telegram bot](#telegram-bot)
8. [Proxies (for filtered networks)](#proxies-for-filtered-networks)
9. [Resource usage](#resource-usage)
10. [Settings reference](#settings-reference)
11. [Project layout](#project-layout)
12. [Testing](#testing)
13. [Security notes](#security-notes)
14. [Troubleshooting](#troubleshooting)
15. [Roadmap](#roadmap)
16. [Legal / disclaimer](#legal--disclaimer)
17. [License](#license)

---

## What it does

* **Hunts music automatically.** Every *N* minutes it reads the newest posts of your source channels/groups, picks audio files, and skips anything already in your destination channel.
* **No downloading, no uploading.** Songs are added by Telegram *server-side reference* (like "forward without author"), so the ESP32 only moves a few kilobytes per song. A whole day typically costs a few megabytes of internet.
* **Never repeats a song.** A compact on-device index (`have.bin`, ≈ 13 bytes per song) remembers what the destination already contains.
* **Fast rounds.** A per-source *watermark* means that after the first big scan each source is only checked for posts newer than the last visit — a round over dozens of sources takes seconds.
* **Numbered captions** from a template (`{n} {performer} {title} {duration} {size} {tag}`), with link / @mention / hashtag stripping and find-and-replace rules.
* **One ON/OFF switch** on the page; a green dot shows a round is running; a **Start now** button ignores the schedule.
* **Built-in Telegram bot** that runs on the ESP32 itself (its own MTProto link): status, run/stop, proxies, log, notifications, daily report, watchdog.
* **Works on filtered networks.** Telegram connects through **MTProto proxies** (plain / `dd` / `ee` Fake-TLS) or **SOCKS5**. The ESP keeps its own *proxy pool*: it fetches public lists from GitHub, pings them, ranks them, switches automatically when one dies, and refreshes the lists when too few are healthy.
* **Light.** CPU capped at 160 MHz; sending is batched (25 songs at a time) so memory stays flat even with `per=5000 / cap=200`.
* **System card** with flash/index usage, RAM, PSRAM, chip temperature, uptime, Wi-Fi signal and internet usage (today / total / since boot).

## Screenshots

> All screenshots use fictional channel names and sample data.

| Dark (desktop) | Light (desktop) |
|---|---|
| <img src="docs/img/ui-dark-desktop.png" width="480"> | <img src="docs/img/ui-light-desktop.png" width="480"> |

| Mobile | Channel picker | Proxy tile | Bot |
|---|---|---|---|
| <img src="docs/img/ui-dark-mobile.png" width="170"> | <img src="docs/img/ui-channel-picker.png" width="170"> | <img src="docs/img/ui-proxy-sheet.png" width="170"> | <img src="docs/img/bot-chat.png" width="170"> |

The page is made of **equal-size collapsed tiles**: tap one and its settings open as a sheet. Tiles: *Source & destination · Schedule · Caption · Proxy · Bot · Network & account*.

## How it works

<img src="docs/img/architecture.png" alt="Architecture" width="900">

1. **Once**, on a PC, you sign in to Telegram with the companion app (`esp32_manager.py`). It produces a *session string* and pushes it, with your settings and (optionally) an index file, to the ESP32 over your LAN.
2. From then on the ESP32 is self-sufficient. A **hunter task** (core 1) runs rounds; a **bot task** (core 0) serves your phone; the **web server** serves the page.
3. Telegram traffic uses a custom **MTProto 2.0 client written for the ESP32** (abridged transport, AES-IGE, DH key exchange, layer-233 schema tables), tunnelled through an MTProto proxy or SOCKS5 when needed.
4. State (config + session, index, bot key, ping cache, history, counters) lives on flash (LittleFS/FATFS).

More detail: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## What you need

| Item | Notes |
|---|---|
| **ESP32-S3 board with 16 MB flash and 8 MB OPI PSRAM** | Developed on the *ESP32-S3-N16R8*. Other S3 boards work if they have PSRAM; see [INSTALL](docs/INSTALL.md). |
| 5 V USB power | A phone charger (≥ 1 A) is fine. |
| Wi-Fi (2.4 GHz) | The ESP32 needs internet access. |
| Arduino IDE 2.x + **esp32 core 3.x** | No extra libraries — only what ships with the core. |
| Telegram **API id + API hash** | <https://my.telegram.org> → *API development tools*. |
| A **bot token** (optional) | From [@BotFather](https://t.me/BotFather), to control it from your phone. |
| A PC with Python 3.9+ (one time) | For `esp32_manager.py` (sign-in + pushing the session). |
| A destination **channel where your account is admin** | With *post messages* permission. |

## Quick start

> Full steps: [`docs/INSTALL.md`](docs/INSTALL.md). A printable one-page PDF (Persian) is in [`docs/TG_Hunter_Install_Guide.pdf`](docs/TG_Hunter_Install_Guide.pdf).

**1. Flash the firmware**

* Arduino IDE → *Tools* →
  * Board: **ESP32S3 Dev Module**
  * **PSRAM: OPI PSRAM** (for N16R8)
  * **Flash Size: 16MB**
  * **Partition Scheme: "16M Flash (3MB APP/9.9MB FATFS)"**
* Open `tg_hunter_esp32/tg_hunter_esp32.ino`.
* **Change the web password** at the top of `app.h` (`WEB_PASS`, default `1234`). Optionally set `WIFI_SSID` / `WIFI_PASS`, or leave them empty (step 2).
* Upload.

**2. Connect it to Wi-Fi**

* If Wi-Fi is empty/fails, the ESP32 opens an access point **`TG-Hunter-Setup`** (password `12345678`). Join it, open `http://192.168.4.1`, log in (`admin` / your web password) and fill *Network & account → Wi-Fi*. It restarts and joins your network.
* Afterwards open **`http://tg-hunter.local`** (or the IP in the serial monitor / your router).

**3. Sign in to Telegram (one time, on the PC)**

```bash
pip install PyQt6 telethon pysocks cryptography
# optional: pip install PyQt6-WebEngine qrcode
python esp32_manager.py
```

Enter API id / hash / phone → code (→ 2FA password) → choose sources & destination → **Send to ESP32**.

**4. Turn it on**

Open the page, flip the switch to **ON**, press **Start now**, watch the live log. You can switch the PC off.

## Using it

* **Switch (top)** — master ON/OFF. OFF stops the current round and the schedule.
* **Green dot** — a round is running right now.
* **Start now** — shown when ON and Telegram is connected; runs a round immediately.
* **Source & destination** — pick sources (many) and one destination from your chat list. *⟳ chat list* refreshes it from Telegram.
* **Schedule** — every *N* minutes, add up to *cap* per round, examine up to *per* messages per source, start number, delay between sends. Defaults: 30 min · cap 200 · per 5000.
* **Caption** — none / edit / keep original / template; strip links, @mentions, hashtags; replacement rules; prefix/suffix.
* **Proxy** — automatic pool from GitHub (default) or your own list; ping table, pin one, refresh.
* **Bot** — enable, token, API hash, notification level (all / important / off), test message, un-pair.
* **Network & account** — Wi-Fi, API id, timezone offset, session & index (rebuild).
* **Live log** — coloured and copyable (*Copy*) — paste it into an issue if something is wrong.

Dates are shown in the **Jalali (Persian) calendar** and **Tehran time** by default; change the UTC offset (`tz`, minutes) in *Network & account*.

## Telegram bot

1. Create a bot with @BotFather and copy the token.
2. Paste token + API hash on the page → *Save*. The page shows a pairing command such as `/start 482913` (refreshes live).
3. Send that command to your bot. You are now the owner; nobody else can control it.

A small, collapsed keyboard is attached (*Status · Run · ON/OFF · Proxy · Log · Help*). Commands: `/status /stats [h] /last [n] /run /stop /enable /disable /toggle /proxies /use <n> /auto /pool /ping /settings /set /notify /sources /chats /refreshchats /addsrc /setdst /delsrc /log /restart /unpair /help`. See [`docs/BOT.md`](docs/BOT.md).

The bot also sends a boot notice, round results, permission/network problems, a daily report, and a watchdog alert if the link stays down.

## Proxies (for filtered networks)

If Telegram is blocked where you live, keep the proxy pool on (default):

* **Sources** are raw GitHub text files with `tg://proxy?...`, `https://t.me/proxy?...`, `host:port:secret` or SOCKS5 lines. Defaults are built in; add your own on the Proxy tile.
* The ESP32 **pings** candidates (real MTProto handshake), keeps the healthiest **N** (10–20), re-tests periodically, **switches** when a link stops answering, and **fetches new lists** when fewer than 3 are healthy.
* Supported: MTProto plain, `dd` (padded) and `ee` (Fake-TLS) secrets, and SOCKS5.
* `mtproxy.py` is the same collector/tester in Python (used by the PC app and tests).

> ⚠️ Public proxies are run by strangers. MTProto traffic is encrypted end-to-end with Telegram, so a proxy can't read it, but it can drop or delay it. The pool exists to cope with that.

## Resource usage

| Resource | Typical |
|---|---|
| Internet | ≈ 5–10 MB/day for a few dozen sources (references only, no media) |
| Internal RAM | ~130 KB free of ~340 KB, minimum ~100 KB |
| PSRAM | almost untouched |
| Flash | ≈ 13 bytes per song in the index → 1 million songs ≈ 13 MB |
| Chip temperature | 60–95 °C depending on enclosure — see [cooling tips](docs/TROUBLESHOOTING.md#the-chip-is-hot) |
| Power | ~0.5 W |

## Settings reference

All settings live in one config file on flash and are edited on the page. Key fields:

| Key | Meaning | Default |
|---|---|---|
| `enabled` | master ON/OFF | 1 |
| `minutes` | minutes between rounds | 30 |
| `cap` | max songs added per round | 200 |
| `per` | max messages examined per source per round | 5000 |
| `start` / `next` | first number / next number for captions | 1 |
| `gap` | delay between sends | 1.5 s |
| `kinds` | which media to hunt | audio |
| `capmode` | `clear` / `edit` / `keep` / `template` | clear |
| `tpl` | caption template | built-in |
| `rules`, `prefix`, `suffix` | replacements / affixes | — |
| `nolinks`, `nomen`, `nohash` | strip links / @mentions / #hashtags | on |
| `pauto`, `ptarget`, `psrc`, `proxies` | proxy pool settings | on, 10, built-in |
| `bot_on`, `bot_token`, `api_hash`, `bot_notify` | bot | off |
| `tz` | UTC offset in minutes | 210 |

## Project layout

```
tg-hunter-esp32/
├── tg_hunter_esp32/          # Arduino sketch (open the .ino)
│   ├── tg_hunter_esp32.ino   #   just includes app.h
│   ├── app.h                 #   web server, page, config, bot glue, system card
│   ├── hunter.h, hunt_util.h #   scan → filter → caption → send rounds
│   ├── mtproto.h, mtp.h, mtauth.h, tl*.h, rsa_keys.h, inflate.h   # MTProto 2.0 client
│   ├── socks5.h              #   SOCKS5 / MTProxy transports
│   ├── bot.h, botfmt.h       #   bot transport + message formatting (Jalali dates)
│   └── portable.h            #   host/ESP abstraction (lets tests run on a PC)
├── esp32_manager.py          # PC companion app (PyQt6 + Telethon)
├── esp32_fonts.py            # embedded Vazirmatn font for the PC app
├── mtproxy.py                # MTProto proxy collector/tester (Python)
├── dev/                      # host-side tests (mock Telegram servers, e2e)
├── docs/                     # install guide, bot, architecture, troubleshooting, images
└── LICENSE
```

## Testing

The protocol code compiles on a PC and is tested against mock Telegram servers:

```bash
cd dev
g++ -std=c++17 -O1 -w -I. host_test.cpp -o host_test -lcrypto
python3 run_e2e.py        # end-to-end hunting scenarios (also run with -DHK_BATCH=2)
python3 test_fw_mtp.py    # MTProto framing/crypto vs. a Python oracle
python3 test_bot.py       # bot commands
python3 test_mtproxy.py   # proxy handshake variants
```

Syntax-check the sketch without hardware:

```bash
g++ -std=c++17 -fsyntax-only -w -DARDUINO -Idev/stubs -Itg_hunter_esp32 -x c++ tg_hunter_esp32/tg_hunter_esp32.ino
```

> Host tests use mocks. The author ran the firmware on a real ESP32-S3-N16R8, but your Telegram account, network and proxies are the real test — please report issues.

## Security notes

* The **Telegram session** (full account access!) is stored in `cfg.txt` on the ESP32's flash. **Change `WEB_PASS`**, never expose port 80 to the internet, and treat the device like a logged-in phone.
* The page uses HTTP Basic auth over plain HTTP — keep it on your LAN.
* Never commit `cfg.txt`, session files, `have.bin`, tokens or your Wi-Fi password. The included `.gitignore` covers the usual names.
* If a bot token or `api_hash` leaks, revoke it (`/revoke` in @BotFather; regenerate at my.telegram.org).
* More: [`SECURITY.md`](SECURITY.md).

## Troubleshooting

Short list — the full one is in [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md):

* `quad_psram: PSRAM chip is not connected` → set **PSRAM = OPI** (N16R8), not QSPI.
* `CHAT_ADMIN_REQUIRED` → your account must be an **admin with post permission** in the destination.
* `GUNZIP_FAIL` / low heap → enable OPI PSRAM; the firmware also shrinks pages automatically.
* "connection lost, reconnecting" loop → the proxy accepts connections but doesn't answer; the pool will switch — press *Update ping* or wait.
* `storage 0/0 KB` / `Corrupted dir pair` → choose the FATFS partition scheme; the first boot formats it.
* Chip ~90 °C → heat-sink on the metal shield (keep metal away from the antenna!) and/or a 5 V fan.

## Roadmap

* [ ] English UI language switch (strings are already centralised)
* [ ] Captive-portal Wi-Fi setup
* [ ] HTTPS for the settings page
* [ ] Optional low-power Wi-Fi mode between rounds
* [ ] More media kinds (voice, video)

## Legal / disclaimer

This project is not affiliated with, endorsed by, or sponsored by Telegram. Use it only with content you have the right to share, and respect the Telegram Terms of Service, API terms and the copyright law of your country. You are responsible for what you add to your channels. The software is provided *as is*, without warranty.

## License

[MIT](LICENSE) — © 2026 the TG Hunter ESP32 contributors.
