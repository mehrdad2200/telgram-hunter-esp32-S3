# Troubleshooting

First: **copy the live log** (page → *Copy*) and read the last 30 lines. Most problems explain themselves there.

## Build / upload

| Symptom | Cause / fix |
|---|---|
| `quad_psram: PSRAM chip is not connected` at boot | Tools → PSRAM must be **OPI PSRAM** on N16R8 |
| Sketch too big | Partition must be "16M Flash (3MB APP/9.9MB FATFS)" |
| Upload fails | Hold **BOOT**, tap **RST**, release BOOT; use the *COM/UART* USB port; lower upload speed |
| Nothing on Serial | Enable *USB CDC On Boot* when using the native USB port, baud 115200 |

## Storage

| Symptom | Fix |
|---|---|
| `Corrupted dir pair`, `storage: 0 / 0 KB` | First boot on a fresh FATFS partition formats it automatically; reboot once. Confirm line `storage: N / 10112 KB used` |
| `no config — send the session from the PC app first` | Normal on first boot. Send settings from `esp32_manager.py` |

## Telegram

| Log / symptom | Meaning |
|---|---|
| `CHAT_ADMIN_REQUIRED` | Your account is not admin (with *post messages*) in the destination |
| `CHANNEL_PRIVATE` | Account is not a member of that source/destination |
| `GUNZIP_FAIL` | Memory pressure while inflating; enable OPI PSRAM (firmware also auto-shrinks pages) |
| `connection lost, reconnecting` repeating | The proxy accepts the TCP connection but never answers. The pool marks it bad and switches; press *Update ping* or wait 1–2 min |
| `network trouble → retry in 90 s` | Link dropped mid-round and nothing was added; it retries by itself |
| Round says `scanned 0 · new 0 (only newer than last visit)` | Normal — watermark mode; nothing new since last visit |
| Index keeps growing but songs repeat | Destination changed or songs deleted → *Rebuild index* |

## Proxies

* Press **Update ping** to re-test; **Auto** to un-pin.
* If everything is ✘, check your own internet; then *Refresh pool* (fetches GitHub lists — GitHub itself must be reachable).
* Add your own proxy lines (one per line) in *Proxy → manual*.

## Wi-Fi

* ESP32 supports **2.4 GHz** only.
* If the page isn't reachable at `tg-hunter.local`, use the IP from the router/serial.
* Join `TG-Hunter-Setup` (pass `12345678`) at `192.168.4.1` to re-enter credentials.

## The chip is hot

`temperatureRead()` of 85–95 °C is common for a Wi-Fi-always-on ESP32-S3 inside a case (limit ≈ 125 °C). To cool it:

* Put a small **aluminium heat-sink on the metal shield** with thermal tape. Keep it **off the antenna** — the PCB trace antenna sits at the end of the module (the part without metal); metal over it kills Wi-Fi range. A 40×40 mm sink is bigger than the shield; use ≤ 20×20 mm or position it flush with the shield's edge farthest from the antenna.
* Optionally a 5 V 30/40 mm fan 5–10 mm above the sink, wired to **5V and GND pins** (never a GPIO).
* Keep the board in open air, away from the router.
* The firmware already runs the CPU at 160 MHz.

## Still stuck?

Open an issue with: board + core version, Tools settings, the copied log, and what you expected. **Remove tokens, API hash, IP/Wi-Fi names if you consider them private.**
