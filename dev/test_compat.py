"""Compat tests: (1) hash + norm equivalence C++ vs Python app regexp, (2) have.bin exported by the PC tool (built from the REAL app msg_keys) works in firmware."""
import subprocess, sys, os, re, types
sys.path.insert(0, os.path.dirname(__file__)); sys.path.insert(0, os.path.dirname(os.path.dirname(__file__)))
import export_for_esp32 as ex, scenario, mock_server, oracle
# (1)
samples = ["Hello World", "Ünïcode Café", "مهسا امینی", "آهنگ نو (۱۴۰۵)", "Привет Мир", "a_b-c.d!e", "DUP  song!", "dup artist", "Artist X - Track Y", "  spaces   ", "ΑΒΓ αβγ", "日本語 テスト", "x‌y نیم‌فاصله", "emoji 🎵 test", "عَلَى harakat", "ÀÉÎÕÜ", "tatweel ـ ـ"]
out = subprocess.run(["./host_test", "keys", "x"], input="\n".join(samples) + "\n", capture_output=True, text=True).stdout.splitlines()
bad = 0
for s, line in zip(samples, out):
    h, n = line.split("\t", 1) if "\t" in line else (line, "")
    pn = re.sub(r"[\W_]+", "", s.lower())
    if int(h) != ex.hk_hash(s) or n != pn:
        bad += 1; print("DIFF", repr(s), "cpp:", h, repr(n), "py:", ex.hk_hash(s), repr(pn))
print("hash/norm samples:", len(samples), "diffs:", bad)
# (2) real app msg_keys on dest messages → exporter → firmware
sys.path.insert(0, os.path.join(oracle.PROJ, "tests"))
import stubs; stubs.PREFIXES = ("PyQt6", "winsound", "winreg", "qrcode", "PIL"); stubs.install()
sys.path.insert(0, oracle.PROJ)
from telegram_manager.tools import msg_keys
dest = scenario.build()[900]; keys = {}
for m in dest:
    for k in msg_keys(m): keys.setdefault(k, m.id)
blob = ex.keys_to_have(keys, max(m.id for m in dest)); open("/tmp/have.bin", "wb").write(blob)
print("exported keys:", sorted(keys)[:6], "... have.bin keys:", (len(blob) - 16) // 4)
data = scenario.build(); srv = mock_server.Mock(data); pport, ps = mock_server.socks_proxy("u", "p")
open("/tmp/tpl.txt", "w", encoding="utf-8").write("● {n}\n{title}")
r = subprocess.run(["./host_test", str(pport), str(srv.port), srv.auth_key.hex(), "u", "p", "0", "15", "10", "0", "1", "/tmp/tpl.txt", "2", "0", "20", "/tmp/have.bin"], capture_output=True, text=True, timeout=60)
print("\n".join(l for l in r.stdout.splitlines() if l.startswith("RESULT")))
print("requests:", srv.requests)
