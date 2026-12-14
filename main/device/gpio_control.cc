#include "gpio_control.h"

#include "board.h"
#include "mcp_server.h"
#include "settings.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <cJSON.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

#define TAG "GpioControl"

namespace {
constexpr int kMaxDevices = 4;
constexpr int kMaxTimers = 8;
constexpr int kMaxDelaySeconds = 24 * 60 * 60;   /* 最长 24 小时 */
/* 停止/触发后短暂冷却，避免复用槽位时撞上已排队但尚未执行的回调 */
constexpr int64_t kTimerReuseDelayUs = 1000 * 1000;

enum TimerMode {
    kTimerOn = 0,
    kTimerOff = 1,
    kTimerToggle = 2,
};

struct TimerSlot {
    esp_timer_handle_t handle = nullptr;
    bool active = false;
    std::string device;
    int gpio = -1;
    int mode = kTimerOn;
    int delay_s = 0;
    int64_t due_us = 0;
    int64_t reusable_at_us = 0;
};

std::mutex g_mutex;
std::vector<GpioSwitchConfig> g_devices;
std::vector<bool> g_states;
bool g_ready = false;
bool g_tools_registered = false;

std::mutex g_timer_mutex;   /* 串行化定时器的安排/取消；回调里绝不获取 */
TimerSlot g_timers[kMaxTimers];
bool g_timers_ready = false;
/* 已触发事件队列（g_mutex 保护）；显示层每次轮询取走 */
std::vector<GpioTimerFired> g_fired_events;
constexpr size_t kMaxFiredEvents = 16;

/** 通用危险脚（闪存 / USB / 串口 / 启动脚），与具体板型无关 */
struct FixedPin {
    int pin;
    const char* why;
};
const FixedPin kFixedReserved[] = {
    {0, "启动键(BOOT)"},
    {19, "USB D-"},
    {20, "USB D+"},
    {43, "串口 UART0 TX"},
    {44, "串口 UART0 RX"},
    {46, "S3 启动模式 strapping 脚"},
    /* ESP32-S3 的 flash/PSRAM 使用 GPIO26~GPIO37（封装内） */
    {26, "闪存"}, {27, "闪存"}, {28, "闪存"}, {29, "闪存"}, {30, "闪存"},
    {31, "闪存"}, {32, "闪存"}, {33, "闪存"}, {34, "闪存"}, {35, "闪存"},
    {36, "闪存"}, {37, "闪存"},
};

std::string Normalize(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '"') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

int FindIndex(const std::string& key) {
    /* 1) 精确名称 */
    for (size_t i = 0; i < g_devices.size(); i++) {
        if (g_devices[i].name == key) {
            return static_cast<int>(i);
        }
    }
    /* 2) 归一化后完全相同（忽略空格/引号/大小写） */
    const std::string nkey = Normalize(key);
    for (size_t i = 0; i < g_devices.size(); i++) {
        if (Normalize(g_devices[i].name) == nkey) {
            return static_cast<int>(i);
        }
    }
    /* 3) 互相包含："打印机灯" / "打印机灯光" 都能命中 */
    if (nkey.size() >= 2) {
        int hit = -1;
        for (size_t i = 0; i < g_devices.size(); i++) {
            const std::string name = Normalize(g_devices[i].name);
            if (name.find(nkey) != std::string::npos || nkey.find(name) != std::string::npos) {
                if (hit >= 0) {
                    return -1;   /* 多个都能对上，宁可不猜 */
                }
                hit = static_cast<int>(i);
            }
        }
        if (hit >= 0) {
            return hit;
        }
    }
    if (!key.empty() && key.size() <= 2 && key[0] >= '1' && key[0] <= '9') {
        const int idx = key[0] - '1';
        if (idx >= 0 && idx < static_cast<int>(g_devices.size())) {
            return idx;
        }
    }
    return -1;
}

const char* TargetVerb(int mode) {
    switch (mode) {
        case kTimerOff:
            return "关闭";
        case kTimerToggle:
            return "翻转";
        default:
            return "打开";
    }
}

const char* TargetShort(int mode) {
    switch (mode) {
        case kTimerOff:
            return "关";
        case kTimerToggle:
            return "翻转";
        default:
            return "开";
    }
}

const char* StateName(int mode) {
    switch (mode) {
        case kTimerOff:
            return "off";
        case kTimerToggle:
            return "toggle";
        default:
            return "on";
    }
}

bool ParseMode(const std::string& state, int* mode) {
    std::string s = state;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    if (s == "on" || s == "1" || s == "true" || s == "开" || s == "打开") {
        *mode = kTimerOn;
        return true;
    }
    if (s == "off" || s == "0" || s == "false" || s == "关" || s == "关闭") {
        *mode = kTimerOff;
        return true;
    }
    if (s == "toggle" || s == "switch" || s == "翻转") {
        *mode = kTimerToggle;
        return true;
    }
    return false;
}

/** delay_seconds 允许 "30" / "30s" / "30秒" / 数字；空串表示 0 */
bool ParseDelaySecondsText(const std::string& raw, int* seconds, std::string* error) {
    size_t begin = 0;
    size_t end = raw.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(raw[begin]))) {
        begin++;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(raw[end - 1]))) {
        end--;
    }
    if (begin == end) {
        *seconds = 0;
        return true;
    }
    std::string text = raw.substr(begin, end - begin);
    if (text.size() >= 3 && text.compare(text.size() - 3, 3, "秒") == 0) {
        text.resize(text.size() - 3);
    } else if (!text.empty() && (text.back() == 's' || text.back() == 'S')) {
        text.pop_back();
    }
    errno = 0;
    char* tail = nullptr;
    const long value = std::strtol(text.c_str(), &tail, 10);
    if (text.empty() || tail == text.c_str() || *tail != '\0' || errno == ERANGE) {
        if (error != nullptr) {
            *error = "delay_seconds 必须是整数秒，例如 30；0 表示立即执行";
        }
        return false;
    }
    if (value < 0 || value > kMaxDelaySeconds) {
        if (error != nullptr) {
            *error = "delay_seconds 范围 0~86400（24 小时）";
        }
        return false;
    }
    *seconds = static_cast<int>(value);
    return true;
}

