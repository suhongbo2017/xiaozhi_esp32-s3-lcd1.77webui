// Host test for the application watchdog policy in main/watchdog/watchdog_policy.h.
// Build: g++ -std=c++17 -pthread -I main/watchdog scripts/tests/host/test_watchdog.cpp

#include <cstdio>

#include "watchdog_policy.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                         #cond);                                                 \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

WatchdogThreshold Threshold(WatchdogChannel channel) {
    return kWatchdogThresholds[static_cast<size_t>(channel)];
}

void TestThresholdTable() {
    CHECK(kWatchdogChannelCount == 4);
    for (size_t i = 0; i < kWatchdogChannelCount; ++i) {
        CHECK(kWatchdogThresholds[i].warn_ms > 0);
        CHECK(kWatchdogThresholds[i].reset_ms > kWatchdogThresholds[i].warn_ms);
    }
    CHECK(Threshold(WatchdogChannel::kMain).reset_ms >= 15000);
    CHECK(Threshold(WatchdogChannel::kDisplay).reset_ms >= 10000);
}

void TestWarnOnlyOnceThenReset() {
    WatchdogPolicy policy;
    policy.Reset(1000);
    const auto th = Threshold(WatchdogChannel::kMain);
    policy.SetRequired(WatchdogChannel::kMain, true, 1000);

    CHECK(policy.Check(WatchdogChannel::kMain, 1000 + th.warn_ms - 1).action ==
          WatchdogAction::kNone);

    auto warn = policy.Check(WatchdogChannel::kMain, 1000 + th.warn_ms);
    CHECK(warn.action == WatchdogAction::kWarn);
    CHECK(warn.channel == WatchdogChannel::kMain);
    CHECK(warn.stale_ms == th.warn_ms);
    CHECK(warn.threshold.warn_ms == th.warn_ms);
    CHECK(warn.threshold.reset_ms == th.reset_ms);

    // Warning is emitted once per stall episode.
    CHECK(policy.Check(WatchdogChannel::kMain, 1000 + th.warn_ms + 500).action ==
          WatchdogAction::kNone);
    CHECK(policy.Check(WatchdogChannel::kMain, 1000 + th.reset_ms - 1).action ==
          WatchdogAction::kNone);

    auto reset = policy.Check(WatchdogChannel::kMain, 1000 + th.reset_ms);
    CHECK(reset.action == WatchdogAction::kReset);
    CHECK(reset.channel == WatchdogChannel::kMain);
    CHECK(reset.stale_ms == th.reset_ms);
}

void TestKickClearsWarning() {
    WatchdogPolicy policy;
    policy.Reset(0);
    const auto th = Threshold(WatchdogChannel::kAudioInput);
    policy.SetRequired(WatchdogChannel::kAudioInput, true, 1000);

    // Kick before warn simply moves the baseline.
    policy.Kick(WatchdogChannel::kAudioInput, 1000 + th.warn_ms - 10);
    CHECK(policy.Check(WatchdogChannel::kAudioInput, 1000 + th.warn_ms).action ==
          WatchdogAction::kNone);

    CHECK(policy.Check(WatchdogChannel::kAudioInput,
                       1000 + th.warn_ms - 10 + th.warn_ms).action == WatchdogAction::kWarn);

    // Progress after a warning clears it; a later stall warns again.
    policy.Kick(WatchdogChannel::kAudioInput, 1000 + 2 * th.warn_ms + 10);
    CHECK(policy.Check(WatchdogChannel::kAudioInput,
                       1000 + 3 * th.warn_ms + 5).action == WatchdogAction::kNone);
    CHECK(policy.Check(WatchdogChannel::kAudioInput,
                       1000 + 3 * th.warn_ms + 10).action == WatchdogAction::kWarn);
    CHECK(policy.Check(WatchdogChannel::kAudioInput,
                       1000 + 4 * th.warn_ms + 1000).action == WatchdogAction::kNone);
}

void TestNotRequiredNeverTimesOut() {
    WatchdogPolicy policy;
    policy.Reset(0);
    policy.SetRequired(WatchdogChannel::kAudioAfe, false, 0);
    CHECK(!policy.required(WatchdogChannel::kAudioAfe));
    CHECK(policy.Check(WatchdogChannel::kAudioAfe, 10000000).action == WatchdogAction::kNone);

    // Disabling after a warning also clears it and stops the countdown.
    const auto th = Threshold(WatchdogChannel::kAudioAfe);
    policy.SetRequired(WatchdogChannel::kAudioAfe, true, 100);
    CHECK(policy.Check(WatchdogChannel::kAudioAfe, 100 + th.warn_ms).action ==
          WatchdogAction::kWarn);
    policy.SetRequired(WatchdogChannel::kAudioAfe, false, 100 + th.warn_ms + 1);
    CHECK(policy.Check(WatchdogChannel::kAudioAfe, 10000000).action == WatchdogAction::kNone);
}

