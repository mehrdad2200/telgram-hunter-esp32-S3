# Architecture

<img src="img/architecture.png" width="900">

## Components

| Component | Where | Role |
|---|---|---|
| **Web server + page** | `app.h` | Settings page (single PROGMEM HTML with a `%CFG%` JSON placeholder), JSON-less text endpoints, Basic auth |
| **Hunter task** | `hunter.h`, `hunt_util.h` | Runs rounds on core 1 |
| **Bot task** | `app.h`, `bot.h`, `botfmt.h` | Telegram bot on core 0 |
| **MTProto client** | `mtproto.h`, `mtp.h`, `mtauth.h`, `tl*.h` | Auth key, encryption, RPC |
| **Transports** | `socks5.h`, `mtp.h` | plain TCP, SOCKS5, MTProto proxy (plain/dd/ee) |
| **Proxy pool** | `app.h` | collect, ping, rank, pin, mark-bad, refresh |
| **Store** | `app.h`, `hunt_util.h` | config + session, `have.bin`, counters on LittleFS/FATFS |
| **PC app** | `esp32_manager.py` | Telethon login, picks chats, pushes cfg/session/index |

## A hunting round

```
for each source:
    watermark = stored last-seen message id (key w<src>_<per>_<kinds>_<gen>)
    page through history(src, newer than watermark, up to `per`)
        adaptive page size: shrinks on GUNZIP_FAIL / low heap
        for each audio message:
            key = hash(file identity)
            if key in index or already queued: skip
            queue candidate
            if queue == 25 (HK_BATCH): flush()        # constant memory
    commit watermark only if the round finished cleanly
flush(): for each candidate → build caption (template, strip rules, number)
         → messages.sendMedia by server-side file reference → add key to index
stop when `cap` reached
```

Key points:

* **No payload transfer.** Only references/metadata are exchanged.
* **Batching.** `HK_BATCH=25` bounds memory regardless of `per`/`cap`.
* **Watermark per source** keeps later rounds to seconds; bumping the *generation* (`wgen`) on reindex forces a full re-scan.
* **Permission errors** (`CHAT_ADMIN_REQUIRED`, `CHAT_WRITE_FORBIDDEN`, `CHANNEL_PRIVATE`, banned…) abort the round immediately with a clear note instead of spamming errors.
* **Link failures** call `markBad(proxy)`; if fewer than 3 healthy proxies remain a pool refresh is triggered; a round that failed on the link and added nothing is retried after 90 s.

## MTProto client

* Abridged transport, MTProto 2.0, AES-256-IGE, SHA-256 msg keys.
* DH key exchange with RSA public key fingerprint matching (`rsa_keys.h`).
* TL (de)serialisation from generated tables (layer 233; `dev/gen_schema.py`).
* gzip_packed responses handled by a small inflate (`inflate.h`).
* Proxy support: MTProto proxy secrets (plain / `dd` / `ee` Fake-TLS) and SOCKS5.

## Storage layout (flash data partition)

| File | Content |
|---|---|
| `cfg.txt` | settings **and the Telegram session** |
| `have.bin` | 16-byte header + 4 bytes per indexed song |
| `botkey.bin` | the bot's own MTProto auth key |
| `owner.txt` | paired bot owner |
| `pings.txt`, `pool.txt`, `pin.txt` | proxy ping cache, collected pool, pinned proxy |
| `dialogs.txt` | cached chat list |
| `hist.txt`, `rounds.txt`, `state.txt` | recent additions, round history, counters (watermarks, internet usage) |

## Memory notes

* Internal RAM is the scarce resource (~340 KB total). Large buffers use PSRAM.
* Without PSRAM the firmware still shrinks pages but headroom is thin — use an N16R8/N8R8.

## HTTP endpoints (all behind Basic auth)

`/` page · `/status` · `/sys` · `/pair` · `/pings` · `/dialogs` · `POST /power /run /stop /refdlg /usepx /pool /ping /bottest /botunpair /index /reindex /save /wifi /upload` · `/api/ping` (unauthenticated, returns `TGH1 2.0`).

## Testing strategy

The same headers compile on a PC via `portable.h`; `dev/` contains a mock Telegram server (MTProto, with DH/IGE), a mock MTProxy, and scenarios (`scenario.py`) executed by `run_e2e.py`. A Python oracle (`oracle.py`) cross-checks the crypto and framing.