int RemainingSeconds(int64_t due_us, int64_t now_us) {
    const int64_t left = due_us - now_us;
    if (left <= 0) {
        return 0;
    }
    return static_cast<int>((left + 999999) / 1000000);
}

std::string PendingText(int mode, int64_t due_us, int64_t now_us) {
    return std::to_string(RemainingSeconds(due_us, now_us)) + " 秒后" + TargetVerb(mode);
}

std::string UnknownSwitchMessage(const std::string& key) {
    std::string names;
    for (const auto& d : g_devices) {
        names += (names.empty() ? "" : "、") + d.name;
    }
    return names.empty() ? "还没有配置任何 GPIO 开关"
                         : ("没有这个开关：" + key + "，可用：" + names);
}

bool EnsureTimersReady();
void TimerFired(void* arg);

void ApplyLevel(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_devices.size())) {
        return;
    }
    const auto& dev = g_devices[idx];
    const int level = (g_states[idx] == dev.active_high) ? 1 : 0;
    gpio_set_level(static_cast<gpio_num_t>(dev.gpio), level);
}

bool ParseConfig(const char* json, std::vector<GpioSwitchConfig>* out, std::string* error) {
    cJSON* root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        if (root != nullptr) {
            cJSON_Delete(root);
        }
        if (error != nullptr) {
            *error = "配置不是数组";
        }
        return false;
    }
    const int n = cJSON_GetArraySize(root);
    if (n > kMaxDevices) {
        cJSON_Delete(root);
        if (error != nullptr) {
            *error = "最多 4 路";
        }
        return false;
    }
    std::vector<GpioSwitchConfig> parsed;
    for (int i = 0; i < n; i++) {
        const cJSON* item = cJSON_GetArrayItem(root, i);
        const cJSON* name = cJSON_GetObjectItem(item, "name");
        const cJSON* gpio = cJSON_GetObjectItem(item, "gpio");
        const cJSON* active_high = cJSON_GetObjectItem(item, "active_high");
        const cJSON* initial_on = cJSON_GetObjectItem(item, "initial_on");
        if (!cJSON_IsString(name) || !cJSON_IsNumber(gpio)) {
            continue;
        }
        GpioSwitchConfig cfg;
        cfg.name = name->valuestring;
        cfg.gpio = gpio->valueint;
        cfg.active_high = cJSON_IsBool(active_high) ? cJSON_IsTrue(active_high) : true;
        cfg.initial_on = cJSON_IsBool(initial_on) ? cJSON_IsTrue(initial_on) : false;
        parsed.push_back(cfg);
    }
    cJSON_Delete(root);
    *out = std::move(parsed);
    return true;
}

std::string SerializeConfig(const std::vector<GpioSwitchConfig>& devices) {
    cJSON* arr = cJSON_CreateArray();
    for (const auto& d : devices) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "name", d.name.c_str());
        cJSON_AddNumberToObject(item, "gpio", d.gpio);
        cJSON_AddBoolToObject(item, "active_high", d.active_high);
        cJSON_AddBoolToObject(item, "initial_on", d.initial_on);
        cJSON_AddItemToArray(arr, item);
    }
    char* text = cJSON_PrintUnformatted(arr);
    std::string out = text != nullptr ? text : "[]";
    cJSON_free(text);
    cJSON_Delete(arr);
    return out;
}

