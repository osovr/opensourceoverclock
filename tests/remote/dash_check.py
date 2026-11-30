# The phone page in Chromium against a stand-in PC that speaks the current login model (challenge, one-use enrollment code,
# device id + key, 8-digit PIN). Checks behavior, not pictures; pictures of each page go to <out> as well.
# Usage: dash_check.py <source root> <out folder>   (run_dash_check.sh makes the readings files first)
import sys, os, threading, json, hmac, hashlib, binascii, http.server, socketserver, re
root, out = sys.argv[1], sys.argv[2]
page = open(os.path.join(root, "res/dash.html"), "rb").read()
font = open(os.path.join(root, "res/fonts/Jersey25-Regular-subset.ttf"), "rb").read()
live = open(os.path.join(out, "pc0.json"), "rb").read()
_lv = json.loads(live); _lv["scr"] = True; live = json.dumps(_lv).encode()
import io, zlib
from PIL import Image
def _jpg(color):
    im = Image.new("RGB", (640, 360), color)
    for x in range(0, 640, 40): im.paste((255, 255, 255), (x, 0, x + 2, 360))
    b = io.BytesIO(); im.save(b, "JPEG", quality=80); return b.getvalue()
JP = [_jpg((200, 60, 40)), _jpg((40, 90, 220))]
csp = re.search(r'CSP_PAGE "(.*)"', open(os.path.join(root, "src/csp.h")).read()).group(1)
CODE, DID, KEY, PIN = "abcdefghijklmnopqrst", "0a1b2c3d", "mnopqrstuvwxyzabcdefghijkl", "12345678"
FP = "0123456789abcdef" * 4
S = {"scr": "ok", "scrq": [], "scrver": 1, "polls": 0, "deny": False, "badcf": False, "nonces": set(), "enrolled": 0, "ok": 0, "bad": 0, "calls": [], "removed": False, "pins": []}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass
    def send(s, code, body=b"", ctype="application/json", extra=()):
        s.send_response(code); s.send_header("Content-Type", ctype)
        for k, v in extra: s.send_header(k, v)
        s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def auth(s, path, q):
        a = s.headers.get("Authorization", "")
        if not a.startswith("NFT-HMAC "): return False
        i, _, r = a[9:].partition("."); n, _, mac = r.partition(".")
        if S["removed"] or i != DID or n not in S["nonces"]: return False
        S["nonces"].discard(n)
        return hmac.compare_digest(hmac.new(KEY.encode(), ("%s\n%s\n%s?%s" % (n, s.command, path, q)).encode(), hashlib.sha256).hexdigest(), mac)
    def do_GET(s):
        path, _, q = s.path.partition("?")
        if path == "/": return s.send(200, page, "text/html", [("Content-Security-Policy", csp)])
        if path == "/jersey.ttf": return s.send(200, font, "font/ttf")
        if path == "/api/challenge":
            n = binascii.hexlify(os.urandom(16)).decode(); S["nonces"].add(n); return s.send(200, ('{"n":"%s"}' % n).encode())
        if not s.auth(path, q):
            S["bad"] += 1; return s.send(401, b'{"error":"%s"}' % (b"this phone was removed from the PC: scan a new code (key revoked)" if S["removed"] else b"wrong key"))
        S["ok"] += 1; S["calls"].append((s.command, path, q))
        if path == "/api/screen":
            S["scrq"].append(q); qd = dict(kv.split("=") for kv in q.split("&") if "=" in kv)
            if S["scr"] == "locked": return s.send(503, b'{"error":"can\'t capture the screen right now"}')
            if S["scr"] == "off": return s.send(403, b'{"error":"the screen view is off in OSOVR"}')
            mon = int(qd.get("mon", "0")); hsh = str(1000 * S["scrver"] + mon); x = (("X-Screen", "w=640;h=360;hash=%s;mon=%d;n=2;sw=1920;sh=1080" % (hsh, mon)),)
            if qd.get("h") == hsh: return s.send(204, b"", "text/plain", x)
            return s.send(200, JP[mon % 2], "image/jpeg", x)
        body = {"/api/live": live, "/api/cert": b'{"cert":"aa"}', "/api/audit": b'{"ev":[]}', "/api/peers": b'[]', "/api/procs": b'{"procs":[]}'}.get(path)
        if body is None: return s.send(404)
        s.send(200, body)
    def do_POST(s):
        path, _, q = s.path.partition("?")
        if path == "/api/enroll":
            if "t=" in q:   # the phone polls for the PC owner's decision: pending once, then allowed (or denied in the deny scenario)
                S["polls"] += 1
                if S["polls"] < 2: return s.send(202, b'{"pending":true}')
                if S["deny"]: return s.send(403, b'{"error":"the PC owner denied this phone"}')
                m = hmac.new(CODE.encode(), b"nft-enroll-key", hashlib.sha256).digest()
                kx = "".join("%02x" % (ord(KEY[i]) ^ m[i]) for i in range(len(KEY)))
                cf = hmac.new(CODE.encode(), ("nft-enroll-cert:" + FP).encode(), hashlib.sha256).hexdigest()
                if S["badcf"]: cf = "0" * 64
                return s.send(200, ('{"ok":true,"id":"%s","kx":"%s","cert":"%s","cf":"%s"}' % (DID, kx, FP, cf)).encode())
            want = hmac.new(CODE.encode(), b"nft-enroll-proof", hashlib.sha256).hexdigest()
            if S["enrolled"] or ("a=" + want) not in q: return s.send(403, b'{"error":"that code isn\'t valid any more: show a new one on the PC"}')
            S["enrolled"] += 1; S["polls"] = 0
            return s.send(202, b'{"pending":true,"t":"abcdefghijklmnopqrstuvwxyz","m":"4821"}')
        if not s.auth(path, q): S["bad"] += 1; return s.send(401, b'{"error":"wrong key"}')
        m = re.search(r"p=(\d+)", q); S["calls"].append((s.command, path, q))
        if path in ("/api/act", "/api/fan", "/api/pin"):
            S["pins"].append(m.group(1) if m else "")
            if not m: return s.send(403, b'{"error":"pin needed"}')
            if m.group(1) != PIN: return s.send(403, b'{"error":"pin wrong"}')
            return s.send(200, b'{"ok":true}')
        s.send(404)
