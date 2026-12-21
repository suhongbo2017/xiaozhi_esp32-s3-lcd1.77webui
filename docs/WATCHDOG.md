# Application Watchdog

Health supervision lives in `main/watchdog/`. The policy
(`WatchdogPolicy` in `watchdog_policy.h`) is RTOS-free and host-tested; a single
low-priority FreeRTOS task `app_wd` (core 1, priority 2, stack 3072, 1 s check)
samples atomic heartbeats. It does not take LVGL/audio/app locks and does not
enable the global hardware task watchdog.

Only channels that are explicitly required are judged:

| Channel | Required when | Heartbeat | Warn / Reset |
| --- | --- | --- | --- |
| `kMain` | `Application::Run()` event loop | Every loop iteration | 8 s / 20 s |
| `kDisplay` | `LcdDisplay::SetupUI()` completed | LVGL 1 s timer | 5 s / 15 s |
| `kAudioInput` | `AudioInputTask` has an active input bit and is not stopping | Each capture/feed iteration | 2 s / 6 s |
| `kAudioAfe` | `AfeAudioEngine::ProcessingTask` has `kAfeActive` | Each `fetch_with_delay()` return | 2 s / 6 s |

Idle waits, sleep, stopped audio, and missing codecs stay `required=false` and
cannot reset. `Suspend()`/`Resume()` cover light sleep and firmware upgrade;
`Resume()` rebases every required channel so waking up cannot immediately trip
a reset. A warning logs once per stall episode and clears when the channel
kicks again.

A reset logs the channel and stale duration, stores the reason in
`RTC_NOINIT` memory, and calls `esp_restart()`. On the next boot `Init()` logs
`Previous reset was triggered by watchdog: channel=... stale=... ms` (magic
checked, power-on garbage ignored). Thresholds live in
`kWatchdogThresholds` in `main/watchdog/watchdog_policy.h`.

Host test: `python -m unittest scripts.tests.test_watchdog -v` (set `CXX` if the
compiler is not on `PATH`).