void ConfigurePins() {
    for (size_t i = 0; i < g_devices.size(); i++) {
        const auto& dev = g_devices[i];
        gpio_config_t cfg = {};
        cfg.pin_bit_mask = 1ULL << dev.gpio;
        cfg.mode = GPIO_MODE_INPUT_OUTPUT;
        cfg.pull_up_en = GPIO_PULLUP_DISABLE;
        cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
        cfg.intr_type = GPIO_INTR_DISABLE;
        esp_err_t err = gpio_config(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "gpio_config(%d) failed: %s", dev.gpio, esp_err_to_name(err));
            continue;
        }
        g_states[i] = dev.initial_on;
        ApplyLevel(static_cast<int>(i));
        ESP_LOGI(TAG, "gpio[%d] %s -> %s (active_%s, init %s)", dev.gpio, dev.name.c_str(),
                 g_states[i] ? "ON" : "OFF", dev.active_high ? "high" : "low",
                 dev.initial_on ? "on" : "off");
    }
}

bool EnsureTimersReady() {
    /* 调用方持有 g_timer_mutex。句柄一次创建、反复 start_once，避免在回调里 delete */
    if (g_timers_ready) {
        return true;
    }
    for (int i = 0; i < kMaxTimers; i++) {
        esp_timer_create_args_t args = {};
        args.callback = &TimerFired;
        args.arg = &g_timers[i];
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "gpio_switch";
        args.skip_unhandled_events = true;
        const esp_err_t err = esp_timer_create(&args, &g_timers[i].handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "[GPIO] esp_timer_create failed: %s", esp_err_to_name(err));
            for (int j = 0; j < i; j++) {
                esp_timer_delete(g_timers[j].handle);
                g_timers[j].handle = nullptr;
            }
            return false;
        }
    }
    g_timers_ready = true;
    return true;
}

void TimerFired(void* arg) {
    auto* slot = static_cast<TimerSlot*>(arg);
    std::string device;
    int gpio = -1;
    int mode = kTimerOn;
    {
        /* 回调里只短持锁取现场，然后释放；真正切引脚走 SetByState 自己加锁 */
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!slot->active) {
            return;   /* 已被取消/覆盖：排队中的旧回调直接丢弃 */
        }
        device = slot->device;
        gpio = slot->gpio;
        mode = slot->mode;
        slot->active = false;
        slot->device.clear();
        slot->reusable_at_us = esp_timer_get_time() + kTimerReuseDelayUs;
        const int idx = FindIndex(device);
        if (idx < 0 || g_devices[idx].gpio != gpio) {
            ESP_LOGW(TAG, "[GPIO] timer dropped device=%s (switch removed or pin changed)",
                     device.c_str());
            return;
        }
    }
    ESP_LOGI(TAG, "[GPIO] timer fired device=%s state=%s", device.c_str(), StateName(mode));
    std::string msg;
    if (!GpioControl::GetInstance().SetByState(device, StateName(mode), &msg)) {
        ESP_LOGW(TAG, "[GPIO] timer apply failed device=%s: %s", device.c_str(), msg.c_str());
    } else {
        ESP_LOGI(TAG, "[GPIO] timer applied device=%s: %s", device.c_str(), msg.c_str());
        bool on = false;
        if (GpioControl::GetInstance().GetState(device, &on)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_fired_events.push_back({device, gpio, on});
            if (g_fired_events.size() > kMaxFiredEvents) {
                g_fired_events.erase(g_fired_events.begin());
            }
        }
    }
}