class TS(socketserver.ThreadingMixIn, http.server.HTTPServer): daemon_threads = True; allow_reuse_address = True
srv = TS(("127.0.0.1", 8790), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
BASE = "http://127.0.0.1:8790/"
fails = []
def check(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)))
    if not ok: fails.append(name)
errors = []
from playwright.sync_api import sync_playwright
with sync_playwright() as p:
    b = p.chromium.launch()
    def newpage(ctx):
        pg = ctx.new_page(); pg.set_default_timeout(4000)
        pg.on("console", lambda m: m.type == "error" and "401" not in m.text and "403" not in m.text and "Failed to load" not in m.text and errors.append(m.text))
        pg.on("pageerror", lambda e, pg=pg: errors.append(str(e) + " | " + str(getattr(e, "stack", ""))[:300] + " @ " + pg.url + " " + str(len(errors)))); return pg
    ctx = b.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2)
    pg = newpage(ctx)
    pg.goto(BASE + "#e=" + CODE); pg.wait_for_timeout(1200)
    check("while waiting, the phone shows the match number", "4821" in pg.inner_text("body"), pg.inner_text("body")[:200])
    pg.wait_for_selector("#cover button:text-is('It matches')", timeout=9000)
    ct = pg.inner_text("#cover"); check("the first connection asks to compare the fingerprint", FP[:16] in ct.replace("\n", "") and "matches" in ct, ct)
    own0 = json.loads(pg.evaluate("localStorage.getItem('osovr.own')")); check("until confirmed, the key is kept but not trusted yet", own0.get("fpOk") is False and own0.get("fp") == FP, own0)
    pg.click("#cover button:text-is('It matches')"); pg.wait_for_timeout(2500)
    own = pg.evaluate("localStorage.getItem('osovr.own')"); o = json.loads(own) if own else {}
    check("the code enrolls this phone", S["enrolled"] == 1 and o.get("id") == DID and o.get("k") == KEY, (S["enrolled"], own))
    check("the address bar no longer holds the code", pg.evaluate("location.hash") == "")
    check("the code is not stored", CODE not in (own or ""))
    check("after 'It matches' the fingerprint is marked confirmed", o.get("fpOk") is True and o.get("fp") == FP, o)
    check("readings appear, signed", "GAMING" in pg.inner_text("body").upper() or S["ok"] > 0, S)
    # every page opens without errors
    names = pg.evaluate("PAGES")
    for i, nm in enumerate(names):
        pg.evaluate("go(%d)" % i); pg.wait_for_timeout(900)
        check("page '%s' shows" % nm, pg.inner_text("#pgname").lower() == nm.lower(), pg.inner_text("#pgname"))
        pg.screenshot(path=os.path.join(out, "page_%d.png" % i))
    # an 8-digit PIN pad: a wrong PIN is refused and asked again, the right one goes through
    pg.evaluate("go(0)"); pg.wait_for_timeout(400)
    check("the PIN pad has 8 dots", pg.evaluate("document.querySelectorAll('#pindots i').length") == 8)
    pg.evaluate("() => { window.__r = null; guarded('/api/act?do=compact', 'test').then(r => { window.__r = r; }); }"); pg.wait_for_timeout(500)
    check("a PIN is asked for", pg.evaluate("document.querySelector('#veil').classList.contains('on')"))
    for d in "11111111": pg.click("#keys button:text-is('%s')" % d)
    pg.wait_for_timeout(1500)
    check("a wrong PIN: asked again", pg.evaluate("document.querySelector('#veil').classList.contains('on')") and "11111111" in S["pins"], S["pins"])
    for d in PIN: pg.click("#keys button:text-is('%s')" % d)
    pg.wait_for_timeout(1500)
    r = pg.evaluate("window.__r")
    check("the right PIN goes through", r and r.get("ok"), r)
    check("the PIN reached the PC as 8 digits", PIN in S["pins"] and all(len(x) == 8 for x in S["pins"]), S["pins"])
    pg.evaluate("() => { askPin('test', ''); }"); pg.wait_for_timeout(500)
    for d in "123456": pg.click("#keys button:text-is('%s')" % d)
    pg.wait_for_timeout(500); pg.click("#keys button:text-is('OK')"); pg.wait_for_timeout(300)
    check("6 digits are not accepted by OK", pg.evaluate("document.querySelector('#veil').classList.contains('on')"))
    pg.click("#padcancel"); pg.wait_for_timeout(300)
    # a later visit needs no code
    pg2 = newpage(ctx); pg2.goto(BASE); pg2.wait_for_timeout(3000)
    check("a later visit uses the kept id and key", "GAMING" in pg2.inner_text("body").upper() or pg2.evaluate("typeof KEY") == "string" and len(pg2.evaluate("KEY")) == 26)
    # a later visit does not ask about the fingerprint again
    check("a confirmed phone isn't asked again", "It matches" not in pg2.inner_text("body"))
    # a denied phone gets a clear message and no key
    S["enrolled"] = 0; S["deny"] = True; ctxd = b.new_context(); pgd = newpage(ctxd); pgd.goto(BASE + "#e=" + CODE); pgd.wait_for_timeout(5500)
    check("a denied phone is told so and stores no key", ("denied" in pgd.inner_text("body") or "Couldn" in pgd.inner_text("body")) and not pgd.evaluate("localStorage.getItem('osovr.own')"), pgd.inner_text("body")[:200])
    # a certificate fingerprint that doesn't verify against the code is refused
    # the screen view: opens from Control, asks nothing more once the PIN is known, draws pictures, zooms and pans, switches monitors
    pg.evaluate("go(%d)" % names.index("Control")); pg.wait_for_timeout(700)
    check("Control offers the screen view when the PC has it on", pg.query_selector("#scrgo") is not None, pg.inner_text("#p4")[:200])
    pg.screenshot(path=os.path.join(out, "page_control_screen.png"))
    # the PIN pad must sit on top of everything, the full-screen viewer included (it once opened underneath it)
    pg.evaluate("document.querySelector('#scr').classList.add('on'); askPin('test'); 0"); pg.wait_for_timeout(200)
    check("the PIN pad shows over the screen viewer", pg.evaluate("(() => { const k = document.querySelector('#keys button').getBoundingClientRect(); return !!document.elementFromPoint(k.x + k.width / 2, k.y + k.height / 2).closest('#keys') && !!document.elementFromPoint(innerWidth / 2, 5).closest('#veil'); })()"))
    pg.evaluate("closePad(null); document.querySelector('#scr').classList.remove('on')")
    pg.evaluate("SCR.live = false")   # this part checks the pictures mode (the mock serves /api/screen, not the video); vid_check covers the video
    pg.click("#scrgo"); pg.wait_for_timeout(300)
    if pg.evaluate("document.querySelector('#veil').classList.contains('on')"):
        for d in PIN: pg.click("#keys button:text-is('%s')" % d)
    pg.wait_for_timeout(2200)
    check("the viewer opens full screen", pg.evaluate("document.querySelector('#scr').classList.contains('on')"))
    q0 = S["scrq"][-1] if S["scrq"] else ""; check("requests carry the PIN, size, quality and monitor", "p=" + PIN in q0 and "w=1280" in q0 and "q=70" in q0 and "mon=0" in q0, q0)
    px = pg.evaluate("() => { const c = document.querySelector('#scrcv'), d = c.getContext('2d').getImageData((c.width >> 1) + (c.width >> 4), c.height >> 1, 1, 1).data; return [d[0], d[1], d[2]]; }")
    check("the picture is drawn on the canvas (monitor 1 is reddish)", px[0] > 150 and px[2] < 120, px)
    check("two monitors give two buttons", pg.evaluate("document.querySelectorAll('#scrmons button').length") == 2, pg.evaluate("SCR.n"))
    check("an unchanged picture is asked for with its hash and answered 204", any("h=" in x for x in S["scrq"][1:]), S["scrq"][:4])
    check("the stats line shows", "KB" in pg.inner_text("#scrstat") or pg.evaluate("SCR.frames") >= 1, pg.inner_text("#scrstat"))
    pg.screenshot(path=os.path.join(out, "screen_view.png"))
    box = pg.evaluate("() => { const r = document.querySelector('#scrcv').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; }")
    pg.mouse.dblclick(box[0], box[1]); pg.wait_for_timeout(300)
    check("double tap zooms in", pg.evaluate("SCR.z") > 2.5, pg.evaluate("SCR.z"))
    pg.mouse.move(box[0], box[1]); pg.mouse.down(); pg.mouse.move(box[0] + 90, box[1] + 40, steps=5); pg.mouse.up(); pg.wait_for_timeout(200)
    check("dragging pans, and the picture can't leave the screen", pg.evaluate("SCR.tx") != 0 and pg.evaluate("(() => { const cv = document.querySelector('#scrcv'), sc = scrBase() * SCR.z; return Math.abs(SCR.tx) <= Math.max(0, (SCR.sw * sc - cv.width) / 2) + 1; })()"), (pg.evaluate("SCR.tx"), pg.evaluate("SCR.ty")))
    for _ in range(14): pg.mouse.wheel(0, 300)
    pg.wait_for_timeout(300); check("zooming out stops at the whole picture", pg.evaluate("SCR.z") == 1 or pg.evaluate("SCR.z") < 1.01, pg.evaluate("SCR.z"))
    pg.mouse.wheel(0, -4000); pg.wait_for_timeout(200); check("zooming in stops at 8x", pg.evaluate("SCR.z") <= 8.0001, pg.evaluate("SCR.z"))
    pg.click("#scrfit"); check("Fit puts it back", pg.evaluate("SCR.z === 1 && SCR.tx === 0 && SCR.ty === 0"))
    pg.click("#scrmons button:nth-child(2)"); pg.wait_for_timeout(1200)
    px2 = pg.evaluate("() => { const c = document.querySelector('#scrcv'), d = c.getContext('2d').getImageData((c.width >> 1) + (c.width >> 4), c.height >> 1, 1, 1).data; return [d[0], d[1], d[2]]; }")
    check("monitor 2 asks for mon=1 and shows its picture (bluish)", any("mon=1" in x for x in S["scrq"][-3:]) and px2[2] > 150 and px2[0] < 120, (S["scrq"][-2:], px2))
    pg.click("#scropt"); pg.click("#scrres .btn:text-is('High')"); pg.click("#scrq .btn:text-is('Sharp')"); pg.wait_for_timeout(1200)
    q1 = S["scrq"][-1]; check("resolution and quality choices reach the PC", "w=1920" in q1 and "q=88" in q1, q1)
    check("the choices are remembered on this phone", json.loads(pg.evaluate("localStorage.getItem('osovr.scr')")) .get("w") == 1920)
    S["scrver"] = 2; pg.wait_for_timeout(1500)
    check("a changed picture is fetched again", S["scrq"][-1] and not S["scrq"][-1].endswith("h=" + str(1000 + 1)), S["scrq"][-2:])
    S["scr"] = "locked"; pg.wait_for_timeout(2400)
    check("a locked PC says so on screen", "can't be captured" in pg.inner_text("#scrmsg"), pg.inner_text("#scrmsg"))
    S["scr"] = "ok"; pg.wait_for_timeout(2200); check("and recovers when the PC is unlocked", not pg.evaluate("document.querySelector('#scrmsg').classList.contains('on')"))
    n0 = len(S["scrq"]); pg.click("#scrx"); pg.wait_for_timeout(1500)
    check("Close hides the viewer and stops asking for pictures", not pg.evaluate("document.querySelector('#scr').classList.contains('on')") and len(S["scrq"]) <= n0 + 1, (n0, len(S["scrq"])))
    pg.click("#scrgo"); pg.wait_for_timeout(400); S["scr"] = "off"; pg.wait_for_timeout(1800)
    check("the switch turned off on the PC closes the viewer", not pg.evaluate("document.querySelector('#scr').classList.contains('on')"), pg.inner_text("#toast"))
    S["scr"] = "ok"
    pg.evaluate("go(0)"); pg.wait_for_timeout(300)
    S["enrolled"] = 0; S["deny"] = False; S["badcf"] = True; ctxb = b.new_context(); pgb = newpage(ctxb); pgb.goto(BASE + "#e=" + CODE); pgb.wait_for_timeout(5500)
    check("a fingerprint that doesn't verify is refused", "verify" in pgb.inner_text("body") and not pgb.evaluate("localStorage.getItem('osovr.own')"), pgb.inner_text("body")[:200])
    # 'It doesn't match' throws the new key away
    S["enrolled"] = 0; S["badcf"] = False; ctxm = b.new_context(); pgm = newpage(ctxm); pgm.goto(BASE + "#e=" + CODE); pgm.wait_for_selector("#cover button:text-is(\"It doesn't match\")", timeout=9000)
    pgm.click("#cover button:text-is(\"It doesn't match\")"); pgm.wait_for_timeout(800)
    check("'It doesn't match' removes the key and says not connected", not pgm.evaluate("localStorage.getItem('osovr.own')") and "Not connected" in pgm.inner_text("body"), pgm.inner_text("body")[:200])
    S["enrolled"] = 1
    # the used code now fails clearly
    ctx2 = b.new_context(viewport={"width": 390, "height": 844}); pg3 = newpage(ctx2); pg3.goto(BASE + "#e=" + CODE); pg3.wait_for_timeout(2500)
    t3 = pg3.inner_text("body"); check("a used code says it isn't valid", "valid" in t3 or "Couldn" in t3, t3[:200])
    # no code and no key: the intro, not an error
    ctx3 = b.new_context(); pg4 = newpage(ctx3); pg4.goto(BASE); pg4.wait_for_timeout(1500)
    check("no code and no key: it says to open the page from OSOVR", "Open this page from OSOVR" in pg4.inner_text("body"), pg4.inner_text("body")[:200])
    # a key kept for more than 30 days is dropped
    ctx4 = b.new_context(); pg5 = newpage(ctx4); pg5.goto(BASE + "jersey.ttf") if False else pg5.goto(BASE)
    pg5.evaluate("localStorage.setItem('osovr.own', JSON.stringify({id:'%s', k:'%s', t: Date.now() - 31*24*3600*1000}))" % (DID, KEY)); pg5.goto(BASE); pg5.wait_for_timeout(1500)
    check("a key unused for over 30 days is forgotten", "Open this page from OSOVR" in pg5.inner_text("body"))
    # the PC removes this phone
    S["removed"] = True; pg2.wait_for_timeout(6000)
    cov = pg2.inner_text("#cover") if pg2.query_selector("#cover") else ""
    check("a removed phone is told, and its key is forgotten", "removed" in cov and pg2.evaluate("localStorage.getItem('osovr.own')") in ("", None, '""'), (cov, pg2.evaluate("localStorage.getItem('osovr.own')")))
    b.close()
check("no page errors", not errors, errors[:5])
print(len(fails), "failures")
sys.exit(1 if fails else 0)
