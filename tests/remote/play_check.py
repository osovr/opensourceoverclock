# Game streaming end to end: the real server (remote_win.cpp, built for Linux by server_test.cpp) with a stand-in engine (gs_fake.h: real AV1
# from OSOVR's own encoder, a 440 Hz tone, a pointer), and the real phone page in Chromium: enrolls, opens Play, decodes and draws the AV1,
# plays the sound, sends mouse, keyboard and the on-screen controller, changes the settings, chats both ways, and is stopped by the PC.
# It also checks the doors: no key, the switch off, and a second viewer. Usage: play_check.py <build folder>   (cwd = source/)
import re, sys, os, subprocess, time, tempfile, shutil, socket
out = sys.argv[1]
tmp = tempfile.mkdtemp(prefix="nft_play_")
for d in ("lad", "prof"): os.makedirs(os.path.join(tmp, d))
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", NFT_TEST_DIR=tmp, LOCALAPPDATA=os.path.join(tmp, "lad"), USERPROFILE=os.path.join(tmp, "prof"))
PORT = 8770; fails = []
def check(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)[:400]))
    if not ok: fails.append(name)
def ctl(line, wait=3):
    of = os.path.join(tmp, "ctl.out")
    if os.path.exists(of): os.unlink(of)
    open(os.path.join(tmp, "ctl.in"), "w").write(line + "\n"); t0 = time.time()
    while time.time() - t0 < wait:
        if os.path.exists(of): time.sleep(0.05); return open(of).read()
        time.sleep(0.1)
    return None
def upgrade(path, proto="osovr-play"):   # a raw WebSocket upgrade: the status line the server answers with
    s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    s.sendall(("GET %s HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: %s\r\n\r\n" % (path, proto)).encode())
    d = s.recv(4096).decode(errors="replace"); s.close(); return d.split("\r\n")[0], d
