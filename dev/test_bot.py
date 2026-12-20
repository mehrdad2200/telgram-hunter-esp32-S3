import os, subprocess, sys, time, threading
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_bot as MB
MB.write_header()
r = subprocess.run("g++ -std=c++17 -O1 -w -I. bot_test.cpp -o bot_test -lcrypto", shell=True, capture_output=True, text=True)
if r.returncode: print(r.stderr[:3000]); sys.exit(1)
bot = MB.MockBot()
p = subprocess.Popen(["./bot_test", str(bot.port)], stdout=subprocess.PIPE, text=True, bufsize=1)
lines = []
def rd():
    for l in p.stdout: lines.append(l.strip()); print("  C++:", l.strip())
threading.Thread(target=rd, daemon=True).start()
def wait(s, t=30):
    t0 = time.time()
    while time.time() - t0 < t:
        if any(l.startswith(s) for l in lines): return True
        time.sleep(0.05)
    return False
ok = []
ok.append(wait("READY 0")); print("login:", bot.login, "keys made:", bot.keys_made)
bot.inject(555, "/start 123456"); ok.append(wait("SENT"))
bot.inject(555, "سلام وضعیت", short=True); time.sleep(1.2)
bot.inject(555, "/quit"); ok.append(wait("RECONNECT"))
ok.append(wait("READY 1")); bot.inject(555, "again"); time.sleep(1.2); bot.inject(555, "/quit"); ok.append(wait("DONE"))
p.wait(timeout=10)
print("sent:", bot.sent); print("errors:", bot.errors, "keys_made:", bot.keys_made)
good = (ok and all(ok) and bot.keys_made == 1 and len(bot.sent) == 3 and bot.sent[0]["hash"] == 4242 and bot.sent[0]["kb"] == [["📊 وضعیت", "▶️ اجرا"], ["⚙️ تنظیمات"]]
        and bot.sent[1]["text"] == "echo:سلام وضعیت" and bot.sent[1]["hash"] == 4242 and not bot.errors and len(bot.login) == 2 and bot.login[0] == (12345, "apihash", "123:TOKEN"))
print("ALL OK" if good else "FAILED", ok)
os.remove("bot_test") if os.path.exists("bot_test") else None