bool ScheduleTimer(const std::string& device, int gpio, int mode, int delay_seconds, bool confirm,
                   std::string* message, bool* need_confirm) {
    std::lock_guard<std::mutex> timer_lock(g_timer_mutex);
    if (!EnsureTimersReady()) {
        if (message != nullptr) {
            *message = "定时器初始化失败";
        }
        return false;
    }

    esp_timer_handle_t old_handle = nullptr;
    std::string old_text;
    esp_timer_handle_t handle = nullptr;
    int slot = -1;
    const int64_t now = esp_timer_get_time();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        int old_slot = -1;
        int active_count = 0;
        for (int i = 0; i < kMaxTimers; i++) {
            if (!g_timers[i].active) {
                continue;
            }
            active_count++;
            if (old_slot < 0 && g_timers[i].device == device) {
                old_slot = i;
            }
        }
        /* 已有未到期定时且未确认：保持旧定时不动，返回需要转述给用户的确认话术 */
        if (old_slot >= 0 && !confirm) {
            if (need_confirm != nullptr) {
                *need_confirm = true;
            }
            const std::string old_state =
                PendingText(g_timers[old_slot].mode, g_timers[old_slot].due_us, now);
            char buf[320];
            snprintf(buf, sizeof(buf),
                     "「%s」已有定时：%s。要改成 %d 秒后%s吗？"
                     "需要用户确认后才能替换；确认时重复本次 delay_seconds 并带 confirm=true 再调用。",
                     device.c_str(), old_state.c_str(), delay_seconds, TargetVerb(mode));
            if (message != nullptr) {
                *message = buf;
            }
            ESP_LOGI(TAG, "[GPIO] timer replace needs confirm device=%s (old %s)", device.c_str(),
                     old_state.c_str());
            return false;
        }
        /* 已确认替换 → 先找好新槽位，避免取消旧定时后无处安置 */
        for (int i = 0; i < kMaxTimers; i++) {
            if (!g_timers[i].active && now >= g_timers[i].reusable_at_us) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            if (message != nullptr) {
                *message = active_count >= kMaxTimers
                               ? "定时器已满（最多 8 个），请先用 self.gpio.timer.cancel 取消"
                               : "定时器资源忙，请稍后重试";
            }
            return false;
        }
        if (old_slot >= 0) {
            old_handle = g_timers[old_slot].handle;
            old_text = PendingText(g_timers[old_slot].mode, g_timers[old_slot].due_us, now);
            g_timers[old_slot].active = false;
            g_timers[old_slot].device.clear();
            g_timers[old_slot].reusable_at_us = now + kTimerReuseDelayUs;
        }
        handle = g_timers[slot].handle;
        g_timers[slot].active = true;
        g_timers[slot].device = device;
        g_timers[slot].gpio = gpio;
        g_timers[slot].mode = mode;
        g_timers[slot].delay_s = delay_seconds;
        g_timers[slot].due_us = now + static_cast<int64_t>(delay_seconds) * 1000000;
    }

    /* esp_timer_stop/start 可能在等待定时器任务，绝不放在 g_mutex 里 */
    if (old_handle != nullptr) {
        if (esp_timer_stop(old_handle) == ESP_OK) {
            ESP_LOGI(TAG, "[GPIO] timer canceled device=%s (replaced)", device.c_str());
        } else {
            ESP_LOGW(TAG, "[GPIO] old timer already fired device=%s (replaced)", device.c_str());
        }
    }
    const esp_err_t err = esp_timer_start_once(handle, static_cast<uint64_t>(delay_seconds) * 1000000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "[GPIO] timer start failed device=%s: %s", device.c_str(), esp_err_to_name(err));
        std::lock_guard<std::mutex> lock(g_mutex);
        g_timers[slot].active = false;
        g_timers[slot].device.clear();
        g_timers[slot].reusable_at_us = esp_timer_get_time() + kTimerReuseDelayUs;
        if (message != nullptr) {
            *message = "定时器启动失败：" + std::string(esp_err_to_name(err));
        }
        return false;
    }

    char buf[320];
    if (old_handle != nullptr) {
        snprintf(buf, sizeof(buf), "已替换：「%s」原 %s → 新 %d 秒后%s", device.c_str(),
                 old_text.c_str(), delay_seconds, TargetVerb(mode));
    } else {
        snprintf(buf, sizeof(buf), "已安排：%d 秒后%s「%s」", delay_seconds, TargetVerb(mode),
                 device.c_str());
    }
    if (message != nullptr) {
        *message = buf;
    }
    ESP_LOGI(TAG, "[GPIO] timer scheduled device=%s state=%s in=%ds%s", device.c_str(),
             StateName(mode), delay_seconds, old_handle != nullptr ? " (replaced)" : "");
    return true;
}

void CancelAllTimers(const char* reason) {
    struct Stopped {
        esp_timer_handle_t handle;
        std::string device;
    };
    std::vector<Stopped> stopped;
    std::lock_guard<std::mutex> timer_lock(g_timer_mutex);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (int i = 0; i < kMaxTimers; i++) {
            if (!g_timers[i].active) {
                continue;
            }
            stopped.push_back({g_timers[i].handle, g_timers[i].device});
            g_timers[i].active = false;
            g_timers[i].device.clear();
            g_timers[i].reusable_at_us = esp_timer_get_time() + kTimerReuseDelayUs;
        }
    }
    for (const auto& item : stopped) {
        esp_timer_stop(item.handle);
        ESP_LOGI(TAG, "[GPIO] timer canceled device=%s (%s)", item.device.c_str(), reason);
    }
}
}  // namespace

