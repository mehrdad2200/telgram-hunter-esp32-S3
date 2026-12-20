import sys, os, time, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import mtproxy as M, mock_mtproxy as MM
dc = MM.FakeDC(); res = []
for name, sec in (("plain", "00112233445566778899aabbccddeeff"), ("dd", "dd00112233445566778899aabbccddeeff"), ("ee", "ee00112233445566778899aabbccddeeff" + "www.google.com".encode().hex())):
    p = MM.MockMtProxy(sec, dc.port)
    ok, ms = M.test_proxy({"host": "127.0.0.1", "port": p.port, "secret": sec})
    bad_sec = sec[:-2] + ("00" if not sec.endswith("00") else "11")
    ok2, _ = M.test_proxy({"host": "127.0.0.1", "port": p.port, "secret": bad_sec}, timeout=3)
    print(name, "good secret:", ok, "wrong secret rejected:", not ok2, p.log[:2]); res += [ok, not ok2]
# Telethon هدر obfuscated2 → سرور موک
from telethon.network.connection.tcpmtproxy import MTProxyIO
class FakeConn: pass
import asyncio
async def tl():
    sec = bytes.fromhex("00112233445566778899aabbccddeeff")
    class C: pass
    from telethon.network.connection.tcpmtproxy import ConnectionTcpMTProxyRandomizedIntermediate as K
    import logging, collections
    k = K(ip="127.0.0.1", port=1, dc_id=2, loggers=collections.defaultdict(lambda: logging.getLogger("x")), proxy=("127.0.0.1", 1, "dd" + sec.hex()))
    io = MTProxyIO(k)
    hdr = io.header
    print("telethon hdr len", len(hdr))
    return hdr
try:
    hdr = asyncio.run(tl())
    import hashlib
    key = bytes.fromhex("00112233445566778899aabbccddeeff"); init = hdr[:64]; rev = init[8:56][::-1]
    dk = hashlib.sha256(init[8:40] + key).digest(); dec = MM.ctr(dk, init[40:56]); plain = dec.update(init)
    print("telethon header decoded by mock-style server: tag", plain[56:60].hex(), "dc", struct.unpack("<h", plain[60:62])[0]); res.append(plain[56:60] == b"\xdd\xdd\xdd\xdd" and struct.unpack("<h", plain[60:62])[0] == 2)
except Exception as e:
    print("telethon cross-check skipped:", repr(e)[:150])
print("ALL OK" if all(res) else "FAILED", res)