void TestSetRequiredTrueSeedsAndResetsBaseline() {
    WatchdogPolicy policy;
    policy.Reset(0);
    const auto th = Threshold(WatchdogChannel::kDisplay);

    // false -> true seeds the heartbeat at now_ms.
    policy.SetRequired(WatchdogChannel::kDisplay, true, 5000);
    CHECK(policy.last_kick_ms(WatchdogChannel::kDisplay) == 5000);
    CHECK(policy.Check(WatchdogChannel::kDisplay, 5000 + th.warn_ms - 1).action ==
          WatchdogAction::kNone);
    CHECK(policy.Check(WatchdogChannel::kDisplay, 5000 + th.warn_ms).action ==
          WatchdogAction::kWarn);

    // true -> true is a no-op: it must not hide a live stall.
    policy.SetRequired(WatchdogChannel::kDisplay, true, 5000 + th.warn_ms + 1);
    CHECK(policy.last_kick_ms(WatchdogChannel::kDisplay) == 5000);
    CHECK(policy.Check(WatchdogChannel::kDisplay, 5000 + th.reset_ms).action ==
          WatchdogAction::kReset);

    // Disable and re-enable seeds a fresh baseline and clears warning state.
    policy.SetRequired(WatchdogChannel::kDisplay, false, 50000);
    policy.SetRequired(WatchdogChannel::kDisplay, true, 60000);
    CHECK(policy.last_kick_ms(WatchdogChannel::kDisplay) == 60000);
    const int64_t warn_at = 60000 + th.warn_ms;
    CHECK(policy.Check(WatchdogChannel::kDisplay, warn_at).action == WatchdogAction::kWarn);
    policy.SetRequired(WatchdogChannel::kDisplay, false, warn_at + 1);
    policy.SetRequired(WatchdogChannel::kDisplay, true, 70000);
    CHECK(policy.Check(WatchdogChannel::kDisplay, 70000 + th.warn_ms).action ==
          WatchdogAction::kWarn);
}

void TestSuspendSkipsChecks() {
    WatchdogPolicy policy;
    policy.Reset(0);
    policy.SetRequired(WatchdogChannel::kMain, true, 0);
    const auto th = Threshold(WatchdogChannel::kMain);
    CHECK(policy.Check(WatchdogChannel::kMain, th.warn_ms).action == WatchdogAction::kWarn);

    policy.Suspend();
    CHECK(policy.suspended());
    CHECK(policy.Check(WatchdogChannel::kMain, th.reset_ms * 100).action ==
          WatchdogAction::kNone);
    WatchdogEvent events[kWatchdogChannelCount];
    CHECK(policy.CheckAll(th.reset_ms * 100, events, kWatchdogChannelCount) == 0);
}

void TestResumeRebasesRequiredChannels() {
    WatchdogPolicy policy;
    policy.Reset(0);
    const auto main_th = Threshold(WatchdogChannel::kMain);
    const auto display_th = Threshold(WatchdogChannel::kDisplay);
    policy.SetRequired(WatchdogChannel::kMain, true, 0);
    policy.SetRequired(WatchdogChannel::kDisplay, true, 0);

    // Both channels are stale (main even warned) when suspend begins.
    CHECK(policy.Check(WatchdogChannel::kMain, main_th.warn_ms).action ==
          WatchdogAction::kWarn);
    policy.Suspend();
    const int64_t wake_at = 300000;
    policy.Resume(wake_at);
    CHECK(!policy.suspended());
    CHECK(policy.last_kick_ms(WatchdogChannel::kMain) == wake_at);
    CHECK(policy.last_kick_ms(WatchdogChannel::kDisplay) == wake_at);

    // No immediate reset; full thresholds apply from resume.
    CHECK(policy.Check(WatchdogChannel::kMain, wake_at + main_th.warn_ms - 1).action ==
          WatchdogAction::kNone);
    CHECK(policy.Check(WatchdogChannel::kDisplay, wake_at + display_th.warn_ms - 1).action ==
          WatchdogAction::kNone);
    // Warning state was cleared by Resume.
    CHECK(policy.Check(WatchdogChannel::kMain, wake_at + main_th.warn_ms).action ==
          WatchdogAction::kWarn);
    CHECK(policy.Check(WatchdogChannel::kDisplay, wake_at + display_th.warn_ms).action ==
          WatchdogAction::kWarn);
    CHECK(policy.Check(WatchdogChannel::kMain, wake_at + main_th.reset_ms).action ==
          WatchdogAction::kReset);
}

void TestCheckAllReportsMultipleChannels() {
    WatchdogPolicy policy;
    policy.Reset(0);
    policy.SetRequired(WatchdogChannel::kMain, true, 0);
    policy.SetRequired(WatchdogChannel::kDisplay, true, 0);
    WatchdogEvent events[kWatchdogChannelCount];

    const auto display_th = Threshold(WatchdogChannel::kDisplay);
    size_t count = policy.CheckAll(display_th.warn_ms, events, kWatchdogChannelCount);
    CHECK(count == 1);
    CHECK(events[0].channel == WatchdogChannel::kDisplay);
    CHECK(events[0].action == WatchdogAction::kWarn);
    CHECK(events[0].stale_ms == display_th.warn_ms);

    const auto main_th = Threshold(WatchdogChannel::kMain);
    count = policy.CheckAll(main_th.reset_ms, events, kWatchdogChannelCount);
    CHECK(count == 2);
    CHECK(events[0].channel == WatchdogChannel::kMain);
    CHECK(events[0].action == WatchdogAction::kReset);
    CHECK(events[1].channel == WatchdogChannel::kDisplay);
    CHECK(events[1].action == WatchdogAction::kReset);

    // Respect capacity without out-of-bounds writes.
    count = policy.CheckAll(main_th.reset_ms + 1, events, 1);
    CHECK(count == 1);
}

}  // namespace

int main() {
    TestThresholdTable();
    TestWarnOnlyOnceThenReset();
    TestKickClearsWarning();
    TestNotRequiredNeverTimesOut();
    TestSetRequiredTrueSeedsAndResetsBaseline();
    TestSuspendSkipsChecks();
    TestResumeRebasesRequiredChannels();
    TestCheckAllReportsMultipleChannels();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("watchdog policy host tests passed");
    return 0;
}
