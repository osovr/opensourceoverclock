# Contributing to OSOVR

Bug reports, hardware reports and pull requests are welcome.

- **Hardware that misreads or misbehaves:** open an issue with the Export report text (bottom right in the app)
  and your CPU, GPU, board or laptop model. Reports from real machines are the most useful thing you can send.
- **Crashes:** run `CrashReport\Collect crash info.cmd` and attach the zip it makes.
- **Code:** the app is freestanding C++ (no C runtime) built with clang and lld-link, no Windows SDK needed.
  Run `./build.sh`, `bash tests/run_tests.sh` and `bash tests/remote/run_all.sh` before opening a pull request.
  For UI changes, run `bash tests/preview/run_preview.sh` and check the rendered pages look right
  (alignment, spacing, consistency), not just that they render.
- Anything that writes to hardware (power limits, voltages, fans) needs a safe default, a fail-safe and a note
  in the README's safety section.

By contributing you agree your work is released under the MIT licence in `LICENSE`.
