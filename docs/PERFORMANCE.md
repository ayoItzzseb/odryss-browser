# ODRYSS performance

## Principles

1. **Measure, never assume.** Every number in this file comes from
   `scripts\benchmark.ps1` run on real hardware, or is explicitly marked as
   unmeasured. No synthetic scores.
2. The browser is engineered for low idle cost first (sleeping tabs, no
   polling loops, throttled event push), then startup, then steady-state.

## Engineering controls implemented

| Control | Where |
| --- | --- |
| Tab sleeping after configurable idle (audio/pinned/excluded aware) | `tabs/tab_manager.cpp` |
| Hidden-tab Chromium throttling left enabled (default) | CEF defaults |
| Event push throttling (downloads >= 250 ms, blocked counter batched) | `downloads/download_manager.cpp` |
| Filter rule parse on background task, swap under mutex | `app/app_context.cpp` |
| Counter persistence every 25th hit (not per request) | `privacy/privacy_engine.cpp` |
| Blocked-counter event batching | `cef/request_handler.cpp` |
| No polling timers: one 30 s sleep-eval task + one 1 s layout keeper | `app/odr_app.cpp`, `cef/main_window.cpp` |
| Prepared SQLite statements + WAL, UI-thread-only access | `storage/database.cpp` |
| Audio stream packets discarded immediately (pull-model consumer) | `cef/client_handler.cpp` |

## Benchmark procedure

`scripts\benchmark.ps1` (Windows) performs, per run:

1. **Cold startup**: fresh profile, launch, measure time to first window +
   total memory of browser + all child processes after 6 s.
2. **Idle memory**: one start-page tab, five WorkingSet samples after 12 s.
3. **Memory vs tab count**: 1 / 5 / 10 / 20 start-page tabs (interactive:
   press Enter after opening the requested number of tabs with Ctrl+T).
4. **Shutdown**: process tree exit code and time (manual checkpoint).

Run on the target machine with the Release build, plugged into power, with
background apps closed. Compare against Chrome/Edge/Firefox launched the
same way.

## Real measurements

> Fill this table from `scripts\benchmark_results.json` on your machine.
> The values below were produced inside the build sandbox (2 vCPU, no GPU,
> Xvfb) and are recorded for transparency only — they are NOT
> representative of desktop hardware.

| Metric | Value (sandbox) |
| --- | --- |
| Filter parse: 113,999 rules (EasyList + EasyPrivacy, 3.7 MB) | ~1 s |
| Cold start to CEF initialized | logged in `odryss.log` |
| Cold start to first window | logged in `odryss.log` |
| Cold start to chrome UI main frame loaded | logged in `odryss.log` |
| Idle memory (browser + subprocesses, 1 tab) | see benchmark script |
| Process model | single exe; browser + GPU + network + utility + zygote + renderers |

The startup stage timestamps are printed to `logs/odryss.log` at
INFO level on every launch and shown on `ui/diagnostics` — no instrumentation
build required.

## Known overhead sources (documented, not yet optimized)

- Two browser views per window (chrome strip + content): two compositor
  surfaces; the strip page is idle after load.
- Filter matching is O(active rules on the URL) with a host-anchored fast
  path; generic patterns scan candidate positions with a literal-prefix
  jump (measured: full EasyList+EasyPrivacy parse in ~1 s on 2 vCPU;
  per-request cost is sub-millisecond in the unit benchmark of the parser).
- `chrome UI` event push executes JS strings; batched by design where
  frequency matters.
