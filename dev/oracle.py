"""Run the REAL app code (a_auto_cycle) on scenario data with a fake client → expected sends. Optionally patch the phase-2 dedupe quirk."""
import asyncio, os, shutil, sys, types, re, tempfile, json
sys.path.insert(0, os.path.dirname(__file__))
import scenario

PROJ = "/home/claude/proj/telegram_manager_project"

def run(kinds="audio", per=15, cap=10, nxt=0, start=1, tpl="", patch=False, tag="@MyMusic", title="My Music"):
    work = tempfile.mkdtemp()
    dst = os.path.join(work, "p"); shutil.copytree(PROJ, dst, ignore=shutil.ignore_patterns("__pycache__", "tests"))
    if patch:
        f = os.path.join(dst, "telegram_manager", "music.py"); s = open(f, encoding="utf-8").read()
        s2 = s.replace("if sk and (sk in have or sk in seen_new):", "if sk and (sk in have or sk in seen_song):").replace("            if sk:\n                seen_new.add(sk)", "            if sk:\n                seen_song.add(sk)").replace("        final = []\n", "        final = []\n        seen_song = set()\n")
        assert s2 != s; open(f, "w", encoding="utf-8").write(s2)
    sys.path.insert(0, dst); sys.path.insert(0, os.path.join(PROJ, "tests"))
    for k in [k for k in sys.modules if k.startswith("telegram_manager")]: del sys.modules[k]
    import stubs
    stubs.PREFIXES = ("PyQt6", "winsound", "winreg", "qrcode", "PIL")
    stubs.install()
    from telegram_manager import move_adv as ma, music as mu, tools, tg_core
    data = scenario.build()
    sent = []
    class C:
        def iter_messages(self, ent, **kw):
            data_ = list(data[ent]); mn = kw.get("min_id") or 0
            data_ = [m for m in data_ if m.id > mn]
            async def g():
                for m in data_[:kw.get("limit") or None]: yield m
            return g()
        async def send_file(self, ent, media, caption=None, **kw): sent.append((media.document.id if getattr(media, "document", None) else media.photo.id, caption))
    tg_core.TG.client = C(); mu.TG = ma.TG = tg_core.TG; tools.TG = tg_core.TG
    for m_ in (mu, ma): m_.st.SIG = types.SimpleNamespace(progress=types.SimpleNamespace(emit=lambda *a: None))
    mu.utils.get_display_name = lambda e: title
    mu.dx_pid = tools.dx_pid = lambda e: "T"
    tools.DX.save = classmethod(lambda c: None)
    tools.DX.loaded = True; tools.DX.data = {}
    _s = asyncio.sleep; ma.asyncio = types.SimpleNamespace(sleep=lambda *_: _s(0))
    tools.asyncio = types.SimpleNamespace(sleep=lambda *_: _s(0), Semaphore=asyncio.Semaphore, gather=asyncio.gather, get_event_loop=asyncio.get_event_loop)
    mu.asyncio = tools.asyncio if False else asyncio
    dent = types.SimpleNamespace(username=tag.lstrip("@"), title=title)
    job = {"srcs": [{"name": "S1", "entity": 101}, {"name": "S2", "entity": 102}], "dsts": [{"name": "T", "entity": 900}],
           "tpl": tpl, "start": start, "tags": "off", "per": per, "cap": cap, "kinds": kinds, "next": nxt}
    # destination entity must expose .username for chan_tag; the fake client keys on ids, so wrap
    class E(int):
        username = tag.lstrip("@")
    job["dsts"][0]["entity"] = E(900)
    job["srcs"] = [{"name": "S1", "entity": 101}, {"name": "S2", "entity": 102}]
    r = asyncio.run(ma.a_auto_cycle(job))
    return sent, r

if __name__ == "__main__":
    for patch in (False, True):
        sent, r = run(patch=patch)
        print("PATCHED" if patch else "ORIGINAL", r)
        for s in sent: print("  ", s[0], repr(s[1]))
