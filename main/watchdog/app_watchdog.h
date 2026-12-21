#pragma once

#include "watchdog_policy.h"

/*
 * Application health watchdog.
 *
 * A dedicated low-priority task on core 1 samples per-channel heartbeats and
 * restarts the chip only while a channel is explicitly required and has made
 * no progress for its reset threshold. Tasks opt in/out with SetRequired(),
 * and Suspend()/Resume() cover light sleep and known long blocking operations.
 *
 * This intentionally does not use the global hardware task watchdog: not all
 * tasks (network, LVGL refresh, power management) are safe to reset at a fixed
 * deadline, and light sleep/OTA legitimately pause work.
 */
class AppWatchdog {
public:
    // Idempotent; call early from app_main before starting other tasks.
    static void Init();

    // Record progress on a channel; clears any pending warning.
    static void Kick(WatchdogChannel channel);

    // Enable/disable supervision for a channel. Enabling from disabled seeds
    // the heartbeat at the current time; disabling clears warning state.
    static void SetRequired(WatchdogChannel channel, bool required);

    // Skip checks during light sleep or known long blocking operations.
    static void Suspend();
    static void Resume();

private:
    AppWatchdog() = delete;
};

// RAII helper so Suspend/Resume stay balanced across all early returns.
class AppWatchdogSuspendGuard {
public:
    AppWatchdogSuspendGuard() { AppWatchdog::Suspend(); }
    ~AppWatchdogSuspendGuard() { AppWatchdog::Resume(); }
    AppWatchdogSuspendGuard(const AppWatchdogSuspendGuard&) = delete;
    AppWatchdogSuspendGuard& operator=(const AppWatchdogSuspendGuard&) = delete;
};
