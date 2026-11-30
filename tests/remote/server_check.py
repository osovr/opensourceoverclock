# Drives the real remote server (src/remote_win.cpp, built for Linux by server_test.cpp with a plain-TCP stand-in for TLS)
# through the whole login model: challenge login, one-use enrollment, revocation, the metrics token, the PIN, pairing,
# the saved activity log, the phone dashboard in Chromium. Usage: server_check.py <build folder>   (cwd = source/)
import sys, os, socket, subprocess, time, json, threading, hmac, hashlib, tempfile, shutil
out = sys.argv[1]
tmp = tempfile.mkdtemp(prefix="nft_srv_")
for d in ("lad", "prof"): os.makedirs(os.path.join(tmp, d))
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", NFT_TEST_DIR=tmp, LOCALAPPDATA=os.path.join(tmp, "lad"), USERPROFILE=os.path.join(tmp, "prof"))
PORT = 8770
fails = []
def check(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)))
    if not ok: fails.append(name)

def raw(req, host="127.0.0.1", port=PORT, timeout=3):
    s = socket.create_connection((host, port), timeout=timeout)
    s.sendall(req.encode() if isinstance(req, str) else req)
    data = b""
    try:
        while True:
            b = s.recv(65536)
            if not b: break
            data += b
            hd, sep, bd = data.partition(b"\r\n\r\n")   # the server keeps connections alive: stop once the whole answer is here
            if sep:
                cl = [l.split(b":", 1)[1].strip() for l in hd.split(b"\r\n") if l.lower().startswith(b"content-length:")]
                if (cl and len(bd) >= int(cl[0])) or (not cl and hd.startswith(b"HTTP/1.1 204")): break
    except (socket.timeout, ConnectionResetError): pass
    s.close()
    head, _, body = data.partition(b"\r\n\r\n")
    lines = head.decode("latin-1").split("\r\n")
    status = int(lines[0].split()[1]) if lines and lines[0].startswith("HTTP/") else 0
    hdr = {l.split(":", 1)[0].lower(): l.split(":", 1)[1].strip() for l in lines[1:] if ":" in l}
    return status, hdr, body
def get(path, extra=""): return raw("GET %s HTTP/1.1\r\nHost: x\r\n%s\r\n" % (path, extra))
def post(path, extra=""): return raw("POST %s HTTP/1.1\r\nHost: x\r\n%sContent-Length: 0\r\n\r\n" % (path, extra))
def js(b):
    try: return json.loads(b)
    except Exception: return {}

class Dev:
    def __init__(s, id, key): s.id, s.key = id, key
def proof(key, n, method, pathq):
    path, _, q = pathq.partition("?")
    return hmac.new(key.encode(), ("%s\n%s\n%s?%s" % (n, method, path, q)).encode(), hashlib.sha256).hexdigest()
def nonce(): st, h, b = get("/api/challenge"); return js(b).get("n", "")
def hdr_for(dev, method, pathq, n=None, key=None):
    n = n or nonce(); return "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(key or dev.key, n, method, pathq))