GpioControl& GpioControl::GetInstance() {
    static GpioControl instance;
    return instance;
}

bool GpioControl::ParseDelaySeconds(const std::string& raw, int* seconds, std::string* error) {
    return ParseDelaySecondsText(raw, seconds, error);
}

bool GpioControl::IsReserved(int gpio, std::string* reason) const {
    for (const auto& fp : kFixedReserved) {
        if (fp.pin == gpio) {
            if (reason != nullptr) {
                *reason = fp.why;
            }
            return true;
        }
    }
    auto& board = Board::GetInstance();
    for (const auto& entry : board.ReservedGpios()) {
        if (entry.first == gpio) {
            if (reason != nullptr) {
                *reason = entry.second;
            }
            return true;
        }
    }
    return false;
}

std::vector<GpioControl::UsedPin> GpioControl::UsedPins() const {
    std::vector<UsedPin> used;
    for (const auto& fp : kFixedReserved) {
        used.push_back({fp.pin, fp.why});
    }
    auto& board = Board::GetInstance();
    for (const auto& entry : board.ReservedGpios()) {
        bool dup = false;
        for (const auto& u : used) {
            if (u.gpio == entry.first) {
                dup = true;   /* 固定表里已有（如 0 启动键），保留固定表说明 */
                break;
            }
        }
        if (!dup) {
            used.push_back({entry.first, entry.second + "（板载）"});
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& d : g_devices) {
            used.push_back({d.gpio, d.name + "（已配置）"});
        }
    }
    std::sort(used.begin(), used.end(), [](const UsedPin& a, const UsedPin& b) { return a.gpio < b.gpio; });
    return used;
}

std::vector<int> GpioControl::AvailablePins() const {
    /* ESP32-S3 有效 GPIO：0~21 与 26~48（22~25 不存在） */
    std::vector<UsedPin> used = UsedPins();
    std::vector<int> out;
    for (int pin = 0; pin <= 48; pin++) {
        if (pin >= 22 && pin <= 25) {
            continue;
        }
        bool taken = false;
        for (const auto& u : used) {
            if (u.gpio == pin) {
                taken = true;
                break;
            }
        }
        if (!taken) {
            out.push_back(pin);
        }
    }
    return out;
}

void GpioControl::Initialize() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_ready) {
        return;
    }
    Settings settings("gpio", false);
    const std::string json = settings.GetString("config", "[]");
    std::string error;
    if (!ParseConfig(json.c_str(), &g_devices, &error)) {
        ESP_LOGW(TAG, "bad gpio config: %s", error.c_str());
        g_devices.clear();
    }
    g_states.assign(g_devices.size(), false);
    g_fired_events.clear();
    ConfigurePins();
    g_ready = true;
    if (!g_devices.empty()) {
        ESP_LOGI(TAG, "loaded %d user gpio switch(es)", (int)g_devices.size());
    }
}

std::vector<GpioSwitchConfig> GpioControl::Devices() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_devices;
}

bool GpioControl::Save(const std::vector<GpioSwitchConfig>& devices, std::string* error) {
    if (devices.size() > static_cast<size_t>(kMaxDevices)) {
        if (error) {
            *error = "最多 4 路";
        }
        return false;
    }
    /* 校验：名称非空且不重复、引脚合法且未被占用 */
    std::vector<std::string> names;
    for (const auto& d : devices) {
        if (d.name.empty()) {
            if (error) {
                *error = "名称不能为空";
            }
            return false;
        }
        if (std::find(names.begin(), names.end(), d.name) != names.end()) {
            if (error) {
                *error = "名称重复：" + d.name;
            }
            return false;
        }
        names.push_back(d.name);
        if (d.gpio < 0 || d.gpio > 48) {
            if (error) {
                *error = "GPIO 范围 0~48：" + d.name;
            }
            return false;
        }
        std::string why;
        if (IsReserved(d.gpio, &why)) {
            if (error) {
                *error = "GPIO" + std::to_string(d.gpio) + " 是" + why + "，不能用";
            }
            return false;
        }
        for (const auto& other : devices) {
            if (&other != &d && other.gpio == d.gpio) {
                if (error) {
                    *error = "GPIO" + std::to_string(d.gpio) + " 重复配置";
                }
                return false;
            }
        }
    }

    /* 配置要变了：先撤掉所有定时（回调里会校验名称+GPIO，双保险） */
    CancelAllTimers("config changed");
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        /* 旧配置的引脚恢复成输入（避免残留输出电平） */
        for (const auto& d : g_devices) {
            gpio_reset_pin(static_cast<gpio_num_t>(d.gpio));
        }
        g_devices = devices;
        g_states.assign(g_devices.size(), false);
        g_fired_events.clear();
        ConfigurePins();
        g_ready = true;
        Settings("gpio", true).SetString("config", SerializeConfig(g_devices));
    }
    ESP_LOGI(TAG, "saved %d gpio switch(es)", (int)devices.size());
    /* 配置变了：重建每路独立工具（无需重启） */
    GpioControl::GetInstance().RebuildPerDeviceTools();
    return true;
}

