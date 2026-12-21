#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * RTOS-independent policy for the application health watchdog.
 *
 * Each monitored task owns one channel. Tasks only update their channel via
 * Kick()/SetRequired()/Suspend()/Resume(); the supervisor task samples the
 * atomics from CheckAll() and turns warnings (> warn_ms) and resets
 * (> reset_ms) into log lines or esp_restart().
 *
 * Kept free of FreeRTOS/ESP-IDF headers so host tests exercise the exact
 * production state machine (scripts/tests/host/test_watchdog.cpp).
 */

enum class WatchdogChannel : uint8_t {
    kMain = 0,
    kDisplay = 1,
    kAudioInput = 2,
    kAudioAfe = 3,
    kCount = 4,
};

struct WatchdogThreshold {
    int64_t warn_ms;
    int64_t reset_ms;
};

inline constexpr std::size_t kWatchdogChannelCount =
    static_cast<std::size_t>(WatchdogChannel::kCount);

// Main loop: clock tick wakes it every second; allow slow scheduled work up to
// 8s before warning, reset after 20s. Display refresh: LVGL timer kicks every
// 1s; a stalled LVGL task is reset after 15s. Audio tasks run every ~10-200ms
// when active; 2s/6s tolerates codec warmup, resampling and error retries.
inline constexpr WatchdogThreshold kWatchdogThresholds[kWatchdogChannelCount] = {
    {8000, 20000},  // kMain
    {5000, 15000},  // kDisplay
    {2000, 6000},   // kAudioInput
    {2000, 6000},   // kAudioAfe
};

enum class WatchdogAction : uint8_t {
    kNone = 0,
    kWarn = 1,
    kReset = 2,
};

struct WatchdogEvent {
    WatchdogChannel channel = WatchdogChannel::kMain;
    WatchdogAction action = WatchdogAction::kNone;
    int64_t stale_ms = 0;
    WatchdogThreshold threshold = {0, 0};
};

class WatchdogPolicy {
public:
    WatchdogPolicy() = default;

    void Reset(int64_t now_ms) {
        for (std::size_t i = 0; i < kWatchdogChannelCount; ++i) {
            required_[i].store(false, std::memory_order_relaxed);
            warned_[i].store(false, std::memory_order_relaxed);
            last_kick_ms_[i].store(now_ms, std::memory_order_relaxed);
        }
        suspended_.store(false, std::memory_order_release);
    }

    // Heartbeat from a monitored task. Also clears a pending warning.
    void Kick(WatchdogChannel channel, int64_t now_ms) {
        const std::size_t index = Index(channel);
        last_kick_ms_[index].store(now_ms, std::memory_order_release);
        warned_[index].store(false, std::memory_order_release);
    }

    // A channel is only judged while required is true. false -> true seeds the
    // heartbeat at now_ms so a newly-started task gets a full window.
    void SetRequired(WatchdogChannel channel, bool required, int64_t now_ms) {
        const std::size_t index = Index(channel);
        if (!required) {
            required_[index].store(false, std::memory_order_release);
            warned_[index].store(false, std::memory_order_release);
            return;
        }
        if (!required_[index].load(std::memory_order_acquire)) {
            // Publish the fresh timestamp before enabling the channel.
            last_kick_ms_[index].store(now_ms, std::memory_order_release);
            warned_[index].store(false, std::memory_order_release);
            required_[index].store(true, std::memory_order_release);
        }
    }

    // Skip all checks (light sleep, OTA/firmware update, known long blocks).
    void Suspend() { suspended_.store(true, std::memory_order_release); }

    // Re-enable checks and restart the clock for every required channel so a
    // just-resumed system cannot reset on stale pre-suspend timestamps.
    void Resume(int64_t now_ms) {
        for (std::size_t i = 0; i < kWatchdogChannelCount; ++i) {
            if (required_[i].load(std::memory_order_acquire)) {
                last_kick_ms_[i].store(now_ms, std::memory_order_release);
                warned_[i].store(false, std::memory_order_release);
            }
        }
        suspended_.store(false, std::memory_order_release);
    }

    bool suspended() const { return suspended_.load(std::memory_order_acquire); }

    bool required(WatchdogChannel channel) const {
        return required_[Index(channel)].load(std::memory_order_acquire);
    }

    int64_t last_kick_ms(WatchdogChannel channel) const {
        return last_kick_ms_[Index(channel)].load(std::memory_order_acquire);
    }

    // Sample one channel. Returns kWarn at most once until the channel kicks,
    // toggles required, or resumes; returns kReset once reset_ms is exceeded.
    WatchdogEvent Check(WatchdogChannel channel, int64_t now_ms) {
        const std::size_t index = Index(channel);
        WatchdogEvent event;
        event.channel = channel;
        event.threshold = kWatchdogThresholds[index];

        if (suspended_.load(std::memory_order_acquire) ||
            !required_[index].load(std::memory_order_acquire)) {
            return event;
        }

        int64_t stale_ms = now_ms - last_kick_ms_[index].load(std::memory_order_acquire);
        if (stale_ms < 0) {
            stale_ms = 0;
        }
        if (stale_ms >= event.threshold.reset_ms) {
            event.action = WatchdogAction::kReset;
            event.stale_ms = stale_ms;
            return event;
        }
        if (stale_ms >= event.threshold.warn_ms &&
            !warned_[index].exchange(true, std::memory_order_acq_rel)) {
            event.action = WatchdogAction::kWarn;
            event.stale_ms = stale_ms;
        }
        return event;
    }

    // Sample all channels; appends up to max_events non-idle events and
    // returns the number appended.
    std::size_t CheckAll(int64_t now_ms, WatchdogEvent* events, std::size_t max_events) {
        if (events == nullptr || max_events == 0) {
            return 0;
        }
        std::size_t count = 0;
        for (std::size_t i = 0; i < kWatchdogChannelCount; ++i) {
            WatchdogEvent event = Check(static_cast<WatchdogChannel>(i), now_ms);
            if (event.action != WatchdogAction::kNone && count < max_events) {
                events[count++] = event;
            }
        }
        return count;
    }

private:
    static std::size_t Index(WatchdogChannel channel) {
        return static_cast<std::size_t>(channel);
    }

    std::atomic<bool> required_[kWatchdogChannelCount] = {};
    std::atomic<bool> warned_[kWatchdogChannelCount] = {};
    std::atomic<int64_t> last_kick_ms_[kWatchdogChannelCount] = {};
    std::atomic<bool> suspended_{false};
};
