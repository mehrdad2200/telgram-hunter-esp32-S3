# Installation guide

Estimated time: 20–30 minutes the first time.

## 0. Before you start

| You need | Where to get it |
|---|---|
| ESP32-S3 **N16R8** board (16 MB flash, 8 MB OPI PSRAM) | any electronics shop / marketplace |
| USB-C cable (data, not charge-only) | — |
| Arduino IDE 2.x | <https://www.arduino.cc/en/software> |
| esp32 board package **3.x** (by Espressif) | Arduino IDE → *Boards Manager* → "esp32" |
| Python 3.9+ on a PC | <https://www.python.org> |
| Telegram **API id & API hash** | <https://my.telegram.org> → *API development tools* |
| Bot token (optional) | [@BotFather](https://t.me/BotFather) → `/newbot` |
| A destination channel where **your account is admin** | create one in Telegram, add yourself as admin with *Post messages* |

> **Which board?** The label on the metal shield tells you: `S3-N16R8` = 16 MB flash + 8 MB **OPI** PSRAM. `N8R2`, `N8R8` etc. have less flash/PSRAM — see [Smaller boards](#smaller-boards).

## 1. Arduino IDE settings

*Tools* menu:

| Setting | Value |
|---|---|
| Board | **ESP32S3 Dev Module** |
| PSRAM | **OPI PSRAM** (⚠ *not* "QSPI PSRAM" on N16R8 — it fails with `quad_psram: PSRAM chip is not connected`) |
| Flash Size | **16MB (128Mb)** |
| Partition Scheme | **16M Flash (3MB APP/9.9MB FATFS)** |
| CPU Frequency | any (firmware sets 160 MHz itself) |
| USB CDC On Boot | *Enabled* if you want serial logs over the USB port you use |
| Upload Speed | 921600 (lower if uploads fail) |

Why that partition? Each song costs ≈ 13 bytes in the on-device index. The 9.9 MB data partition holds ~700 000 songs and still leaves room for history and config. The 3 MB app partition is plenty for the 1.6 MB program.

## 2. Configure the sketch

Open `tg_hunter_esp32/tg_hunter_esp32.ino` and look at the top of `app.h`:

```cpp
static const char *WIFI_SSID = "";      // optional
static const char *WIFI_PASS = "";      // optional
static const char *WEB_USER  = "admin"; // page login
static const char *WEB_PASS  = "1234";  // CHANGE THIS
```

* **Change `WEB_PASS`.** The Telegram session is stored on the device.
* Wi-Fi can be left empty and set from the page later.

Click **Upload**.

## 3. Join Wi-Fi

Open the Serial Monitor (115200 baud). You will see either `IP 192.168.x.x` or the setup access point message.

* **Wi-Fi configured in code** → open `http://tg-hunter.local` (or the IP). Windows needs Bonjour/mDNS (included in Windows 10+ and iTunes/Bonjour Print Services on older versions); otherwise use the IP.
* **No Wi-Fi configured** → join the Wi-Fi network **`TG-Hunter-Setup`** (password `12345678`), browse to `http://192.168.4.1`, log in with `admin` and your web password, open **Network & account**, type your Wi-Fi name and password, *Save/Send*. The board restarts and joins your Wi-Fi.

Tip: give the ESP32 a fixed IP in your router (DHCP reservation).

## 4. Sign in to Telegram on the PC

```bash
pip install PyQt6 telethon pysocks cryptography
pip install PyQt6-WebEngine qrcode        # optional (embedded page view, QR login)
python esp32_manager.py
```

1. Enter **api_id** (a number) and **api_hash** (long string). *They are not interchangeable.*
2. Phone number → login code (→ two-step password if enabled). If Telegram is filtered on the PC, set a proxy in the app first.
3. Click **refresh chats**, choose **sources** (channels/groups to read) and the **destination** (your channel).
4. On the *ESP32* tab enter the board's address (`tg-hunter.local` or IP), the web password, your Wi-Fi name/password.
5. Click **Send to ESP32**. This uploads the session, settings and (optionally) an index.

> The session string equals your logged-in account. Don't share or commit it.

## 5. First run

1. Open the page, flip the **switch ON**.
2. The first round builds/uses the destination index and then hunts. Watch the **live log**.
3. (Optional) Bot: see [BOT.md](BOT.md).

First round notes:

* The initial scan of a big channel can take a while (it reads history in pages). Later rounds only look at posts newer than the last visit (watermark) and take seconds.
* If *Rebuild index* is needed (e.g. you deleted songs in the destination), use *Network & account → Rebuild*.

## Smaller boards

| Board | Works? | Settings |
|---|---|---|
| ESP32-S3 N16R8 | ✅ reference | as above |
| ESP32-S3 N8R8 (8 MB flash, OPI) | ✅ | Flash 8MB, partition with ≥ 1.5 MB FATFS (e.g. "8M with spiffs"); index capacity ~ 100–150 k songs |
| ESP32-S3 N8R2 (QSPI 2 MB) | ⚠ may work with smaller pages | PSRAM = QSPI |
| ESP32 classic (no PSRAM) | ⚠ not recommended | page buffers don't fit comfortably |
| ESP32-C3 / C6 | ❌ untested | — |

## Updating

Upload the new sketch with the same Tools settings. Config, session and index stay (they live in the data partition). If you change the partition scheme, flash/format wipes the data and you must send the session again.

## Uninstalling

*Tools → Erase All Flash Before Sketch Upload: Enabled*, then upload any sketch.