bool GpioControl::SetByState(const std::string& key, const std::string& state, std::string* message) {
    return SetByStateDelayed(key, state, 0, false, message);
}

bool GpioControl::SetByStateDelayed(const std::string& key, const std::string& state,
                                    int delay_seconds, bool confirm, std::string* message,
                                    bool* need_confirm) {
    if (need_confirm != nullptr) {
        *need_confirm = false;
    }
    int mode = kTimerOn;
    if (!ParseMode(state, &mode)) {
        if (message) {
            *message = "state 只能是 on/off/toggle";
        }
        return false;
    }

    std::string device;
    int gpio = -1;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const int idx = FindIndex(key);
        if (idx < 0) {
            if (message) {
                *message = UnknownSwitchMessage(key);
            }
            return false;
        }
        device = g_devices[idx].name;
        gpio = g_devices[idx].gpio;
        if (delay_seconds <= 0) {
            const bool target = mode == kTimerToggle ? !g_states[idx] : mode == kTimerOn;
            g_states[idx] = target;
            ApplyLevel(idx);
            char buf[160];
            snprintf(buf, sizeof(buf), "%s 已%s（GPIO%d，%s电平）", g_devices[idx].name.c_str(),
                     target ? "打开" : "关闭", gpio,
                     g_devices[idx].active_high ? "高" : "低");
            if (message) {
                *message = buf;
            }
            ESP_LOGI(TAG, "%s", message ? message->c_str() : buf);
            return true;
        }
    }

    return ScheduleTimer(device, gpio, mode, delay_seconds, confirm, message, need_confirm);
}

bool GpioControl::SetState(const std::string& name, bool on) {
    std::string msg;
    return SetByState(name, on ? "on" : "off", &msg);
}

bool GpioControl::CancelTimer(const std::string& key, std::string* message) {
    std::lock_guard<std::mutex> timer_lock(g_timer_mutex);
    esp_timer_handle_t handle = nullptr;
    std::string device;
    std::string old_text;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const int idx = FindIndex(key);
        if (idx < 0) {
            if (message) {
                *message = UnknownSwitchMessage(key);
            }
            return false;
        }
        device = g_devices[idx].name;
        const int64_t now = esp_timer_get_time();
        for (int i = 0; i < kMaxTimers; i++) {
            if (!g_timers[i].active || g_timers[i].device != device) {
                continue;
            }
            handle = g_timers[i].handle;
            old_text = PendingText(g_timers[i].mode, g_timers[i].due_us, now);
            g_timers[i].active = false;
            g_timers[i].device.clear();
            g_timers[i].reusable_at_us = now + kTimerReuseDelayUs;
            break;
        }
    }
    if (handle == nullptr) {
        if (message) {
            *message = "「" + device + "」没有挂起的定时";
        }
        return false;
    }
    /* 同样不能持 g_mutex：可能等待定时器任务 */
    const esp_err_t stop_err = esp_timer_stop(handle);
    if (stop_err != ESP_OK) {
        ESP_LOGW(TAG, "[GPIO] timer already fired device=%s", device.c_str());
        if (message) {
            *message = "「" + device + "」的定时刚好到期，已无法取消";
        }
        return false;
    }
    ESP_LOGI(TAG, "[GPIO] timer canceled device=%s (was %s)", device.c_str(), old_text.c_str());
    if (message) {
        *message = "已取消「" + device + "」的定时（原定 " + old_text + "）";
    }
    return true;
}

int GpioControl::TimerSecondsLeft(const std::string& name) const {
    std::lock_guard<std::mutex> lock(g_mutex);
    const int idx = FindIndex(name);
    if (idx < 0) {
        return 0;
    }
    const std::string& device = g_devices[idx].name;
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < kMaxTimers; i++) {
        if (g_timers[i].active && g_timers[i].device == device) {
            return RemainingSeconds(g_timers[i].due_us, now);
        }
    }
    return 0;
}

