# ESP32 firmware (MtpConn) ↔ mock MTProxy ↔ mock Telegram: plain / dd / ee, + پینگ
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_server, mock_mtproxy as MM, run_e2e
orig = mock_server.Mock
SECS = {"plain": "00112233445566778899aabbccddeeff", "dd": "dd00112233445566778899aabbccddeeff", "ee": "ee00112233445566778899aabbccddeeff" + "www.google.com".encode().hex()}
cur = {}
class M2(orig):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        p = MM.MockMtProxy(SECS[cur["k"]], self.port); cur["p"] = p
        os.environ["MTP_PORT"] = str(p.port); os.environ["MTP_SECRET"] = SECS[cur["k"]]
mock_server.Mock = M2
res = []
for k in SECS:
    cur["k"] = k; os.environ["MTP_PING"] = "1"
    ok, r, sends = run_e2e.check("firmware via MTProxy " + k, cap=5, rounds=1, per=15)
    import subprocess
    res.append(ok)
    print("   handshakes at mock proxy:", cur["p"].ok_handshakes)
print("ALL OK" if all(res) else "FAILED", res)
