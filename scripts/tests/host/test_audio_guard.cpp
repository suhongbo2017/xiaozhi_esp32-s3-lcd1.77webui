// Host test for the audio task guards in main/audio/afe_fetch_guard.h.
// Build: g++ -std=c++17 -pthread -I main/audio scripts/tests/host/test_audio_guard.cpp

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "afe_fetch_guard.h"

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

void TestFeedGuardNormalAndResume() {
    AfeFetchGuard guard;
    // Normal feed accepted keeps the guard idle.
    guard.OnFeedAccepted(1000);
    auto d = guard.BeforeFeed(1030, 1030);
    CHECK(!d.skip_feed);
    CHECK(!d.request_reboot);
    CHECK(!guard.stalled());

    // Ringbuffer full: first drop enters stalled and suppresses further feed.
    CHECK(guard.OnFeedDropped(2000, 1980));
    CHECK(guard.stalled());
    d = guard.BeforeFeed(2010, 1980);
    CHECK(d.skip_feed);
    CHECK(!d.request_reboot);

    // A new fetch heartbeat proves fetch is alive: feeding resumes.
    d = guard.BeforeFeed(2040, 2020);
    CHECK(!d.skip_feed);
    CHECK(!d.request_reboot);
    CHECK(!guard.stalled());
}

void TestFeedGuardStallRebootBoundary() {
    AfeFetchGuard guard;
    CHECK(guard.OnFeedDropped(1000, 900));
    auto d = guard.BeforeFeed(1000 + AfeFetchGuard::kRebootAfterMs - 1, 900);
    CHECK(d.skip_feed);
    CHECK(!d.request_reboot);

    d = guard.BeforeFeed(1000 + AfeFetchGuard::kRebootAfterMs, 900);
    CHECK(d.skip_feed);
    CHECK(d.request_reboot);
}

void TestFeedGuardHeartbeatRestartsStallWindow() {
    AfeFetchGuard guard;
    CHECK(guard.OnFeedDropped(1000, 500));
    // Fetch returned while we were suppressed; guard resumes.
    auto d = guard.BeforeFeed(1200, 900);
    CHECK(!d.skip_feed);

    // New drop starts a fresh stall window from 1300, not 1000.
    CHECK(guard.OnFeedDropped(1300, 900));
    d = guard.BeforeFeed(1300 + AfeFetchGuard::kRebootAfterMs - 1, 900);
    CHECK(d.skip_feed);
    CHECK(!d.request_reboot);
    d = guard.BeforeFeed(1300 + AfeFetchGuard::kRebootAfterMs, 900);
    CHECK(d.request_reboot);
}

void TestFeedGuardResetClearsStall() {
    AfeFetchGuard guard;
    CHECK(guard.OnFeedDropped(1000, 500));
    guard.Reset();
    CHECK(!guard.stalled());
    auto d = guard.BeforeFeed(100000, 500);
    CHECK(!d.skip_feed);
    CHECK(!d.request_reboot);
}

void TestInputPacer() {
    AudioInputPacer pacer(10, 3);

    // Normal blocking reads (~10ms) never trigger throttling.
    for (int i = 0; i < 10; ++i) {
        CHECK(!pacer.Update(true, 10));
    }
    CHECK(!pacer.throttled());

    // Instant "successful" reads: allow two, throttle from the third onward.
    CHECK(!pacer.Update(true, 0));
    CHECK(!pacer.Update(true, 1));
    CHECK(pacer.Update(true, 0));
    CHECK(pacer.throttled());
    CHECK(pacer.Update(true, 2));

    // A real blocking read clears the throttled state.
    CHECK(!pacer.Update(true, 9));
    CHECK(!pacer.throttled());

    // A failed read resets pacing; the caller adds its own retry delay.
    CHECK(!pacer.Update(true, 0));
    CHECK(!pacer.Update(true, 0));
    CHECK(!pacer.Update(false, 0));
    CHECK(!pacer.Update(true, 0));
    CHECK(!pacer.Update(true, 0));
    CHECK(pacer.Update(true, 0));
}

void TestThreadedStallRecovery() {
    // Simulate the field failure: feed keeps running while the fetch task is
    // unscheduled, then fetch becomes runnable again before the reboot window.
    AfeFetchGuard guard;
    std::atomic<int64_t> heartbeat{1000};
    std::atomic<bool> saw_suppression{false};
    std::atomic<bool> resumed{false};
    std::atomic<bool> reboot_requested{false};

    std::thread fetch([&]() {
        while (!saw_suppression.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        heartbeat.store(1600, std::memory_order_release);
    });

    CHECK(guard.OnFeedDropped(2000, heartbeat.load()));
    bool signalled = false;
    for (int64_t t = 2010; t <= 2010 + AfeFetchGuard::kRebootAfterMs + 200; t += 50) {
        if (!signalled && t >= 2050) {
            signalled = true;
            saw_suppression.store(true, std::memory_order_release);
        }
        const auto d = guard.BeforeFeed(t, heartbeat.load());
        if (d.request_reboot) {
            reboot_requested.store(true);
        }
        if (!d.skip_feed) {
            resumed.store(true);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!signalled) {
        saw_suppression.store(true, std::memory_order_release);
    }
    fetch.join();
    CHECK(resumed.load());
    CHECK(!reboot_requested.load());
}

}  // namespace

int main() {
    TestFeedGuardNormalAndResume();
    TestFeedGuardStallRebootBoundary();
    TestFeedGuardHeartbeatRestartsStallWindow();
    TestFeedGuardResetClearsStall();
    TestInputPacer();
    TestThreadedStallRecovery();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("audio guard host tests passed");
    return 0;
}
