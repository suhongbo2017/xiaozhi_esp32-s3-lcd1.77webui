#pragma once

#include <cstdint>

/*
 * Small, host-testable guards for the audio pipeline.
 *
 * AfeFetchGuard breaks the "feed floods a full AFE ringbuffer while fetch is
 * starved" livelock. When afe feed reports a drop (the AFE ringbuffer is full),
 * the guard pauses feeding and yields CPU back to the fetch task. Feeding only
 * resumes after the fetch heartbeat advances. If fetch makes no progress for
 * kRebootAfterMs, the caller is told to perform a safe restart.
 *
 * The guard itself has no RTOS dependency: callers pass monotonic timestamps in
 * milliseconds. AfeAudioEngine calls it from the audio input task under
 * input_buffer_mutex_; the fetch task only updates the heartbeat atomically.
 */
class AfeFetchGuard {
public:
    static constexpr int64_t kRebootAfterMs = 3000;

    struct Decision {
        bool skip_feed = false;
        bool request_reboot = false;
    };

    /** Called before feeding a new chunk while the engine is active. */
    Decision BeforeFeed(int64_t now_ms, int64_t heartbeat_ms) {
        if (!stalled_) {
            return {};
        }
        if (heartbeat_ms != last_heartbeat_ms_) {
            // Fetch made progress while feeding was paused: resume normally.
            stalled_ = false;
            last_heartbeat_ms_ = heartbeat_ms;
            return {};
        }
        if (now_ms - stall_started_ms_ >= kRebootAfterMs) {
            return {true, true};
        }
        return {true, false};
    }

    /**
     * Called when afe_feed() reports a drop (return value <= 0).
     * Returns true on the transition into the stalled state.
     */
    bool OnFeedDropped(int64_t now_ms, int64_t heartbeat_ms) {
        if (!stalled_) {
            stalled_ = true;
            stall_started_ms_ = now_ms;
            last_heartbeat_ms_ = heartbeat_ms;
            return true;
        }
        if (heartbeat_ms != last_heartbeat_ms_) {
            // Progress happened between two drops; restart the stall window.
            stall_started_ms_ = now_ms;
            last_heartbeat_ms_ = heartbeat_ms;
        }
        return false;
    }

    void OnFeedAccepted(int64_t heartbeat_ms) {
        stalled_ = false;
        last_heartbeat_ms_ = heartbeat_ms;
    }

    void Reset() {
        stalled_ = false;
        stall_started_ms_ = 0;
        last_heartbeat_ms_ = 0;
    }

    bool stalled() const { return stalled_; }

private:
    bool stalled_ = false;
    int64_t stall_started_ms_ = 0;
    int64_t last_heartbeat_ms_ = 0;
};

/*
 * Detects a codec/I2S read path that claims success without waiting for real
 * audio (for example a failed read that still returns a sample count). Such a
 * loop runs far faster than real time at high priority and can starve the AFE
 * fetch task. After a few consecutive suspiciously fast successes the pacer
 * asks the input task to yield one tick per iteration, restoring real-time
 * pacing without penalising normal blocking I2S reads.
 */
class AudioInputPacer {
public:
    explicit AudioInputPacer(uint32_t nominal_ms = 10, uint32_t trigger_count = 3)
        : nominal_ms_(nominal_ms), trigger_count_(trigger_count == 0 ? 1 : trigger_count) {}

    /** Returns true when the caller should delay before the next iteration. */
    bool Update(bool ok, uint32_t elapsed_ms) {
        if (!ok) {
            fast_streak_ = 0;
            throttled_ = false;
            return false;
        }
        const bool suspiciously_fast = elapsed_ms * 2 < nominal_ms_;
        if (!suspiciously_fast) {
            fast_streak_ = 0;
            throttled_ = false;
            return false;
        }
        if (fast_streak_ < trigger_count_) {
            ++fast_streak_;
        }
        throttled_ = fast_streak_ >= trigger_count_;
        return throttled_;
    }

    bool throttled() const { return throttled_; }

    void Reset() {
        fast_streak_ = 0;
        throttled_ = false;
    }

private:
    uint32_t nominal_ms_;
    uint32_t trigger_count_;
    uint32_t fast_streak_ = 0;
    bool throttled_ = false;
};
