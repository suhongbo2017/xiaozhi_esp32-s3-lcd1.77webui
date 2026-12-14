#ifndef GPIO_TIMER_COUNTDOWN_H
#define GPIO_TIMER_COUNTDOWN_H

#include "device/gpio_control.h"

#include <lvgl.h>

#include <string>
#include <vector>

/**
 * GPIO 定时倒计时标签的共享注册表。
 *
 * 每个前台页面（聊天状态栏 / 待机页 / 二维码页 / 音乐页）注册一次自己的 label，
 * 由 LcdDisplay 的 1 秒 esp_timer 统一调用 UpdateAll() 更新，绝不每秒重建对象。
 *
 * 线程/锁：Register/Unregister/ResetLabel/UpdateAll 中的 LVGL 访问必须在持有
 * 显示锁（DisplayLockGuard）时调用；内部另有 registry mutex 防止无锁析构
 * 与轮询并发。
 */
class GpioTimerCountdown {
public:
    /**
     * 创建一个常驻 label 并注册；active_width 是显示时的宽度，隐藏时宽度为 0。
     * companion 非空时：倒计时显示期间隐藏 companion，无定时时恢复显示
     * （待机页用它让出底部提示行）。show_transient 为 true 的页面会在到点时
     * 用同一行短暂显示通知。返回 label，失败返回 nullptr。
     */
    static lv_obj_t* Register(lv_obj_t* parent, lv_align_t align, int x_ofs, int y_ofs,
                              int active_width, const lv_font_t* font, lv_color_t color,
                              lv_text_align_t text_align, lv_obj_t* companion = nullptr,
                              bool show_transient = false);

    /** 从注册表移除（必须在删除 parent 之前调用），不删除 label 本身 */
    static void Unregister(lv_obj_t* label);

    /** 字体/主题变化后调用：先隐藏，下一轮按新字体重新判字并显示 */
    static void ResetLabel(lv_obj_t* label);

    /** 用同一份 PendingTimers 快照更新所有已注册 label */
    static void UpdateAll(const std::vector<PendingGpioTimer>& pending);

    /** 到点通知在非聊天前台页（待机/二维码/音乐）的倒计时行上短暂显示 */
    static void ShowTransient(const std::string& text, int duration_ms);

    /** 当前是否存在可见的倒计时标签（供调用方省掉无定时时的显示锁） */
    static bool HasVisible();

    /** 到点通知文案：字体覆盖时用中文，否则回退 ASCII */
    static std::string FormatFiredNotification(const GpioTimerFired& event, const lv_font_t* font);
};

#endif  // GPIO_TIMER_COUNTDOWN_H
