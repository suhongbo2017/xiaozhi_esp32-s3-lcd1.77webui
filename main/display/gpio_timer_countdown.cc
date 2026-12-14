#include "gpio_timer_countdown.h"

#include <atomic>
#include <cstdint>
#include <esp_timer.h>
#include <mutex>

namespace {

struct Entry {
    lv_obj_t* label = nullptr;
    lv_obj_t* companion = nullptr;
    lv_align_t align = LV_ALIGN_DEFAULT;
    int x_ofs = 0;
    int y_ofs = 0;
    int active_width = 0;
    bool visible = false;
    std::string last_text;
    bool show_transient = false;
};

std::mutex g_registry_mutex;
std::vector<Entry> g_entries;
std::atomic<bool> g_any_visible{false};
std::string g_transient_text;
int64_t g_transient_until_us = 0;

bool DecodeUtf8(const std::string& text, size_t* index, uint32_t* codepoint) {
    const unsigned char c = static_cast<unsigned char>(text[*index]);
    if (c < 0x80) {
        *codepoint = c;
        (*index)++;
        return true;
    }
    int len = 0;
    uint32_t value = 0;
    if ((c & 0xE0) == 0xC0) {
        len = 2;
        value = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        len = 3;
        value = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        len = 4;
        value = c & 0x07;
    } else {
        return false;
    }
    if (*index + static_cast<size_t>(len) > text.size()) {
        return false;
    }
    for (int i = 1; i < len; i++) {
        const unsigned char cc = static_cast<unsigned char>(text[*index + i]);
        if ((cc & 0xC0) != 0x80) {
            return false;
        }
        value = (value << 6) | (cc & 0x3F);
    }
    *codepoint = value;
    *index += static_cast<size_t>(len);
    return true;
}

bool FontHasText(const lv_font_t* font, const std::string& text) {
    if (font == nullptr) {
        return false;
    }
    for (size_t i = 0; i < text.size();) {
        uint32_t cp = 0;
        if (!DecodeUtf8(text, &i, &cp)) {
            return false;
        }
        if (cp == ' ') {
            continue;
        }
        lv_font_glyph_dsc_t dsc = {};
        if (!lv_font_get_glyph_dsc(font, &dsc, cp, 0)) {
            return false;
        }
    }
    return true;
}

std::string CountdownText(const std::vector<PendingGpioTimer>& pending, const lv_font_t* font) {
    if (pending.empty() || font == nullptr) {
        return "";
    }
    const PendingGpioTimer& first = pending.front();
    const std::string base_tail = " " + std::to_string(first.seconds_left) + "s";
    const std::string extra =
        pending.size() > 1 ? " +" + std::to_string(pending.size() - 1) : std::string();
    const std::string gpio_name = "GPIO" + std::to_string(first.gpio);

    /* 中文名+完整后缀 → GPIO+完整后缀 → 去掉 +N 的两版；缺字就换下一个 */
    const std::string candidates[] = {
        first.device + base_tail + extra,
        gpio_name + base_tail + extra,
        first.device + base_tail,
        gpio_name + base_tail,
    };
    for (const auto& text : candidates) {
        if (FontHasText(font, text)) {
            return text;
        }
    }
    return "";
}

void RefreshAnyVisibleLocked() {
    bool any = false;
    for (const auto& e : g_entries) {
        if (e.visible) {
            any = true;
            break;
        }
    }
    g_any_visible = any;
}

Entry* FindLocked(lv_obj_t* label) {
    for (auto& e : g_entries) {
        if (e.label == label) {
            return &e;
        }
    }
    return nullptr;
}

}  // namespace

lv_obj_t* GpioTimerCountdown::Register(lv_obj_t* parent, lv_align_t align, int x_ofs, int y_ofs,
                                       int active_width, const lv_font_t* font, lv_color_t color,
                                       lv_text_align_t text_align, lv_obj_t* companion,
                                       bool show_transient) {
    if (parent == nullptr || font == nullptr || active_width <= 0) {
        return nullptr;
    }
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_align(label, text_align, 0);
    lv_obj_set_width(label, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_label_set_text(label, "");
    lv_obj_align(label, align, x_ofs, y_ofs);
    lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);

    std::lock_guard<std::mutex> lock(g_registry_mutex);
    g_entries.push_back(
        Entry{label, companion, align, x_ofs, y_ofs, active_width, false, {}, show_transient});
    return label;
}

void GpioTimerCountdown::Unregister(lv_obj_t* label) {
    if (label == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    for (auto it = g_entries.begin(); it != g_entries.end(); ++it) {
        if (it->label == label) {
            g_entries.erase(it);
            break;
        }
    }
    RefreshAnyVisibleLocked();
}

void GpioTimerCountdown::ResetLabel(lv_obj_t* label) {
    if (label == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    Entry* entry = FindLocked(label);
    if (entry == nullptr) {
        return;
    }
    lv_obj_add_flag(entry->label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(entry->label, 0);
    entry->visible = false;
    entry->last_text.clear();
    if (entry->companion != nullptr) {
        lv_obj_remove_flag(entry->companion, LV_OBJ_FLAG_HIDDEN);
    }
    RefreshAnyVisibleLocked();
}

void GpioTimerCountdown::ShowTransient(const std::string& text, int duration_ms) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    g_transient_text = text;
    g_transient_until_us = esp_timer_get_time() + static_cast<int64_t>(duration_ms) * 1000;
}

void GpioTimerCountdown::UpdateAll(const std::vector<PendingGpioTimer>& pending) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    const int64_t now = esp_timer_get_time();
    if (!g_transient_text.empty() && now >= g_transient_until_us) {
        g_transient_text.clear();
    }
    const bool transient = !g_transient_text.empty();

    bool any_visible = false;
    for (auto& e : g_entries) {
        const lv_font_t* font = lv_obj_get_style_text_font(e.label, LV_PART_MAIN);
        std::string text;
        if (transient && e.show_transient && FontHasText(font, g_transient_text)) {
            text = g_transient_text;
        } else if (!pending.empty()) {
            text = CountdownText(pending, font);
        }
        if (text.empty()) {
            if (e.visible) {
                lv_obj_add_flag(e.label, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_width(e.label, 0);
                e.visible = false;
                e.last_text.clear();
            }
            if (e.companion != nullptr) {
                lv_obj_remove_flag(e.companion, LV_OBJ_FLAG_HIDDEN);
            }
            continue;
        }
        any_visible = true;
        if (!e.visible) {
            lv_obj_set_width(e.label, e.active_width);
            lv_obj_align(e.label, e.align, e.x_ofs, e.y_ofs);
            lv_obj_remove_flag(e.label, LV_OBJ_FLAG_HIDDEN);
            e.visible = true;
            if (e.companion != nullptr) {
                lv_obj_add_flag(e.companion, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (text != e.last_text) {
            lv_label_set_text(e.label, text.c_str());
            e.last_text = text;
        }
    }
    g_any_visible = any_visible;
}

bool GpioTimerCountdown::HasVisible() {
    return g_any_visible;
}

std::string GpioTimerCountdown::FormatFiredNotification(const GpioTimerFired& event,
                                                        const lv_font_t* font) {
    if (font == nullptr) {
        return "";
    }
    std::string text = event.device + (event.on ? " 已打开" : " 已关闭");
    if (FontHasText(font, text)) {
        return text;
    }
    text = "GPIO" + std::to_string(event.gpio) + (event.on ? " ON" : " OFF");
    return FontHasText(font, text) ? text : std::string();
}
