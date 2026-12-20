import subprocess, sys, os, json, re
sys.path.insert(0, os.path.dirname(__file__))
import scenario, mock_server, oracle

DEFAULT_TPL = "● {n}\n\n   | Band: {performer}\n   | Title: {title}\n   | Duration: {duration}\n   | Size: {size}\n\n\U0001F194 {tag}"

def run_case(name, kinds="audio", gz=True, srv_skew=0, per=15, cap=10, nxt=0, start=1, tpl="", skew=0, page=20, flood=False, user="u", pw="p", rounds=2):
    data = scenario.build()
    srv = mock_server.Mock(data, flood_first_send=flood, force_gzip=gz); srv.time_skew = srv_skew
    pport, pstats = mock_server.socks_proxy(user, pw)
    open("/tmp/tpl.txt", "w", encoding="utf-8").write(tpl or DEFAULT_TPL)
    out = subprocess.run(["./host_test", str(pport), str(srv.port), srv.auth_key.hex(), user, pw, "1" if kinds == "all" else "0", str(per), str(cap), str(nxt), str(start), "/tmp/tpl.txt", str(rounds), str(skew), str(page)],
                         capture_output=True, text=True, timeout=120)
    sends = []
    for r in srv.sends:
        md = getattr(r, "media", None)
        mid = md.id.id if md is not None else None
        sends.append((mid, r.message))
    exp, res = oracle.run(kinds=kinds, per=per, cap=cap, nxt=nxt, start=start, tpl=tpl, patch=True)
    return out, srv, pstats, sends, exp



def check(name, **kw):
    out, srv, pstats, sends, exp = run_case(name, **kw)
    print("=== %s" % name)
    results = [l for l in out.stdout.splitlines() if l.startswith("RESULT")]
    for l in out.stdout.splitlines():
        if l.startswith(("LOG", "MT", "SLEPT", "PING")): print("  ", l)
    for l in results: print("  ", l)
    if out.returncode: print("EXIT", out.returncode, out.stderr[:500])
    n_exp = len(exp)
    ok = sends[:n_exp] == exp and len(sends) == n_exp
    print("   sends:", len(sends), "expected:", n_exp, "MATCH" if ok else "MISMATCH")
    if not ok:
        for a, b in zip(sends, exp + [None] * 10): print("    got", a, "\n    exp", b)
    print("   bad_time notifications:", srv.bad_time); print("   proxy:", pstats, "server errors:", srv.errors, "requests:", len(srv.requests), "conns:", srv.conns)
    return ok, results, sends

def check_all():
    out, srv, pstats, sends, exp = run_case("all", kinds="all", cap=10, rounds=1)
    print("=== kinds=all (no oracle: photo + text)")
    for l in out.stdout.splitlines():
        if l.startswith(("RESULT",)): print("  ", l)
    print("   sends:", [(m, c[:20]) for m, c in sends], [type(r).__name__ for r in srv.sends])
    return any(m == 6001 and c == "pic" for m, c in sends) and "SendMessageRequest" in [type(r).__name__ for r in srv.sends]

if __name__ == "__main__":
    oks = []
    oks.append(check("basic audio, per=15 cap=10")[0])
    oks.append(check("cap=2 (one round)", cap=2, rounds=1)[0])
    oks.append(check("next number override 500", nxt=500, rounds=1)[0])
    oks.append(check("small page size=3 (pagination)", page=3)[0])
    oks.append(check("flood wait on first send", flood=True)[0])
    oks.append(check("client clock +5000s (bad_msg_notification)", skew=5000)[0])
    oks.append(check("server clock -9000s, no gzip", srv_skew=-9000, gz=False)[0])
    oks.append(check("per=3 (only newest 3 per source)", per=3, rounds=1)[0])
    oks.append(check_all())
    print("ALL OK" if all(oks) else "SOME FAILED", oks)
