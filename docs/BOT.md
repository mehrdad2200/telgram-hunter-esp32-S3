# Telegram bot

The bot runs **on the ESP32 itself** over its own MTProto connection (with its own auth key). Nothing runs on a server or on your PC.

<img src="img/bot-chat.png" width="300">

## Setup

1. In Telegram open [@BotFather](https://t.me/BotFather) → `/newbot` → copy the token.
2. Optional: `/setuserpic` (use `img/bot_avatar.png`) and `/setdescriptionpic` (use `img/bot_cover.png`, 16:9).
3. On the page: **Bot** tile → enable, paste **token** and **api_hash**, *Save*.
4. The page shows the pairing command, e.g. `/start 482913` (it refreshes itself). Send it to your bot.
5. The bot answers *paired* and shows the keyboard. From now on only you can control it.

To pair a different account use `/unpair` (or *Unpair* on the page) — a new code is generated.

## Keyboard

A small keyboard (6 buttons) is shown after `/start`, `/help` and `/menu`; it collapses after use:

`Status · Run · ON/OFF` / `Proxy · Log · Help`

## Commands

| Command | What it does |
|---|---|
| `/status` | Full status: mode, connection, proxy, last round, index, memory |
| `/stats [hours]` | Statistics for the last N hours (default 12) |
| `/last [n]` | Last N added songs (max 30) |
| `/run` / `/stop` | Start a round now / stop the current round |
| `/enable` `/disable` `/toggle` | Turn the automatic mode on/off |
| `/proxies` | Proxy table with ping and numbers |
| `/use <n>` | Pin proxy number *n* |
| `/auto` | Back to automatic proxy choice (best ping) |
| `/ping` | Re-test all proxies |
| `/pool` | Fetch fresh proxy lists from GitHub now |
| `/settings` | Show current settings |
| `/set <key> <value>` | Change a setting (see `/settings`) |
| `/notify all\|important\|off` | Notification level |
| `/sources` | List sources |
| `/chats`, `/refreshchats` | Show / refresh the chat list |
| `/addsrc <n>` / `/delsrc <n>` | Add a source from the chat list / remove source number *n* |
| `/setdst <n>` | Set destination from the chat list |
| `/log [n]` | Last N log lines (max 40) |
| `/restart` | Reboot the ESP32 |
| `/unpair` | Detach the owner |
| `/help` | Command list |

## Notifications

* Boot notice (with reason and IP)
* Round results (`+150`, numbers range)
* Problems: missing admin rights, network trouble
* Daily report
* Watchdog: if the link stays down for a long time

Level `important` keeps only problems and daily report; `off` silences everything.

## How it survives bad proxies

The bot has its own connection. If sending or pinging fails it marks its proxy as bad, picks the next healthy one and reconnects, so a dead proxy never leaves the bot silent for long.

## Troubleshooting

| Symptom | Fix |
|---|---|
| Bot shows *online* on the page but ignores commands | wait ~1 min (reconnect) or press *Update ping*; make sure token/api_hash are correct |
| `/start code` is rejected | code changed after re-pairing — read the current one on the page |
| No keyboard | send `/menu` |
| Messages not in your language | UI strings are Persian; see CONTRIBUTING for translating |
