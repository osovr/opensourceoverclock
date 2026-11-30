#!/usr/bin/env python3
# A stand-in for tailscale.exe in the Funnel test: answers the commands OSOVR runs from a state file
# (FAKE_TS_STATE) the test edits, and logs every call (FAKE_TS_LOG).
import json, os, sys, time
st_path, log = os.environ["FAKE_TS_STATE"], os.environ["FAKE_TS_LOG"]
args = sys.argv[1:]
with open(log, "a") as f: f.write(" ".join(args) + "\n")
def load():
    with open(st_path) as f: return json.load(f)
def save(s):
    tmp = st_path + ".tmp"
    with open(tmp, "w") as f: json.dump(s, f)
    os.replace(tmp, st_path)
s = load()
host = "steve-laptop.tail9f3c2.ts.net"
def ours(port): return {"TCP": {"443": {"HTTPS": True}}, "Web": {host + ":443": {"Handlers": {"/": {"Proxy": "https+insecure://127.0.0.1:%d" % port}}}}, "AllowFunnel": {host + ":443": True}}
if args == ["status", "--json"]:
    if s.get("daemon_down"): print("failed to connect to local tailscaled; it doesn't appear to be running"); sys.exit(1)
    print(json.dumps({"Version": "1.90.6", "BackendState": s["backend"], "Self": {"HostName": "STEVE-LAPTOP", "DNSName": host + "." if s["backend"] == "Running" else "", "Online": s["backend"] == "Running"}, "Peer": {}}, indent=2))
elif args == ["funnel", "status", "--json"]:
    print(json.dumps(s.get("serve") or {}, indent=2))
elif args[:2] == ["funnel", "--bg"]:
    port = int(args[2].rsplit(":", 1)[1])   # OSOVR now sends https+insecure://127.0.0.1:<port> (its own server speaks HTTPS)
    if s.get("fail"): print("error: " + s["fail"], flush=True); sys.exit(1)
    if s.get("serve"): print("error: background serve config already exists; turn it off first", flush=True); sys.exit(1)
    if not s.get("funnelEnabled"):
        print("Funnel is not enabled on your tailnet.\nTo enable, visit:\n\n         https://login.tailscale.com/f/funnel?node=nTEST123\n", flush=True)
        while not load().get("funnelEnabled"): time.sleep(0.2)
        print("Success.", flush=True)
    s = load(); s["serve"] = ours(port); save(s)
    print("Available on the internet:\n\nhttps://%s/\n|-- / proxy https+insecure://127.0.0.1:%d\n\nServe started and running in the background.\nTo disable the proxy, run: tailscale funnel --https=443 off" % (host, port), flush=True)
elif args == ["funnel", "--https=443", "off"]:
    s["serve"] = {}; save(s)
else:
    print("unknown command: " + " ".join(args)); sys.exit(2)
