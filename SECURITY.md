# Security policy

## What is sensitive

| Item | Why |
|---|---|
| Telegram **session** (inside `cfg.txt` on the ESP32 and in the PC app config) | Full access to the Telegram account |
| `api_id` / `api_hash` | Identify your API app; revoke if leaked |
| **Bot token** | Full control of the bot |
| Web page password (`WEB_PASS`) | Controls the device |
| Wi-Fi credentials | Network access |
| `have.bin`, `cfg.txt` | Reveal your channels and settings |

## Hardening checklist

* Change `WEB_PASS` before flashing. Don't keep `1234`.
* Keep the device on your LAN only; never forward port 80 to the internet. The page uses HTTP Basic auth without TLS.
* Use a **dedicated Telegram account** for the device if you can.
* If you lose the device: terminate its session in Telegram → *Settings → Devices*.
* If a token leaks: `/revoke` in @BotFather; regenerate `api_hash` at my.telegram.org.
* Public proxies are untrusted network paths. MTProto encrypts payloads end-to-end with Telegram, but a proxy can observe metadata (that you use Telegram, volumes, timing).

## Known limitations

* No HTTPS for the settings page.
* The default setup access point password (`12345678`) is public; it only appears when Wi-Fi is missing or fails, and the page behind it still requires the Basic-auth login.
* The session is stored unencrypted on flash.

## Reporting a vulnerability

Please do **not** open a public issue for security problems. Use GitHub's *"Report a vulnerability"* (Security tab) on the repository, or contact the maintainer privately. Include steps to reproduce and impact. You will get a reply as soon as possible.