std::vector<PendingGpioTimer> GpioControl::PendingTimers() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<PendingGpioTimer> pending;
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < kMaxTimers; i++) {
        if (!g_timers[i].active) {
            continue;
        }
        const int left = RemainingSeconds(g_timers[i].due_us, now);
        if (left <= 0) {
            continue;
        }
        pending.push_back({g_timers[i].device, g_timers[i].gpio, left,
                           StateName(g_timers[i].mode)});
    }
    std::sort(pending.begin(), pending.end(),
              [](const PendingGpioTimer& a, const PendingGpioTimer& b) {
                  if (a.seconds_left != b.seconds_left) {
                      return a.seconds_left < b.seconds_left;
                  }
                  return a.device < b.device;
              });
    return pending;
}

std::vector<GpioTimerFired> GpioControl::TakeFiredTimerEvents() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<GpioTimerFired> events;
    events.swap(g_fired_events);
    return events;
}

std::string GpioControl::DescribeTimers() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::string out;
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < kMaxTimers; i++) {
        if (!g_timers[i].active) {
            continue;
        }
        char buf[160];
        snprintf(buf, sizeof(buf), "「%s」：%d 秒后%s（GPIO%d）；", g_timers[i].device.c_str(),
                 RemainingSeconds(g_timers[i].due_us, now), TargetVerb(g_timers[i].mode),
                 g_timers[i].gpio);
        out += buf;
    }
    return out.empty() ? "当前没有挂起的定时。" : out;
}

bool GpioControl::GetState(const std::string& name, bool* on) const {
    std::lock_guard<std::mutex> lock(g_mutex);
    const int idx = FindIndex(name);
    if (idx < 0) {
        return false;
    }
    if (on != nullptr) {
        *on = g_states[idx];
    }
    return true;
}

std::string GpioControl::Describe() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_devices.empty()) {
        return "（未配置任何开关）";
    }
    const int64_t now = esp_timer_get_time();
    std::string out;
    for (size_t i = 0; i < g_devices.size(); i++) {
        std::string pending;
        for (int t = 0; t < kMaxTimers; t++) {
            if (g_timers[t].active && g_timers[t].device == g_devices[i].name) {
                pending = "（定时：" +
                          std::to_string(RemainingSeconds(g_timers[t].due_us, now)) + " 秒后" +
                          TargetShort(g_timers[t].mode) + "）";
                break;
            }
        }
        char buf[192];
        snprintf(buf, sizeof(buf), "%d) %s [GPIO%d] = %s%s；", (int)(i + 1),
                 g_devices[i].name.c_str(), g_devices[i].gpio, g_states[i] ? "开" : "关",
                 pending.c_str());
        out += buf;
    }
    return out;
}

void GpioControl::RegisterMcpTools() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_tools_registered) {
        return;
    }
    g_tools_registered = true;

    auto& mcp = McpServer::GetInstance();
    mcp.AddTool(
        "self.gpio.list",
        "列出用户配置的 GPIO 开关及其当前状态（例如：打印机灯光 [GPIO3] = 关）；"
        "已设定时的开关会标注（例如：台灯 [GPIO12] = 开（定时：28 秒后关））。"
        "在控制开关之前先调用它确认名称。",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue { return GpioControl::GetInstance().Describe(); });

    mcp.AddTool(
        "self.gpio.set",
        "控制用户配置的 GPIO 开关（如打印机灯光、台灯、风扇）。"
        "device 传开关名称（或序号 1~4），state 传 on/off/toggle。"
        "delay_seconds 可选，单位秒：大于 0 表示安排定时，在指定秒数后自动执行，工具立即返回、"
        "不会阻塞等待；缺省 0 表示立即执行。"
        "用户说“30 秒后关掉台灯”“过一分钟打开风扇”“十秒后关”等带延时的要求时，"
        "必须调用本工具并带上 delay_seconds（一分钟=60），不要只是口头答应。"
        "confirm 可选布尔，默认 false：若该开关已有未到期定时，默认绝不覆盖，工具会返回一句"
        "“已有定时…要改吗”的确认话术；必须先把这句话原样转述给用户，等用户明确同意后，"
        "用相同的 device/state/delay_seconds 并带 confirm=true 再调用一次才会替换。"
        "禁止在用户未确认时自行传 confirm=true。",
        PropertyList({Property("device", kPropertyTypeString),
                      Property("state", kPropertyTypeString),
                      Property("delay_seconds", kPropertyTypeString, std::string("0")),
                      Property("confirm", kPropertyTypeBoolean, false)}),
        [](const PropertyList& props) -> ReturnValue {
            std::string msg;
            const std::string device = props["device"].value<std::string>();
            const std::string state = props["state"].value<std::string>();
            const std::string delay_raw = props["delay_seconds"].value<std::string>();
            const bool confirm = props["confirm"].value<bool>();
            int delay_seconds = 0;
            if (!GpioControl::ParseDelaySeconds(delay_raw, &delay_seconds, &msg)) {
                return msg;
            }
            /* 失败时 msg 也是可直接转述给用户的完整话术（含确认提示），不加“操作失败”前缀 */
            GpioControl::GetInstance().SetByStateDelayed(device, state, delay_seconds, confirm, &msg);
            return msg;
        });

    mcp.AddTool(
        "self.gpio.timer.list",
        "列出当前挂起的 GPIO 定时任务（开关名、目标状态、剩余秒数）。"
        "用户问“还有哪些定时”“什么时候关”时调用。",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            return GpioControl::GetInstance().DescribeTimers();
        });

    mcp.AddTool(
        "self.gpio.timer.cancel",
        "取消某个 GPIO 开关已安排的定时，不影响开关当前状态。"
        "device 传开关名称或序号 1~4（也可用 id 参数传同样的值）。"
        "用户说“取消台灯的定时”“别关了”时调用。",
        PropertyList({Property("device", kPropertyTypeString, std::string("")),
                      Property("id", kPropertyTypeString, std::string(""))}),
        [](const PropertyList& props) -> ReturnValue {
            std::string key = props["device"].value<std::string>();
            if (key.empty()) {
                key = props["id"].value<std::string>();
            }
            if (key.empty()) {
                return std::string("操作失败：请提供开关名称（device）");
            }
            std::string msg;
            GpioControl::GetInstance().CancelTimer(key, &msg);
            return msg;
        });

    ESP_LOGI(TAG, "mcp tools registered (self.gpio.list / self.gpio.set / self.gpio.timer.*)");
}