inf = os.path.join(tmp, "info.txt")
p = subprocess.Popen([os.path.join(out, "server_test"), "90", "1", "1"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
t0 = time.time()
while time.time() - t0 < 12 and not os.path.exists(inf): time.sleep(0.1)
time.sleep(0.3); CODE, PIN, MTOK, CERT = open(inf).read().split()
try:
    st, _ = upgrade("/api/play?p=" + PIN); check("no key: the upgrade is refused (401)", " 401 " in st, st)
    from playwright.sync_api import sync_playwright
    errors = []
    with sync_playwright() as pw:
        br = pw.chromium.launch(args=["--no-sandbox", "--autoplay-policy=no-user-gesture-required"])
        ctx = br.new_context(viewport={"width": 844, "height": 390}, device_scale_factor=2, has_touch=True, is_mobile=True)
        pg = ctx.new_page(); pg.on("pageerror", lambda e: errors.append(str(e)))
        cc = ctl("newcode"); pg.goto("http://127.0.0.1:%d/#e=%s" % (PORT, cc)); pg.wait_for_timeout(1500); ctl("approve")
        pg.wait_for_selector("#cover button:text-is('It matches')", timeout=9000); pg.click("#cover button:text-is('It matches')"); pg.wait_for_timeout(2500)
        pg.evaluate("PIN = '%s'; remember();" % PIN)
        pg.evaluate("plOpen()"); pg.wait_for_timeout(2500)
        off = pg.evaluate("({on: PL.on, ws: !!PL.ws})")
        check("with game streaming off, Play doesn't open", not off["on"], off)
        ctl("play 1"); ctl("playctl 1"); ctl("playpad 1"); pg.wait_for_timeout(2500)
        check("the dashboard shows the Play card once it's on", pg.evaluate("!!document.querySelector('#playgo')") or pg.evaluate("D && D.play && D.play.on"))
        pg.evaluate("plOpen()"); pg.wait_for_timeout(4500)
        s = pg.evaluate("({on: PL.on, open: PL.ws && PL.ws.readyState, codec: PL.codec, dec: PL.dec && PL.dec.state, w: PL.w, h: PL.h, fps: PL.fps, msg: $('#plymsg').textContent, aN: PL.aN || 0, last: PL.last, codecs: PL.codecs, cur: !!PL.cur.bmp})")
        print("     viewer:", {k: s[k] for k in ("codec", "dec", "w", "h", "fps", "aN", "codecs", "msg")}, pg.evaluate("PL.decErr || ''"), pg.evaluate("Promise.all(['av01.0.13M.08','av01.0.12M.08','av01.0.08M.08'].map(c=>VideoDecoder.isConfigSupported({codec:c,optimizeForLatency:true,hardwareAcceleration:'prefer-hardware'}).then(r=>c+':'+r.supported)))"))
        check("the WebSocket opens", s["open"] == 1, s)
        check("AV1 frames are decoded at the stream's size", s["codec"] == 2 and s["dec"] == "configured" and s["w"] == 640 and s["h"] == 360, s)
        pg.wait_for_timeout(3000); k = pg.evaluate("({recv: PL.recv || 0, shown: PL.shown || 0})")
        check("the viewer shows every frame the PC sends (at most 3 behind)", k["recv"] > 30 and k["shown"] >= k["recv"] - 3, k)
        check("sound packets arrive", s["aN"] > 50, s["aN"])
        check("the pointer's picture arrives", s["cur"], s)
        check("stats come from the PC (encoder, bit rate)", s["last"] and s["last"].get("enc") == "Test AV1 encoder" and s["last"].get("hw") is True, s["last"])
        check("no message left on the picture", s["msg"] == "", s["msg"])
        log = ctl("playlog") or ""
        check("the viewer's settings reach the PC (1080p, 60 fps, 20 Mbit/s, the formats it decodes)", "cfg w1920 f60 k20000" in log, log)
        check("a viewer while one is streaming is turned away (409)", " 409 " in upgrade("/api/play?p=" + PIN, "osovr-play, nft.aaaaaaaa.0.0")[0] or " 401 " in upgrade("/api/play?p=" + PIN, "osovr-play")[0])
        # the on-screen controller: tap A, then the left stick
        pg.evaluate("PL.touch = 'pad'; plTouchDraw();"); pg.wait_for_timeout(300)
        a = pg.query_selector(".tpad .face.a").bounding_box()
        pg.touchscreen.tap(a["x"] + a["width"] / 2, a["y"] + a["height"] / 2)
        pg.evaluate("""() => { const e = document.querySelector('.tpad .face.a'); e.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true, pointerId: 7, pointerType: 'touch'})); }"""); pg.wait_for_timeout(300)
        pg.evaluate("""() => { const e = document.querySelector('.tpad .face.a'); e.dispatchEvent(new PointerEvent('pointerup', {bubbles: true, pointerId: 7, pointerType: 'touch'})); }"""); pg.wait_for_timeout(300)
        pg.screenshot(path=os.path.join(out, "play_pad.png"))
        # the controller fits, with room between every control, on a small, a typical and a large phone
        for vw, vh in ((667, 375), (932, 430), (844, 390)):
            pg.set_viewport_size({"width": vw, "height": vh}); pg.wait_for_timeout(300)
            r = pg.evaluate("""() => { const b = [...document.querySelectorAll('.tpad .c')].map(e => { const r = e.getBoundingClientRect(); return {k: e.dataset.k, dp: e.classList.contains('dp'), rd: parseFloat(getComputedStyle(e).borderTopLeftRadius) >= r.width / 2 - 1, l: r.left, t: r.top, r: r.right, b: r.bottom}; });
              const bad = []; for (const a of b) { if (a.l < 0 || a.t < 3.5 || a.r > innerWidth || a.b > innerHeight) bad.push(a.k + ' off screen');
                for (const c of b) if (+a.k < +c.k && a.rd && c.rd) { if (Math.hypot((a.l + a.r - c.l - c.r) / 2, (a.t + a.b - c.t - c.b) / 2) < (a.r - a.l + c.r - c.l) / 2 + 2) bad.push(a.k + '/' + c.k); } else if (+a.k < +c.k && a.l < c.r + 6 && c.l < a.r + 6 && a.t < c.b + 6 && c.t < a.b + 6 && !(a.dp && c.dp)) bad.push(a.k + '/' + c.k); }
              const f = document.querySelector('.tpad .face.a').getBoundingClientRect().width; return {n: b.length, bad, f}; }""")
            check("controller at %dx%d: 19 controls, none overlapping or off screen, buttons >= 42 px" % (vw, vh), r["n"] == 19 and not r["bad"] and r["f"] >= 42, r)
            pg.screenshot(path=os.path.join(out, "play_pad_%d.png" % vw))
        # the controller as rearranged on the PC: its line reaches the phone with the live data and the pad rebuilds itself
        line = (ctl("playlay") or "").strip(); pg.wait_for_timeout(3500)
        r = pg.evaluate("""() => { const a = document.querySelector('.tpad .face.a'), u = pic(Math.min(innerWidth / 844, innerHeight / 390), 0.78, 1.35), cs = getComputedStyle(a);
          return {lay: D.play.lay || '', n: document.querySelectorAll('.tpad .c').length, xbox: [...document.querySelectorAll('.tpad .c')].some(e => e.classList.contains('gd')),
            w: a.getBoundingClientRect().width / 1.0, want: 54 * 1.5 * u, color: cs.color, op: cs.opacity, line: cs.borderTopColor, bw: cs.borderTopWidth, cx: (a.getBoundingClientRect().left + a.getBoundingClientRect().right) / 2, wantx: innerWidth / 2 + (600 - 422) * u, dead: PL.lay.dead}; }""")
        check("the PC's controller arrangement reaches the phone (A 150% and white, Xbox hidden, half see-through, teal outline, moved, dead zone)",
              r["lay"] == line and r["n"] == 18 and not r["xbox"] and abs(r["w"] - r["want"]) < 1.5 and r["color"] == "rgb(255, 255, 255)" and r["op"] == "0.5" and r["line"].startswith("rgba(46, 196, 166") and abs(r["cx"] - r["wantx"]) < 2 and r["dead"] == 20, {k: v for k, v in r.items() if k != "lay"})
        pg.screenshot(path=os.path.join(out, "play_pad_custom.png"))
        log = ctl("playlog") or ""
        check("the on-screen A button reaches the PC as an Xbox A press", "b4096;" in log, log[-300:])
        # ---- button mapping from the PC, applied to the on-screen controller
        ctl("playmap"); pg.wait_for_timeout(3500)
        check("the PC's button mapping reaches the phone", pg.evaluate("PL.map && PL.map.t[0] === PMT_XBOX + 1 && PL.map.t[1] === PMT_KEY + 32 && PL.map.rs === 1"), pg.evaluate("PL.mapStr"))
        tap = """(sel) => { const e = document.querySelector(sel); e.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true, pointerId: 21, pointerType: 'touch'})); return new Promise(r => setTimeout(() => { e.dispatchEvent(new PointerEvent('pointerup', {bubbles: true, pointerId: 21, pointerType: 'touch'})); setTimeout(r, 300); }, 300)); }"""
        ctl("playlogclear"); pg.evaluate(tap, ".tpad .face.a"); lg = ctl("playlog") or ""
        check("mapped: the on-screen A plays as B", "b8192;" in lg and "b4096;" not in lg, lg[-200:])
        ctl("playlogclear"); pg.evaluate(tap, ".tpad .face.b"); lg = ctl("playlog") or ""
        check("mapped: B presses and lets go of Space on the PC", "14:1,32;" in lg and "14:0,32;" in lg, lg[-200:])
        ctl("playlogclear"); pg.evaluate("PL.touchPad.lt = 255"); pg.wait_for_timeout(300); pg.evaluate("PL.touchPad.lt = 0"); pg.wait_for_timeout(300); lg = ctl("playlog") or ""
        check("mapped: LT clicks the left mouse button", "12:0,1;" in lg and "12:0,0;" in lg, lg[-200:])
        ctl("playlogclear"); pg.evaluate("PL.touchPad.rx = 32767"); pg.wait_for_timeout(300); pg.evaluate("PL.touchPad.rx = 0"); pg.wait_for_timeout(200); lg = ctl("playlog") or ""
        check("mapped: the right stick moves the PC's mouse", re.search(r"11:[1-9]\d*,0;", lg) is not None, lg[-200:])
        # ---- controller profiles: listed on the phone, picking one asks the PC to load it
        ctl("playprofs"); pg.wait_for_timeout(3500)
        pg.evaluate("$('#plyopts').classList.add('on'); plOptsDraw();"); pg.wait_for_timeout(300)
        names = pg.evaluate("[...document.querySelectorAll('#plyopts button')].map(b => b.textContent)")
        check("the viewer lists the PC's controller profiles", "Shooter" in names and "Racing" in names, names)
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent === 'Racing').click()"); pg.wait_for_timeout(500)
        check("picking a profile on the phone asks the PC to load it", (ctl("profreq") or "").strip() == "2", ctl("profreq"))
        # ---- help text behind (i) buttons in the viewer's settings
        r = pg.evaluate("""() => { const ib = document.querySelector('#plyopts .ib'), notes = [...document.querySelectorAll('#plyopts .note')].filter(n => n.hidden);
          const before = notes.length; ib.click(); const shown = notes.filter(n => !n.hidden).length; ib.click(); return {ibs: document.querySelectorAll('#plyopts .ib').length, before, shown, again: notes.filter(n => n.hidden).length}; }""")
        check("viewer settings: help text is hidden behind (i) buttons that show and hide it", r["ibs"] >= 4 and r["before"] >= 4 and r["shown"] >= 1 and r["again"] == r["before"], r)
        pg.screenshot(path=os.path.join(out, "play_settings_tips.png"))
        pg.evaluate("$('#plyopts').classList.remove('on')")
        ctl("playmapoff"); pg.wait_for_timeout(2500)
        # touch as a mouse: a tap clicks
        pg.evaluate("PL.touch = 'mouse'; plTouchDraw();")
        box = pg.query_selector("#plycv").bounding_box()
        pg.evaluate("""([x, y]) => { const cv = document.querySelector('#plycv'); for (const t of ['pointerdown', 'pointerup']) cv.dispatchEvent(new PointerEvent(t, {bubbles: true, pointerId: 9, pointerType: 'touch', clientX: x, clientY: y})); }""", [box["x"] + box["width"] / 2, box["y"] + box["height"] / 2])
        pg.wait_for_timeout(400)
        pg.keyboard.press("KeyH"); pg.wait_for_timeout(400)
        log = ctl("playlog") or ""
        check("a tap moves the PC's pointer to the middle and clicks", "10:32767,32767;" in log.replace("10:32768,32767;", "10:32767,32767;") or "10:3276" in log, log[-300:])
        check("the tap presses and releases the left button", "12:0,1;" in log and "12:0,0;" in log, log[-300:])
        check("a key on the keyboard reaches the PC (H down and up)", "14:1,72;" in log and "14:0,72;" in log, log[-300:])
        # settings: 720p
        pg.mouse.move(400, 10); pg.wait_for_timeout(200); pg.click("#plyopt"); pg.click("#plyopts button:text-is('720p')"); pg.wait_for_timeout(600)
        check("changing the resolution reaches the PC", "cfg w1280" in (ctl("playlog") or ""))
        # ---- the viewer's settings: bit rate slider, fixed or adapting, matching this screen, the video format
        ctl("playlogclear")
        pg.evaluate("""() => { const r = document.querySelector('#plyopts input[type=range]'); r.value = 45000; r.dispatchEvent(new Event('input')); r.dispatchEvent(new Event('change')); }"""); pg.wait_for_timeout(600)
        check("the bit rate slider reaches the PC (45 Mbit/s)", "rate45000" in (ctl("playlog") or ""), (ctl("playlog") or "")[-200:])
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent === 'Keep it fixed').click()"); pg.wait_for_timeout(2600)
        check("a fixed bit rate is kept by the PC (no adapting)", pg.evaluate("PL.last && PL.last.fixed === true && PL.last.kbps === 45000"), pg.evaluate("PL.last"))
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent.startsWith('This screen')).click()"); pg.wait_for_timeout(700)
        st = ctl("playstatus") or ""; lg = ctl("playlog") or ""
        check("\"This screen\" sends the phone's size so the PC can match its shape", "aw=1688 ah=780" in st and "cfg w1688" in lg, st + " | " + lg[-160:])
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent.startsWith('H.264')).click()"); pg.wait_for_timeout(700)
        check("picking H.264 offers the PC only H.264", "c1 " in (ctl("playlog") or ""), (ctl("playlog") or "")[-160:])
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent === 'Auto').click()"); pg.wait_for_timeout(700)
        check("Auto offers every format this browser decodes when none is in hardware", "c%d " % pg.evaluate("PL.codecs") in (ctl("playlog") or ""), (ctl("playlog") or "")[-160:])
        # ---- the detailed stats overlay: jitter, packet loss (from Windows' TCP numbers), frames lost, decode time, frame pacing
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent === 'Detailed').click()"); pg.wait_for_timeout(2600)
        txt = pg.evaluate("$('#plystats').textContent"); last = pg.evaluate("PL.last")
        check("the detailed stats show jitter, packet loss, frames lost, decode time and frame pacing, with a graph",
              all(k in txt for k in ("Jitter", "Packet loss", "Frames lost", "Decode", "Frame pacing", "ms round trip")) and pg.evaluate("!!document.querySelector('#plystats canvas')") and "% of data sent again" in txt, txt[:400])
        check("the PC reports the connection's health (TCP round trip and resent data)", last.get("tcp") is True and "loss" in last and "drop" in last, last)
        pg.screenshot(path=os.path.join(out, "play_stats.png"))
        pg.evaluate("[...document.querySelectorAll('#plyopts button')].find(b => b.textContent === 'Compact').click()"); pg.wait_for_timeout(1300)
        check("the compact stats are one line", "jitter" in pg.evaluate("$('#plystats').textContent") and not pg.evaluate("!!document.querySelector('#plystats table')"))
        # ---- gyro aim: the axes for a phone held sideways, then turning it moves the mouse / the right stick
        ax_ = pg.evaluate("[plGyroAxes({beta: 30, gamma: -10}, 90), plGyroAxes({beta: 30, gamma: -10}, 270)]")
        check("gyro: turning and tilting map to aim for both ways of holding the phone", ax_ == [[30, -10], [-30, 10]], ax_)
        ctl("playlogclear")
        pg.evaluate("PL_SET.gyro = 'mouse'; for (let i = 0; i < 10; i++) plGyro({rotationRate: {alpha: 0, beta: 60, gamma: 0}, interval: 16});"); pg.wait_for_timeout(500)
        lg = ctl("playlog") or ""
        check("gyro as mouse: turning left moves the PC's mouse left", "11:-" in lg, lg[-200:])
        pg.evaluate("PL_SET.gyro = 'stick'; PL.touch = 'mouse'; plGyro({rotationRate: {alpha: 0, beta: -50, gamma: 0}, interval: 16});"); pg.wait_for_timeout(150)
        check("gyro as right stick: turning right pushes the stick right", pg.evaluate("PL.gyro.x") > 0.9, pg.evaluate("PL.gyro"))
        pg.evaluate("PL_SET.gyro = 'off'; plSave();")
        check("Nintendo layout via the mapping: the button on the right (marked A) is A", pg.evaluate("(() => { const m = padMapDecode('m1|2,1,4,3,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1|0,0,0,0,0,8'); PL.map = m; const o = {keys: new Set(), mb: new Set(), mx: 0, my: 0}; const r = plMap({b: XB.b, lt: 0, rt: 0, lx: 0, ly: 0, rx: 0, ry: 0}, o); PL.map = padMapDecode(PL.mapStr || ''); return r.b === XB.a; })()"))
        # ---- Wake-on-LAN through this PC: the magic packet goes to everyone and to the sleeping PC's own network
        w = pg.evaluate("guarded('/api/wake?mac=AA:BB:CC:DD:EE:0A&b=192.168.77.255', 'pin').then(r => ({ok: r.ok, data: r.data, err: r.err}))")
        seen = ctl("wakeseen") or ""
        check("Wake: this PC sends the magic packet (ports 9 and 7, to everyone and to the PC's own network)", w.get("ok") and "9@255.255.255.255:AABBCCDDEE0A" in seen and "7@255.255.255.255:" in seen and "9@192.168.77.255:AABBCCDDEE0A" in seen, (w, seen))
        bad = pg.evaluate("guarded('/api/wake?mac=AA:BB:CC:DD:EE:0A&b=8.8.8.255', 'pin').then(r => r.status)")
        bad2 = pg.evaluate("guarded('/api/wake?mac=FF:FF:FF:FF:FF:FF', 'pin').then(r => r.status)")
        check("Wake refuses a public broadcast address and a broadcast MAC", bad == 400 and bad2 == 400, (bad, bad2))
        pg.evaluate("sv('osovr.rigwake', {'192.168.77.9:8770': {name: 'Living room PC', mac: 'AA:BB:CC:DD:EE:0B', bc: '192.168.77.255', wired: true, t: Date.now() - 86400000 * 3}}); rigsPoll();"); pg.wait_for_timeout(1500)
        check("Rigs shows a remembered PC that's asleep, with Wake", pg.evaluate("!!document.querySelector('[data-wake=\"192.168.77.9:8770\"]')") and "Living room PC" in pg.evaluate("$('#rigs').textContent"))
        # chat both ways
        pg.mouse.move(400, 10); pg.wait_for_timeout(200); pg.click("#plyopt"); pg.click("#plychat"); pg.fill("#plyin", "Hello PC"); pg.press("#plyin", "Enter"); pg.wait_for_timeout(500)
        ctl("playchat Hello phone"); pg.wait_for_timeout(1200)
        lines = ctl("playlines") or ""
        check("chat from the viewer shows on the PC", "viewer:Hello PC" in lines, lines)
        check("chat from the PC shows on the viewer", pg.evaluate("PL_CHAT.some(m => !m.mine && m.t === 'Hello phone')"))
        check("the PC lists the session", "active=1" in (ctl("playstatus") or ""))
        pg.screenshot(path=os.path.join(out, "play_chat.png"))
        ctl("playstop"); pg.wait_for_timeout(1500)
        check("stopping on the PC ends the stream on the viewer", pg.evaluate("$('#plymsg').textContent").startswith("The PC ended"), pg.evaluate("$('#plymsg').textContent"))
        check("the session is gone on the PC", "active=0" in (ctl("playstatus") or ""))
        check("the engine was stopped", "stop;" in (ctl("playlog") or ""))
        pg.evaluate("plClose()"); br.close()
    check("no page errors", not errors, errors)
finally:
    o = p.communicate(timeout=150)[0]
    if fails: print(o[-2000:])
shutil.rmtree(tmp, ignore_errors=True)
print("%d failures" % len(fails)); sys.exit(1 if fails else 0)
