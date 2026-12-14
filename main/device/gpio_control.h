#ifndef GPIO_CONTROL_H
#define GPIO_CONTROL_H

#include <string>
#include <vector>

/**
 * 用户自定义 GPIO 开关（例如把某个脚配成"打印机灯光"）
 *
 * - 配置存 NVS：命名空间 "gpio"，键 "config"（JSON 数组）
 * - 最多 4 路，每路：名称 / GPIO 号 / 有效电平 / 初始状态
 * - 引脚安全：板子自用脚 + flash/USB/UART 等一律拒绝（含冲突提示）
 * - 语音控制：注册 MCP 工具 self.gpio.list / self.gpio.set，大模型可直接调用
 * - 定时控制：self.gpio.set 的 delay_seconds 秒后自动执行；可查/取消挂起的定时
 * - 覆盖已有定时需 confirm=true，否则只返回确认话术、旧定时保持有效
 */
struct GpioSwitchConfig {
    std::string name;
    int gpio = -1;
    bool active_high = true;    /* 高电平点亮；继电器低电平触发就设 false */
    bool initial_on = false;
};

/** 显示层轮询用的挂起定时快照（已按剩余秒数升序） */
struct PendingGpioTimer {
    std::string device;
    int gpio = -1;
    int seconds_left = 0;
    std::string target_state;   /* "on" / "off" / "toggle" */
};

/** 已到点并成功执行的定时，供显示层弹一次通知 */
struct GpioTimerFired {
    std::string device;
    int gpio = -1;
    bool on = false;            /* 执行后的实际状态 */
};

class GpioControl {
public:
    static GpioControl& GetInstance();

    /** 读 NVS 并配置引脚（Application::Initialize 调用） */
    void Initialize();

    /** 当前配置（不含实时状态） */
    std::vector<GpioSwitchConfig> Devices() const;

    /** 保存配置：先校验（名称/引脚/冲突），全部通过才落盘并立即应用 */
    bool Save(const std::vector<GpioSwitchConfig>& devices, std::string* error);

    /** 按名称控制；state 支持 "on"/"off"/"toggle"/"1"/"0" */
    bool SetByState(const std::string& name_or_index, const std::string& state, std::string* message);
    /**
     * 带延时控制：delay_seconds > 0 时用一次性 esp_timer 安排，立即返回；
     * delay_seconds <= 0 等同 SetByState。
     * 同一开关已有未到期定时时：confirm=false 不替换，message 返回确认话术，
     * need_confirm 置 true；confirm=true 才取消旧定时并挂新定时。
     */
    bool SetByStateDelayed(const std::string& name_or_index, const std::string& state,
                           int delay_seconds, bool confirm, std::string* message,
                           bool* need_confirm = nullptr);
    /** 解析 delay_seconds 文本（"30"/"30s"/"30秒"/空），供 MCP 与 HTTP 共用 */
    static bool ParseDelaySeconds(const std::string& raw, int* seconds, std::string* error);
    /** 取消该开关挂起的定时；message 说明取到与否 */
    bool CancelTimer(const std::string& name_or_index, std::string* message);
    /** 当前挂起的定时（开关名、目标状态、剩余秒数），给大模型看的 */
    std::string DescribeTimers() const;
    /** 该开关挂起定时的剩余秒数；无定时返回 0（管理页展示用） */
    int TimerSecondsLeft(const std::string& name) const;
    /** 所有未到期定时，按剩余秒数升序；线程安全，供显示层 1 秒轮询 */
    std::vector<PendingGpioTimer> PendingTimers() const;
    /** 取走已触发定时的通知事件（取走后清空），线程安全 */
    std::vector<GpioTimerFired> TakeFiredTimerEvents();
    bool SetState(const std::string& name, bool on);
    bool GetState(const std::string& name, bool* on) const;

    /** 形如 "打印机灯光(GPIO3)=开; 台灯(GPIO12)=关"，给大模型看的 */
    std::string Describe() const;

    /** 注册通用工具（幂等）：self.gpio.list / self.gpio.set / self.gpio.timer.* */
    void RegisterMcpTools();

    /** 按当前配置重建"每路独立工具"：self.gpio.sw{n}_on / _off / _state */
    void RebuildPerDeviceTools();

    /** 引脚是否被板子占用；reason 返回原因 */
    bool IsReserved(int gpio, std::string* reason) const;

    struct UsedPin {
        int gpio;
        std::string reason;
    };
    /** 所有已占用引脚（板载 + 固定禁用 + 已配置开关），供网页列"说明栏" */
    std::vector<UsedPin> UsedPins() const;
    /** 当前可选的引脚（ESP32-S3 有效脚 - 已占用） */
    std::vector<int> AvailablePins() const;

private:
    GpioControl() = default;
};

#endif  // GPIO_CONTROL_H
