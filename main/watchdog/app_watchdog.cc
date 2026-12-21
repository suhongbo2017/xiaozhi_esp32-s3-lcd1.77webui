#include "app_watchdog.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <esp_attr.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "AppWatchdog"

namespace {

// Dedicated supervisor: low priority, pinned away from core 0 audio tasks so a
// spinning audio loop or a blocked LVGL/audio lock cannot starve the checker.
constexpr uint32_t kCheckIntervalMs = 1000;
constexpr int kTaskPriority = 2;
constexpr int kTaskCore = 1;
constexpr uint32_t kTaskStackSize = 3072;

// RTC_NOINIT survives software resets; random power-on contents are rejected by
// the magic check. Cleared right after being reported in Init().
constexpr uint32_t kRtcRecordMagic = 0x57444731u;  // "WDG1"

struct RtcWatchdogRecord {
    uint32_t magic;
    uint32_t magic_inv;
    uint32_t channel;
    uint32_t stale_ms;
};

RTC_NOINIT_ATTR static RtcWatchdogRecord s_rtc_record;

WatchdogPolicy s_policy;
std::atomic<bool> s_initialized{false};
std::atomic<int32_t> s_suspend_depth{0};

int64_t NowMs() { return esp_timer_get_time() / 1000; }

const char* ChannelName(WatchdogChannel channel) {
    switch (channel) {
        case WatchdogChannel::kMain:
            return "main";
        case WatchdogChannel::kDisplay:
            return "display";
        case WatchdogChannel::kAudioInput:
            return "audio_input";
        case WatchdogChannel::kAudioAfe:
            return "audio_afe";
        default:
            return "unknown";
    }
}

void RecordReset(const WatchdogEvent& event) {
    s_rtc_record.magic = 0;
    s_rtc_record.channel = static_cast<uint32_t>(event.channel);
    constexpr int64_t kMaxU32 = static_cast<int64_t>(0xFFFFFFFFu);
    s_rtc_record.stale_ms =
        event.stale_ms > kMaxU32 ? 0xFFFFFFFFu : static_cast<uint32_t>(event.stale_ms);
    s_rtc_record.magic_inv = ~kRtcRecordMagic;
    s_rtc_record.magic = kRtcRecordMagic;
}

void LogPreviousReset() {
    if (s_rtc_record.magic != kRtcRecordMagic || s_rtc_record.magic_inv != ~kRtcRecordMagic) {
        return;
    }
    const char* name = s_rtc_record.channel < kWatchdogChannelCount
                           ? ChannelName(static_cast<WatchdogChannel>(s_rtc_record.channel))
                           : "unknown";
    ESP_LOGE(TAG, "Previous reset was triggered by watchdog: channel=%s stale=%u ms", name,
             static_cast<unsigned>(s_rtc_record.stale_ms));
    s_rtc_record.magic = 0;
    s_rtc_record.magic_inv = 0;
}

void CheckOnce() {
    WatchdogEvent events[kWatchdogChannelCount];
    const std::size_t count = s_policy.CheckAll(NowMs(), events, kWatchdogChannelCount);
    bool reboot = false;
    for (std::size_t i = 0; i < count; ++i) {
        const WatchdogEvent& event = events[i];
        const char* name = ChannelName(event.channel);
        if (event.action == WatchdogAction::kWarn) {
            ESP_LOGW(TAG,
                     "Channel %s stalled for %lld ms (warn=%lld ms, reset=%lld ms)",
                     name, static_cast<long long>(event.stale_ms),
                     static_cast<long long>(event.threshold.warn_ms),
                     static_cast<long long>(event.threshold.reset_ms));
        } else if (event.action == WatchdogAction::kReset) {
            ESP_LOGE(TAG,
                     "Channel %s unresponsive for %lld ms (reset=%lld ms), restarting",
                     name, static_cast<long long>(event.stale_ms),
                     static_cast<long long>(event.threshold.reset_ms));
            RecordReset(event);
            reboot = true;
        }
    }
    if (reboot) {
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    }
}

void SupervisorTask(void* arg) {
    (void)arg;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(kCheckIntervalMs));
        CheckOnce();
    }
}

}  // namespace

void AppWatchdog::Init() {
    if (s_initialized.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    s_suspend_depth.store(0, std::memory_order_release);
    s_policy.Reset(NowMs());
    LogPreviousReset();

    const BaseType_t created = xTaskCreatePinnedToCore(SupervisorTask, "app_wd", kTaskStackSize,
                                                       nullptr, kTaskPriority, nullptr, kTaskCore);
    if (created != pdPASS) {
        ESP_LOGE(TAG, "Failed to create app_wd task; health monitoring disabled");
        s_initialized.store(false, std::memory_order_release);
        return;
    }
    ESP_LOGI(TAG, "Started app_wd on core %d, priority %d, interval %u ms", kTaskCore,
             kTaskPriority, static_cast<unsigned>(kCheckIntervalMs));
}

void AppWatchdog::Kick(WatchdogChannel channel) { s_policy.Kick(channel, NowMs()); }

void AppWatchdog::SetRequired(WatchdogChannel channel, bool required) {
    s_policy.SetRequired(channel, required, NowMs());
}

void AppWatchdog::Suspend() {
    const int32_t previous = s_suspend_depth.fetch_add(1, std::memory_order_acq_rel);
    if (previous == 0) {
        s_policy.Suspend();
    }
}

void AppWatchdog::Resume() {
    int32_t depth = s_suspend_depth.load(std::memory_order_acquire);
    while (depth > 0) {
        if (s_suspend_depth.compare_exchange_weak(depth, depth - 1, std::memory_order_acq_rel)) {
            if (depth == 1) {
                s_policy.Resume(NowMs());
            }
            return;
        }
    }
    // Unbalanced Resume: never leave checks disabled.
    if (s_policy.suspended()) {
        s_policy.Resume(NowMs());
    }
}
