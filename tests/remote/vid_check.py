# The smooth screen view end to end: the real server (remote_win.cpp + livepipe_win.cpp + avcenc.h, built for Linux by server_test.cpp, with a made-up
# 1920 x 1080 desktop that changes every frame) and the real phone page in Chromium, which enrolls, opens the screen view in Smooth video mode, decodes
# the H.264 with WebCodecs and draws it, then controls the PC with taps and typing. Usage: vid_check.py <build folder>   (cwd = source/)
import sys, os, subprocess, time, tempfile, shutil
out = sys.argv[1]
tmp = tempfile.mkdtemp(prefix="nft_vid_")
for d in ("lad", "prof"): os.makedirs(os.path.join(tmp, d))
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", NFT_TEST_DIR=tmp, LOCALAPPDATA=os.path.join(tmp, "lad"), USERPROFILE=os.path.join(tmp, "prof"))
PORT = 8770; fails = []
def check(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)))
    if not ok: fails.append(name)
def ctl(line, wait=3):
    of = os.path.join(tmp, "ctl.out")
    if os.path.exists(of): os.unlink(of)
    open(os.path.join(tmp, "ctl.in"), "w").write(line + "\n"); t0 = time.time()
    while time.time() - t0 < wait:
        if os.path.exists(of): time.sleep(0.05); return open(of).read()
        time.sleep(0.1)
    return None
inf = os.path.join(tmp, "info.txt")
p = subprocess.Popen([os.path.join(out, "server_test"), "75", "1", "1"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
t0 = time.time()
while time.time() - t0 < 12 and not os.path.exists(inf): time.sleep(0.1)
time.sleep(0.3); CODE, PIN, MTOK, CERT = open(inf).read().split()
try:
    from playwright.sync_api import sync_playwright
    errors = []
    with sync_playwright() as pw:
        br = pw.chromium.launch(args=["--no-sandbox"])
        ctx = br.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2)
        pg = ctx.new_page(); pg.on("pageerror", lambda e: errors.append(str(e))); pg.on("console", lambda m: print("     console:", m.text) if "av1" in m.text else None)
        cc = ctl("newcode"); pg.goto("http://127.0.0.1:%d/#e=%s" % (PORT, cc)); pg.wait_for_timeout(1500); ctl("approve")
        pg.wait_for_selector("#cover button:text-is('It matches')", timeout=9000); pg.click("#cover button:text-is('It matches')"); pg.wait_for_timeout(2500)
        ctl("screen 1"); ctl("control 1"); time.sleep(1.5)
        check("the browser has WebCodecs", pg.evaluate("LIVE_OK()"))
        pg.evaluate("PIN = '%s'; remember(); SCR.live = true;" % PIN)
        pg.evaluate("scrOpen()")
        pg.wait_for_timeout(1200)
        early = pg.evaluate("({mode: SCR.mode, frames: SCR.frames, msg: $('#scrmsg').textContent, dec: SCR.dec && SCR.dec.state})")
        check("Smooth video mode starts (not the pictures)", early["mode"] == "live", early)
        pg.wait_for_timeout(1500); pg.evaluate("SCR.t0 = performance.now(); SCR.frames = 0;"); f0 = time.time()
        pg.wait_for_timeout(5000)
        pg.on("console", lambda m: print("     console:", m.text) if "av1" in m.text else None)
        for c in ("av01.0.12M.08", "av01.0.08M.08", "av01.0.05M.08"):
            print("     AV1 decode", c, pg.evaluate("c=>VideoDecoder.isConfigSupported({codec:c,optimizeForLatency:true}).then(r=>r.supported).catch(e=>String(e))", c))
        print("     decoder:", pg.evaluate("({no: SCR.noAv1, av1: SCR.av1, msg: SCR.decMsg})"))
        st = pg.evaluate("({mode: SCR.mode, frames: SCR.frames, sw: SCR.sw, sh: SCR.sh, pc: SCR.pc, msg: $('#scrmsg').textContent, stat: $('#scrstat').textContent, sig: SCR.sig, dec: SCR.dec && SCR.dec.state})")
        import re; fps = int((re.match(r"(?:AV1 )?(\d+) fps", st["stat"]) or [0, 0])[1])   # the viewer's own count (it restarts its counter every few seconds)
        print("     viewer:", st["stat"]); print("     state:", {k: st[k] for k in ("mode", "sig", "dec", "sw", "sh", "msg")}, "pc:", st["pc"])
        check("frames are decoded and drawn", st["frames"] > 10 and st["dec"] == "configured", st)
        check("the picture is the whole 1920 x 1080 desktop (padding cropped)", st["sw"] == 1920 and st["sh"] == 1080, (st["sw"], st["sh"]))
        check("no 'Connecting' or error message left on the picture", st["msg"] == "", st["msg"])
        check("the status line reports the PC's side", st["pc"] and st["pc"]["fps"] > 0 and "PC " in st["stat"], st["stat"])
        check("the viewer chose AV1 and the PC sent it", "av01" in st["sig"], st["sig"])
        check("the phone shows at least 30 frames a second at 1920 x 1080 (AV1, sanitizer build, 2 cores: a normal build does far more)", fps >= 30, fps)
        pg.screenshot(path=os.path.join(out, "vid_live.png"))
        # control: a tap clicks, typing types
        pg.evaluate("SCR.ctlOn = true; ctlStop();")
        box = pg.query_selector("#scrcv").bounding_box()
        pg.mouse.click(box["x"] + box["width"] / 2, box["y"] + box["height"] / 2); pg.wait_for_timeout(400)
        pg.keyboard.type("Hi"); pg.wait_for_timeout(600)
        log = ctl("inputs") or ""
        print("     inputs:", log)
        check("a click in the viewer reaches the PC (move, press, release)", " d0," in " " + log and " u0," in " " + log and "m" in log, log)
        check("typing reaches the PC", "t72," in log and "t105," in log, log)
        pg.evaluate("scrClose()"); br.close()
    check("no page errors", not errors, errors)
finally:
    o = p.communicate(timeout=120)[0]
    if fails: print(o[-1500:])
shutil.rmtree(tmp, ignore_errors=True)
print("%d failures" % len(fails)); sys.exit(1 if fails else 0)