void GpioControl::RebuildPerDeviceTools() {
    /* 先把上一批 self.gpio.sw* 工具摘掉，再按当前配置重建 */
    auto& mcp = McpServer::GetInstance();
    mcp.RemoveToolsWithPrefix("self.gpio.sw");

    std::vector<GpioSwitchConfig> devices;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        devices = g_devices;
    }

    for (size_t i = 0; i < devices.size(); i++) {
        const std::string idx = std::to_string(i + 1);
        const std::string name = devices[i].name;
        const int gpio = devices[i].gpio;
        const bool on = [&] {
            bool v = false;
            GetState(name, &v);
            return v;
        }();

        /* 名称写进描述，模型不需要先 list 就能一步调用 */
        char on_desc[320];
        snprintf(on_desc, sizeof(on_desc),
                 "立即打开「%s」（GPIO%d，当前%s）。用户说“打开%s”“把%s打开”时调用；"
                 "如果是“30 秒后打开”这类定时要求，改用 self.gpio.set 并带 delay_seconds。",
                 name.c_str(), gpio, on ? "开" : "关", name.c_str(), name.c_str());
        char off_desc[320];
        snprintf(off_desc, sizeof(off_desc),
                 "立即关闭「%s」（GPIO%d，当前%s）。用户说“关掉%s”“把%s关了”时调用；"
                 "如果是“30 秒后关掉”这类定时要求，改用 self.gpio.set 并带 delay_seconds。",
                 name.c_str(), gpio, on ? "开" : "关", name.c_str(), name.c_str());
        char st_desc[160];
        snprintf(st_desc, sizeof(st_desc), "查询「%s」（GPIO%d）当前是开还是关。", name.c_str(), gpio);

        const std::string tool_on = "self.gpio.sw" + idx + "_on";
        const std::string tool_off = "self.gpio.sw" + idx + "_off";
        const std::string tool_state = "self.gpio.sw" + idx + "_state";
        const std::string dev_name = name;

        mcp.AddTool(tool_on, on_desc, PropertyList(), [dev_name](const PropertyList&) -> ReturnValue {
            std::string msg;
            GpioControl::GetInstance().SetByState(dev_name, "on", &msg);
            return msg;
        });
        mcp.AddTool(tool_off, off_desc, PropertyList(), [dev_name](const PropertyList&) -> ReturnValue {
            std::string msg;
            GpioControl::GetInstance().SetByState(dev_name, "off", &msg);
            return msg;
        });
        mcp.AddTool(tool_state, st_desc, PropertyList(), [dev_name](const PropertyList&) -> ReturnValue {
            bool v = false;
            if (!GpioControl::GetInstance().GetState(dev_name, &v)) {
                return std::string("没有这个开关：") + dev_name;
            }
            return std::string(dev_name) + (v ? " 现在是开着的。" : " 现在是关着的。");
        });
    }

    if (!devices.empty()) {
        ESP_LOGI(TAG, "per-device tools rebuilt: %d switch(es) -> %d tools", (int)devices.size(),
                 (int)devices.size() * 3);
    }
}
