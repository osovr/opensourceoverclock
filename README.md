# OSOVR (opensourceoverclock)

A small Windows app (one `.exe` of about 3 MB, no installer) that shows your processor, caches, mainboard,
memory, graphics cards, drives, network adapters and Windows details with live clocks and sensors, and tunes
the CPU (Intel power limits, AMD Ryzen limits and Curve Optimizer), NVIDIA, AMD and Intel Arc graphics cards,
graphics-card and motherboard fans, and laptop cooling modes. Your phone can watch and control it, other OSOVR
PCs on your network can be reached from the same phone page, and it can tell you when something is wrong.

Free and open source under the MIT licence. Every feature is in the app: no accounts, no subscription, no telemetry.

> **Status: version 0.1.0, first public release.** Every build is checked with unit tests and rendered
> previews of each tab on Linux, but real-hardware testing is still thin. Overclocking can damage hardware or
> lose data. Start with small steps, read the Safety section, and please report what you find (see
> [CONTRIBUTING.md](CONTRIBUTING.md)).

## Running it

- Windows 10 or 11, 64-bit.
- Download `opensourceoverclock.exe` from the Releases page, or build it (below), and double-click it. Nothing is installed.
- The exe is not code-signed, so Windows SmartScreen may say "Windows protected your PC". Click "More info", then "Run anyway".
- Reading works as a normal user. Changing anything (CPU, GPU, fans) and full mode need administrator rights:
  click "Restart as administrator" in the status bar.
- Settings live in `%LOCALAPPDATA%\osovr\settings.ini` (the access key, alert topic and Discord webhook are
  sealed with Windows' per-user protection). To remove the app, delete the exe and that folder.

If it will not start or crashes, run `CrashReport\Collect crash info.cmd`. It makes `upload-me-<date>.zip`;
`CrashReport\README.txt` lists exactly what it collects (nothing personal, and nothing is sent anywhere).

## Two hardware-access modes

| Mode | What it does |
| --- | --- |
| **Driver-free** (recommended for online games) | Loads no driver. Full specs, live clocks, Windows power mode and processor settings, NVIDIA GPU tuning and fan curves, live readings for every graphics card, CPU package power on Intel with Windows 11, Dell laptop fans and thermal modes. |
| **Full sensors with PawnIO** | Adds per-core CPU temperature, core voltage, exact clocks, package power, PL1/PL2 and AMD limits, DDR5 module details (SPD), motherboard fans and DRAM timings, through the open-source PawnIO driver by namazso. Needs administrator rights and the PawnIO files (see `third_party/pawnio/README.md`). |

PawnIO runs inside the Windows kernel, so some anti-cheat systems may react to it. If you play games with strict
anti-cheat, stay in driver-free mode. Driver-free mode uses only normal Windows functions and NVIDIA's own
driver libraries (`nvml.dll`, `nvapi64.dll`): no driver, no reading other programs' memory, no injection.

## What it does

- **Hardware pages:** CPU, caches, mainboard, memory and DDR5 modules, graphics, storage (health, SMART, NVMe log),
  network adapters, Windows, System Health score, all sensors, a session-long temperature graph with CSV export.
- **Tuning:** Intel PL1/PL2; Ryzen PPT/TDC/EDC, PBO scalar and Curve Optimizer; Windows processor settings; GPU clock
  and voltage offsets, clock ceiling and power limit (NVIDIA, AMD Overdrive8, Intel Arc); fan curves; laptop modes
  (Dell/Alienware, ASUS, Lenovo, MSI Katana); one-click auto-tuner; saved profiles, game profiles and Load on Startup.
- **Tests:** stress test, CPU benchmark with before/after reports, stability test, silicon lottery scan, frame-time analysis.
- **Overlay:** an in-game overlay (frames per second, temperatures, usage, network) drawn in its own click-through
  window, nothing loaded into the game; taskbar stats tiles.
- **Remote monitor:** an HTTPS phone dashboard (QR code and PIN) with fans, programs, volume, media, events, file drop,
  screen view and game streaming, all switched off until you turn them on; other OSOVR PCs on the network; an optional
  public link through Tailscale Funnel; `/api/live` JSON and `/metrics` for Prometheus.
- **Alerts:** Windows notifications, plus your phone through ntfy or a Discord webhook, for heat, blue screens,
  unclean restarts, worse drive health and low space; a weekly report.

## Safety

- GPU changes run as a 60-second test and revert on their own at 90 °C, if the card stops responding, or if you do
  not press Keep within 15 seconds. Offsets reset when the PC or driver restarts.
- GPU fans return to the card's own control when the app closes, crashes or Windows shuts down. Fan fail-safes go to
  full speed at a temperature you choose and if readings stop for 3 seconds.
- Processor power limits reset at every Windows restart. Power-limit and processor-setting changes go through Safe
  Preview (15 seconds to press Keep).
- If OSOVR or Windows stops within two minutes of a startup profile being applied, the next startup skips it once.
- Remote features are off by default, need the access key, and only answer on networks Windows calls Private,
  this PC and Tailscale. Fan, action, program, media, event and file commands are refused through the public link.

## Building from source

Needs LLVM 16 or newer (`clang++`, `lld-link`, `llvm-lib`, `llvm-rc`) and Python 3. No Windows SDK or Visual Studio:
the import libraries are generated from `src/win.h`.

```sh
./build.sh          # -> build/opensourceoverclock.exe (also runs tools/pecheck.py on the result)
bash tests/run_tests.sh          # unit tests, with sanitizers (g++)
bash tests/remote/run_all.sh     # web server, dashboard and Funnel checks (needs Playwright)
bash tests/preview/run_preview.sh  # renders every page to PNG (needs Pillow)
tools/package.sh 0.1.0 out       # release zip (needs the PawnIO files in third_party/pawnio)
```

`build/opensourceoverclock.map` turns addresses in crash reports into function names.

## Credits and licences

OSOVR is MIT licensed (see `LICENSE`). PawnIO and its modules (LGPL-2.1), the Jersey 25, Stack Sans Headline and
Press Start 2P fonts (SIL OFL 1.1), and the public documentation the readings are based on are listed in
`THIRD-PARTY-NOTICES.txt`. Thanks to namazso for PawnIO, and to Intel's PresentMon and NVIDIA FrameView for the
frames-per-second method and overlay approach.