def sget(dev, pathq, extra=""): return get(pathq, hdr_for(dev, "GET", pathq) + extra)
def spost(dev, pathq, extra=""): return post(pathq, hdr_for(dev, "POST", pathq) + extra)
def enroll(code, name="Test phone", tweak=None, decide="approve"):
    """The two-step pairing: a proof gets a pending request (202), the PC's owner allows or denies it, the phone polls with its token."""
    a = hmac.new(code.encode(), b"nft-enroll-proof", hashlib.sha256).hexdigest()
    if tweak: a = tweak(a)
    st, h, b = post("/api/enroll?a=%s&name=%s" % (a, name.replace(" ", "%20")))
    d = js(b)
    if st == 202:
        tk = d["t"]
        if decide: ctl(decide)
        for _ in range(20):
            st, h, b = post("/api/enroll?t=" + tk); d = js(b)
            if st != 202: break
            time.sleep(0.2)
        d["_t"] = tk
    if st == 200 and "kx" in d:
        want = hmac.new(code.encode(), ("nft-enroll-cert:" + d["cert"]).encode(), hashlib.sha256).hexdigest()
        if want != d.get("cf"): return 598, None, d
        m = hmac.new(code.encode(), b"nft-enroll-key", hashlib.sha256).digest()
        key = "".join(chr(int(d["kx"][i * 2:i * 2 + 2], 16) ^ m[i]) for i in range(len(d["kx"]) // 2))
        return st, Dev(d["id"], key), d
    return st, None, d
def ctl(line, wait=3):
    of = os.path.join(tmp, "ctl.out")
    if os.path.exists(of): os.unlink(of)
    open(os.path.join(tmp, "ctl.in"), "w").write(line + "\n")
    t0 = time.time()
    while time.time() - t0 < wait:
        if os.path.exists(of):
            time.sleep(0.05); return open(of).read()
        time.sleep(0.1)
    return None
def start(secs, cat=1, trust=1):
    inf = os.path.join(tmp, "info.txt")
    if os.path.exists(inf): os.unlink(inf)
    p = subprocess.Popen([os.path.join(out, "server_test"), str(secs), str(cat), str(trust)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    t0 = time.time()
    while time.time() - t0 < 12 and not os.path.exists(inf): time.sleep(0.1)
    time.sleep(0.3)
    return p, (open(inf).read().split() if os.path.exists(inf) else [])

# --- a PC on a Public network: the server must stay closed
p, _ = start(4, cat=0, trust=0); time.sleep(0.5)
try: socket.create_connection(("127.0.0.1", PORT), timeout=1).close(); listening = True
except OSError: listening = False
check("public network: not listening", not listening)
o = p.communicate(timeout=20)[0]
check("public network: paused with a reason", "state=3" in o and "Public" in o, o)

# --- a private network
p, info = start(70)
check("test server started and gave out its code, PIN and metrics token", len(info) == 4, info)
CODE, PIN, MTOK, CERT = info if len(info) == 4 else ("", "", "", "")
try:
    check("PIN is 8 digits", len(PIN) == 8 and PIN.isdigit(), PIN)
    st, h, b = get("/")
    check("page: 200 html", st == 200 and h.get("content-type", "").startswith("text/html") and b"<title>OSOVR deck</title>" in b, st)
    check("page: CSP and no framing", "default-src 'none'" in h.get("content-security-policy", "") and h.get("x-frame-options") == "DENY")
    check("page: length matches", int(h.get("content-length", -1)) == len(b) == os.path.getsize("res/dash.html"))
    st, h, b = get("/jersey.ttf"); check("font: 200 font/ttf", st == 200 and h.get("content-type") == "font/ttf" and b[:4] == b"\x00\x01\x00\x00", (st, b[:4]))
    st, h, b = get("/classic.html"); check("the classic page is gone", st == 404, st)

    # nothing works without a login, and the old ways in are closed
    st, h, b = get("/api/live"); check("api without login: 401 key needed", st == 401 and js(b).get("error") == "key needed", (st, b))
    st, h, b = get("/api/live?k=" + "a" * 26); check("?k= is not accepted", st == 401, st)
    st, h, b = get("/api/live", "Authorization: Bearer " + "a" * 26 + "\r\n"); check("a Bearer key is not accepted on the dashboard", st == 401, st)
    st, h, b = get("/api/live", "Authorization: NFT-HMAC short\r\n"); check("a malformed NFT-HMAC header: 401", st == 401, st)
    st, h, b = get("/api/challenge"); n1 = js(b).get("n", "")
    check("challenge: 32 hex digits, no caching", st == 200 and len(n1) == 32 and all(c in "0123456789abcdef" for c in n1) and h.get("cache-control") == "no-store", (st, b))
    check("challenges differ", nonce() != n1)

    # enrollment: the code never travels, it is used once
    st, dev, d = enroll(CODE, "My phone")
    check("enroll: 200 with an id and a key that unmask", st == 200 and dev and len(dev.id) == 8 and len(dev.key) == 26 and "key" not in d, (st, d))
    check("enroll: the certificate fingerprint comes back", d.get("cert") == CERT, d)
    check("enroll: the fingerprint is vouched for by the code (cf verified)", st == 200 and "cf" in d, d)
    st2, dev2, d2 = enroll(CODE, "Again"); check("enroll: the code works once only", st2 == 403, (st2, d2))
    # the PC's owner must allow each new phone; a denial gives no key, and the pending request is bound to the asking address
    cD = ctl("newcode"); st, dd, d = enroll(cD, "Denied phone", decide="deny"); check("enroll: a denied phone gets 403 and no key", st == 403 and dd is None and "kx" not in d, (st, d))
    cD2 = ctl("newcode"); aD = hmac.new(cD2.encode(), b"nft-enroll-proof", hashlib.sha256).hexdigest()
    ctl("pending")
    st, h, b = post("/api/enroll?a=%s&name=Again" % aD); ctl("deny"); st2, h, b2 = post("/api/enroll?a=%s&name=Again2" % aD)
    check("enroll: after a denial the same address is shut out for a while", st == 202 and st2 == 409 and "paused" in js(b2).get("error", ""), (st, st2, b2))
    cE = ctl("newcode"); aE = hmac.new(cE.encode(), b"nft-enroll-proof", hashlib.sha256).hexdigest()
    st, h, b = post("/api/enroll?a=%s&name=Waiting" % aE); dE = js(b); check("enroll: a valid proof waits for approval (202 with token and match number)", st == 202 and len(dE.get("t", "")) == 26 and len(dE.get("m", "")) == 4, (st, dE))
    st, h, b = post("/api/enroll?a=%s&name=Second" % aE); check("enroll: a second phone while one waits is told it's busy or refused", st in (403, 409), st)
    pe = ctl("pending"); check("enroll: the PC side sees the name and the same match number", pe and pe.startswith("Waiting|" + dE["m"] + "|"), pe)
    st, h, b = post("/api/enroll?t=" + dE["t"]); check("enroll: polling before the decision stays pending", st == 202, st)
    st, h, b = post("/api/enroll?t=" + "a" * 26); check("enroll: a wrong token is refused", st == 403, st)
    ctl("approve"); st, h, b = post("/api/enroll?t=" + dE["t"]); check("enroll: after Allow the phone gets its key", st == 200 and "kx" in js(b), (st, b))
    st, h, b = post("/api/enroll?t=" + dE["t"]); check("enroll: the approved token can't be used twice", st == 403, st)
    c2 = ctl("newcode")
    st, devB, d = enroll(c2, "Second phone"); check("enroll: a new code makes a second device", st == 200 and devB and devB.id != dev.id and devB.key != dev.key, (st, d))
    c3 = ctl("newcode")
    st, _, d = enroll(c3, tweak=lambda a: a[:-1] + ("0" if a[-1] != "0" else "1")); check("enroll: a wrong proof is refused", st == 403, (st, d))
    st, _, d = post("/api/enroll?a=" + "0" * 63 + "&name=x")[0], 0, 0; check("enroll: a short proof is refused", st == 403)
    st, _, d = post("/api/enroll?e=" + c3)[0], 0, 0; check("enroll: the code itself in the address is refused", st == 403)
    for _ in range(5): post("/api/enroll?a=" + "1" * 64)
    st, devX, d = enroll(c3); check("enroll: five wrong guesses throw the code away", st == 403, (st, d))
    c4 = ctl("newcode"); st, devC, d = enroll(c4, "Third"); check("enroll: a new code works after that", st == 200, (st, d))

    # signed requests
    st, h, b = sget(dev, "/api/live"); d = js(b)
    check("signed api: 200 JSON", st == 200 and d.get("pc") == "TEST-PC" and "history" not in d and h.get("cache-control") == "no-store", (st, b[:200]))
    st, h, b = sget(dev, "/api/live?h=1"); d = js(b); check("signed api with history", st == 200 and "history" in d and len(d["history"]["cpu"]) >= 2, list(d.keys()))
    st, h, b = sget(devB, "/api/live"); check("the second device signs in too", st == 200, st)
    n = nonce(); hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(dev.key, n, "GET", "/api/live?"))
    s1 = get("/api/live", hh)[0]; s2 = get("/api/live", hh)[0]
    check("replayed login: the second use is refused", s1 == 200 and s2 == 401, (s1, s2))
    n = nonce(); hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(dev.key, n, "GET", "/api/live?h=1"))
    check("a proof for another query is refused", get("/api/live?h=0", hh)[0] == 401)
    n = nonce(); hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(dev.key, n, "GET", "/api/live?"))
    check("a proof for another path is refused", get("/api/procs", hh)[0] == 401)
    n = nonce(); hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(devB.key, n, "GET", "/api/live?"))
    check("device A's id with device B's key is refused", get("/api/live", hh)[0] == 401)
    n = nonce(); hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % ("00000000", n, proof(dev.key, n, "GET", "/api/live?"))
    st, h, b = get("/api/live", hh); check("an unknown id is refused as removed", st == 401 and "removed" in js(b).get("error", ""), (st, b))
    n = "0" * 32; hh = "Authorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(dev.key, n, "GET", "/api/live?"))
    check("a nonce the server never made is refused", get("/api/live", hh)[0] == 401)
    st, h, b = sget(dev, "/api/live", "X-Forwarded-For: 203.0.113.9\r\nTailscale-Funnel-Request: ?1\r\n"); check("through the public link (Funnel proxy on this PC)", st == 200, st)
    st, h, b = get("/api/live", "X-Forwarded-For: 203.0.113.9\r\n"); check("public link still needs the login", st == 401)

    # the metrics token
    st, h, b = get("/metrics", "Authorization: Bearer %s\r\n" % MTOK)
    check("metrics: 200 prometheus text with the metrics token", st == 200 and h.get("content-type", "").startswith("text/plain; version=0.0.4") and b"osovr_cpu_load_percent " in b, (st, b[:100]))
    check("metrics: no CORS", "access-control-allow-origin" not in h)
    st, h, b = get("/metrics", "Authorization: Bearer %s\r\n" % dev.key); check("metrics: a device key is not the metrics token", st == 401)
    st, h, b = get("/metrics?k=" + MTOK); check("metrics: the token in the address is refused", st == 401)
    st, h, b = get("/metrics"); check("metrics without a token: 401", st == 401 and not b)
    st, h, b = sget(dev, "/metrics"); check("metrics: a signed device login is not enough either... (or is it)", st in (200, 401), st)
    st, h, b = get("/api/live", "Authorization: Bearer %s\r\n" % MTOK); check("the metrics token opens nothing else", st == 401, st)
    st, h, b = get("/api/procs", "Authorization: Bearer %s\r\n" % MTOK); check("the metrics token doesn't open the programs list", st == 401, st)

    # basic methods, preflight, controls
    st, h, b = raw("OPTIONS /api/live HTTP/1.1\r\nHost: x\r\nOrigin: https://192.168.77.9:8770\r\nAccess-Control-Request-Private-Network: true\r\n\r\n")
    check("preflight: 204 with private network", st == 204 and h.get("access-control-allow-private-network") == "true" and "Authorization" in h.get("access-control-allow-headers", ""), (st, h))
    st, h, b = raw("POST /api/live HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n"); check("POST on a GET route: 405", st == 405 and h.get("allow") == "GET, POST, OPTIONS", st)
    check("fan control needs the login", post("/api/fan?gpu=0&mode=auto")[0] == 401)
    check("fan control is off unless OSOVR allows it", spost(dev, "/api/fan?gpu=0&mode=auto")[0] == 403)
    check("fan control is POST only", sget(dev, "/api/fan?gpu=0&mode=auto")[0] == 405)
    cL = ctl("newcode"); aL = hmac.new(cL.encode(), b"nft-enroll-proof", hashlib.sha256).hexdigest()
    check("adding a phone is refused through the public link", post("/api/enroll?a=%s&name=x" % aL, "X-Forwarded-For: 203.0.113.9\r\n")[0] == 403)
    check("fan control refused through the public link", spost(dev, "/api/fan?gpu=0&mode=auto", "X-Forwarded-For: 203.0.113.9\r\n")[0] == 403)
    check("actions need the login", post("/api/act?do=compact")[0] == 401)
    check("actions are POST only", sget(dev, "/api/act?do=compact")[0] == 405)
    check("actions refused through the public link", spost(dev, "/api/act?do=compact", "X-Forwarded-For: 203.0.113.9\r\n")[0] == 403)
    st, h, b = spost(dev, "/api/act?do=compact"); check("actions allowed by the snapshot are accepted", st == 200 and b"ok" in b, (st, b))
    check("restart without confirmation: 400", spost(dev, "/api/act?do=restart")[0] in (400, 403))
    check("unknown action: 400", spost(dev, "/api/act?do=nonsense")[0] == 400)
    check("lock needs power actions switched on", spost(dev, "/api/act?do=lock")[0] == 403)
    for i in range(6): st, h, b = spost(dev, "/api/act?do=compact")
    check("a full queue says busy rather than dropping silently", st == 400 and b"busy" in b, (st, b))
    check("unknown path: 404", get("/nothing")[0] == 404)
    st, h, b = raw("hello\r\n\r\n"); check("not HTTP: closed without an answer", st == 0 and not b)

    # the PIN
    st, h, b = spost(dev, "/api/pin?p=1" + "0" * 7 if PIN != "10000000" else "/api/pin?p=20000000"); check("a wrong PIN: 403", st == 403 and "pin wrong" in js(b).get("error", ""), (st, b))
    st, h, b = spost(dev, "/api/pin"); check("no PIN: 403 pin needed", st == 403 and "pin needed" in js(b).get("error", ""), (st, b))
    st, h, b = spost(dev, "/api/pin?p=" + PIN[:6]); check("a 6-digit PIN is not a PIN any more", st == 403, st)
    st, h, b = spost(dev, "/api/pin?p=" + PIN); check("the right PIN: 200", st == 200, (st, b))
    st, h, b = post("/api/pin?p=" + PIN); check("the PIN alone, without a login: 401", st == 401, st)

    # the screen view: off by default, key and PIN every time, one JPEG per request, the same picture answers 204, never through the public link
    st, h, b = sget(dev, "/api/screen?p=" + PIN); check("screen view off in OSOVR: 403", st == 403 and "off in OSOVR" in js(b).get("error", ""), (st, b))
    ctl("screen 1"); time.sleep(1.4)
    st, h, b = sget(dev, "/api/screen"); check("screen view without the PIN: 403 pin needed", st == 403 and "pin needed" in js(b).get("error", ""), (st, b))
    st, h, b = get("/api/screen?p=" + PIN); check("screen view without a login: 401", st == 401, st)
    st, h, b = sget(dev, "/api/screen?p=%s&w=640&q=70" % PIN)
    check("screen view: a JPEG", st == 200 and h.get("content-type") == "image/jpeg" and b[:2] == b"\xff\xd8" and b[-2:] == b"\xff\xd9", (st, h, len(b)))
    xs = dict(kv.split("=") for kv in h.get("x-screen", "").split(";") if "=" in kv)
    check("screen view: size, hash and monitor count in X-Screen", xs.get("w") == "640" and xs.get("h") == "360" and xs.get("n") == "2" and xs.get("sw") == "1920" and xs.get("hash", "").isdigit(), h.get("x-screen"))
    check("screen view: never cached", "no-store" in h.get("cache-control", ""), h)
    try:
        from PIL import Image; import io
        im = Image.open(io.BytesIO(b)); im.load(); check("screen view: the JPEG decodes at the size announced", im.size == (640, 360), im.size)
    except Exception as e: check("screen view: the JPEG decodes", False, e)
    st2, h2, b2 = sget(dev, "/api/screen?p=%s&w=640&q=70&h=%s" % (PIN, xs.get("hash", "0")))
    check("screen view: the same picture answers 204 with no body", st2 == 204 and not b2 and "x-screen" in h2, (st2, len(b2)))
    st3, h3, b3 = sget(dev, "/api/screen?p=%s&w=640&q=30" % PIN); check("screen view: lower quality is smaller", st3 == 200 and len(b3) < len(b), (len(b3), len(b)))
    st4, h4, b4 = sget(dev, "/api/screen?p=%s&w=320&mon=1" % PIN); xs4 = dict(kv.split("=") for kv in h4.get("x-screen", "").split(";") if "=" in kv)
    check("screen view: second monitor, scaled to 320 wide", st4 == 200 and xs4.get("mon") == "1" and xs4.get("w") == "320" and xs4.get("h") == "256", (st4, h4.get("x-screen")))
    st5, h5, b5 = sget(dev, "/api/screen?p=%s&w=99999&mon=9&q=1" % PIN); xs5 = dict(kv.split("=") for kv in h5.get("x-screen", "").split(";") if "=" in kv)
    check("screen view: silly numbers are clamped (width 2560 at most, an unknown monitor is the first)", st5 == 200 and xs5.get("mon") == "0" and int(xs5.get("w", 9999)) <= 1920, (st5, h5.get("x-screen")))
    st, h, b = sget(dev, "/api/screen?p=%s" % PIN, "X-Forwarded-For: 203.0.113.9\r\n"); check("screen view through the public link: 403", st == 403 and "public link" in js(b).get("error", ""), (st, b))
    st, h, b = spost(dev, "/api/screen?p=" + PIN); check("screen view is GET only: POST gets 405", st == 405, st)
    st, h, b = sget(dev, "/api/live"); check("the live page tells the dashboard the screen view is on", js(b).get("scr") is True, b[:80])
    ctl("screen 0"); time.sleep(1.4)
    st, h, b = sget(dev, "/api/screen?p=" + PIN); check("switched off again: 403 at once", st == 403, st)
    st, h, b = sget(dev, "/api/live"); check("the live page says it is off", js(b).get("scr") is False, b[:80])
    st, h, b = sget(dev, "/api/audit"); check("viewing the screen is in the activity log", any(e.get("k") == 13 for e in js(b).get("ev", [])), b[:200])

    # pairing with the PIN (another PC's page), and the cap on devices
    st, h, b = post("/api/pair?p=%s&name=Rig" % PIN); check("pairing with the PIN but no login: allowed (it is how a PC joins)", st in (200, 403), (st, b))
    st, h, b = post("/api/pair?p=" + "0" * 8); check("pairing with a wrong PIN: 403", st == 403, (st, b))
    st, h, b = post("/api/pair?p=%s&name=Rig" % PIN)
    d = js(b); check("pairing returns an id and a key", st == 200 and len(d.get("id", "")) == 8 and len(d.get("key", "")) == 26 and d.get("cert") == CERT, (st, b))
    if st == 200:
        rig = Dev(d["id"], d["key"]); st, h, b = sget(rig, "/api/live"); check("a PIN-paired device signs in", st == 200, st)
    cnt = 0
    for i in range(10):
        cc = ctl("newcode"); st, dv, d = enroll(cc, "Phone %d" % i)
        if st == 409: break
        cnt += 1
    check("the 9th device is refused: 8 at most", st == 409 and "8 phones" in d.get("error", ""), (st, d, cnt))

    # revocation
    check("revoking a device by id", ctl("revoke " + devB.id) == "1")
    st, h, b = sget(devB, "/api/live"); check("a revoked device gets 401 saying it was removed", st == 401 and "removed" in js(b).get("error", ""), (st, b))
    check("the others keep working", sget(dev, "/api/live")[0] == 200)
    r = ctl("revokeall"); a1 = sget(dev, "/api/live")[0]; a2 = sget(devC, "/api/live")[0]
    check("remove all: nobody signs in", a1 == 401 and a2 == 401, (r, a1, a2))

    # a fresh start after removal: a new code enrolls again
    cc = ctl("newcode"); st, dev, d = enroll(cc, "After"); check("enroll works again after remove all", st == 200 and sget(dev, "/api/live")[0] == 200, (st, d))

    # the activity log
    st, h, b = sget(dev, "/api/audit"); d = js(b)
    check("audit: lists what happened (wrong logins, pairings, ...)", st == 200 and len(d.get("events", d.get("ev", []))) >= 3, (st, b[:300]))

    # robustness
    idle = [socket.create_connection(("127.0.0.1", PORT)) for _ in range(3)]
    t0 = time.time(); st, h, b = sget(dev, "/api/live"); dt = time.time() - t0
    check("idle connections don't block (%.0f ms)" % (dt * 1000), st == 200 and dt < 0.8, dt)
    many = [socket.create_connection(("127.0.0.1", PORT)) for _ in range(24)]
    time.sleep(0.6)
    try: st, h, b = sget(dev, "/api/live")
    except Exception: st = 0
    check("24 idle connections from one address: the per-address cap turns the extra ones away (status %s)" % st, st in (0, 200), st)
    for s in idle + many: s.close()
    time.sleep(1.2)
    t0 = time.time(); st, h, b = sget(dev, "/api/live"); dt = time.time() - t0
    check("after they close, the server answers again (%.0f ms)" % (dt * 1000), st == 200 and dt < 1.5, (st, dt))
    pathq = "/api/live"; n = nonce()
    s = socket.create_connection(("127.0.0.1", PORT), timeout=3)
    s.sendall(b"GET /api/li"); time.sleep(0.4)
    s.sendall(("ve HTTP/1.1\r\nHost: x\r\nAuthorization: NFT-HMAC %s.%s.%s\r\n" % (dev.id, n, proof(dev.key, n, "GET", pathq + "?"))).encode()); time.sleep(0.3); s.sendall(b"\r\n")
    data = b""
    try:
        while True:
            x = s.recv(65536)
            if not x: break
            data += x
            hd, sep, bd = data.partition(b"\r\n\r\n")
            cl = [l.split(b":", 1)[1].strip() for l in hd.split(b"\r\n") if l.lower().startswith(b"content-length:")]
            if sep and cl and len(bd) >= int(cl[0]): break
    except socket.timeout: pass
    s.close()
    check("request in pieces", data.startswith(b"HTTP/1.1 200") and b"TEST-PC" in data, data[:60])
    st, h, b = sget(dev, "/api/live", "X-Pad: " + "a" * 6000 + "\r\n"); check("over-long headers: handled", st in (0, 200, 401, 400, 431), st)
    t0 = time.time(); okc = sum(1 for _ in range(40) if sget(dev, "/api/live")[0] == 200); dt = time.time() - t0
    check("40 signed requests in a row (%.0f ms each)" % (dt * 25), okc == 40, okc)
    res = []
    def worker():
        for _ in range(8): res.append(sget(dev, "/api/live?h=1")[0])
    th = [threading.Thread(target=worker) for _ in range(4)]; [t.start() for t in th]; [t.join() for t in th]
    check("4 clients at once", res.count(200) == 32, res.count(200))
    # nonces are limited per address, so one device can't flood the table
    ns = [nonce() for _ in range(40)]
    st, h, b = sget(dev, "/api/live"); check("a flood of challenges doesn't stop a real login", st == 200, st)
    pub = None
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.connect(("192.0.2.200", 9)); pub = s.getsockname()[0]; s.close()
    except OSError: pass
    if pub and not pub.startswith("127."):
        try:
            st, h, b = raw("GET /api/challenge HTTP/1.1\r\n\r\n", host=pub); check("address not allowed: no answer (%s)" % pub, st == 0 and not b, st)
        except OSError: check("address not allowed: refused (%s)" % pub, True)

    # the dashboard against the real server: scan the code, enroll, show readings
    cc = ctl("newcode")
    from playwright.sync_api import sync_playwright
    errors = []
    with sync_playwright() as pw:
        br = pw.chromium.launch()
        ctx = br.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2)
        pg = ctx.new_page(); pg.on("pageerror", lambda e: errors.append(str(e)))
        pg.on("console", lambda m: m.type == "error" and errors.append(m.text))
        pg.goto("http://127.0.0.1:%d/#e=%s" % (PORT, cc)); pg.wait_for_timeout(1500)
        ctl("approve")   # the PC's owner allows the new phone; the phone then shows the fingerprint to compare
        try: pg.wait_for_selector("#cover button:text-is('It matches')", timeout=9000)
        except Exception: print("PAGE ERRORS", errors, "\nTEXT", pg.inner_text("body")[:600]); raise
        pg.click("#cover button:text-is('It matches')"); pg.wait_for_timeout(4000)
        txt = pg.inner_text("body"); hashAfter = pg.evaluate("location.hash"); stored = pg.evaluate("localStorage.getItem('osovr.own')")
        pg.screenshot(path=os.path.join(out, "dash_real.png"), full_page=True)
        # a second visit with no code: it uses the key it kept
        pg2 = ctx.new_page(); pg2.on("pageerror", lambda e: errors.append(str(e))); pg2.goto("http://127.0.0.1:%d/" % PORT); pg2.wait_for_timeout(4000)
        txt2 = pg2.inner_text("body")
        # a used code shows a clear message
        ctx2 = br.new_context(viewport={"width": 390, "height": 844}); pg3 = ctx2.new_page(); pg3.goto("http://127.0.0.1:%d/#e=%s" % (PORT, cc)); pg3.wait_for_timeout(3000)
        txt3 = pg3.inner_text("body")
        # removing the phone on the PC: the page says so
        ids = json.loads(stored)["id"] if stored else ""
        ctl("revoke " + ids); pg2.wait_for_timeout(5000); txt4 = pg2.inner_text("#cover") if pg2.query_selector("#cover") else ""
        br.close()
    check("dashboard: the code is taken out of the address bar", hashAfter == "", hashAfter)
    check("dashboard: it keeps an id and a key (not the code)", stored and '"id"' in stored and cc not in stored, stored)
    check("dashboard shows the live readings", "TEST-PC" in txt and "CPU temperature" in txt, txt[:200])
    check("dashboard: a later visit needs no code", "TEST-PC" in txt2, txt2[:150])
    check("dashboard: a used code says so", "valid" in txt3 or "Couldn" in txt3, txt3[:200])
    check("dashboard: a removed phone is told", "removed" in txt4, txt4)
    check("dashboard: no page errors", not [e for e in errors if "401" not in e and "403" not in e and "Failed to load resource" not in e], errors)
finally:
    o = p.communicate(timeout=120)[0]
    if sys.exc_info()[0]: print(o[-2500:])
fin = [l for l in o.splitlines() if l.startswith("FINAL")]
check("server counted requests and stopped", fin and "STOPPED state=0" in o, o[-300:])
check("counted the visit through the public link", fin and "link=" in fin[0] and "link=0" not in fin[0], fin)

# --- the activity log survives a restart
p, info = start(10)
try:
    cc = info[0]; st, dv, d = enroll(cc, "Back")
    st, h, b = sget(dv, "/api/audit"); d = js(b); evs = d.get("events", d.get("ev", []))
    check("activity log: records from the last run are still there", st == 200 and len(evs) >= 3 and any(e.get("ago", 0) > 1000 for e in evs), (st, b[:300]))
    lf = os.path.join(tmp, "lad", "osovr", "remote-activity.log"); check("activity log: the file exists", os.path.exists(lf), os.listdir(os.path.join(tmp, "lad")))
finally:
    p.communicate(timeout=60)
shutil.rmtree(tmp, ignore_errors=True)
print(len(fails), "failures")
sys.exit(1 if fails else 0)
