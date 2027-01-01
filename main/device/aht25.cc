#include "aht25.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <esp_log.h>

#include <cmath>

#define TAG "AHT25"

namespace {
constexpr uint8_t kStatusCmd = 0x71;
constexpr uint8_t kInitCmd[] = {0xE1, 0x08, 0x00};
constexpr uint8_t kMeasureCmd[] = {0xAC, 0x33, 0x00};
constexpr int kI2cTimeoutMs = 100;
}  // namespace

Aht25& Aht25::GetInstance() {
    static Aht25 instance;
    return instance;
}

bool Aht25::WriteLocked(const uint8_t* data, size_t len) {
    if (dev_ == nullptr) {
        return false;
    }
    return i2c_master_transmit(dev_, data, len, kI2cTimeoutMs) == ESP_OK;
}

bool Aht25::ReadStatusLocked(uint8_t* status) {
    if (dev_ == nullptr || status == nullptr) {
        return false;
    }
    /* AHT25 datasheet: send 0x71 then read the status byte. Some compatible
     * parts return the same status byte on a plain read; fall back to that. */
    uint8_t cmd = kStatusCmd;
    if (i2c_master_transmit_receive(dev_, &cmd, 1, status, 1, kI2cTimeoutMs) == ESP_OK) {
        return true;
    }
    return i2c_master_receive(dev_, status, 1, kI2cTimeoutMs) == ESP_OK;
}

uint8_t Aht25::Crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80) {
                crc = static_cast<uint8_t>((crc << 1) ^ 0x31);
            } else {
                crc = static_cast<uint8_t>(crc << 1);
            }
        }
    }
    return crc;
}

bool Aht25::Initialize(i2c_master_bus_handle_t bus, uint8_t address) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) {
        return present_;
    }
    bus_ = bus;
    address_ = address;
    if (bus_ == nullptr) {
        ESP_LOGW(TAG, "AHT25 init skipped: null I2C bus");
        return false;
    }

    esp_err_t err = i2c_master_probe(bus_, address_, kI2cTimeoutMs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AHT25 not found at 0x%02X: %s", address_, esp_err_to_name(err));
        return false;
    }

    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address = address_;
    dev_cfg.scl_speed_hz = 100 * 1000;   /* 100 kHz: 比 400 kHz 更耐受外接杜邦线 */
    dev_cfg.scl_wait_us = 0;
    dev_cfg.flags.disable_ack_check = 0;
    err = i2c_master_bus_add_device(bus_, &dev_cfg, &dev_);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "AHT25 add device failed: %s", esp_err_to_name(err));
        dev_ = nullptr;
        return false;
    }
    initialized_ = true;

    /* Power-on stabilization (datasheet: >=100 ms). */
    vTaskDelay(pdMS_TO_TICKS(120));

    uint8_t status = 0;
    const bool status_ok = ReadStatusLocked(&status);
    const bool calibrated = status_ok && (status & 0x08) != 0;
    if (!calibrated) {
        if (!WriteLocked(kInitCmd, sizeof(kInitCmd))) {
            ESP_LOGE(TAG, "AHT25 init command failed");
            present_ = false;
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        for (int i = 0; i < 10; ++i) {
            if (ReadStatusLocked(&status) && (status & 0x80) == 0 && (status & 0x08) != 0) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if ((status & 0x08) == 0) {
            ESP_LOGW(TAG, "AHT25 status=0x%02X after init (CAL bit not set)", status);
        }
    }

    present_ = true;
    ESP_LOGI(TAG, "AHT25 found at 0x%02X (status=0x%02X)", address_, status);
    return true;
}

bool Aht25::IsAvailable() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return present_;
}

bool Aht25::Read(float* temperature, float* humidity) {
    if (temperature == nullptr || humidity == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!present_ || dev_ == nullptr) {
        return false;
    }

    if (!WriteLocked(kMeasureCmd, sizeof(kMeasureCmd))) {
        ESP_LOGW(TAG, "AHT25 trigger measurement failed");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(85));

    /* Read status + 5 data bytes + CRC. If the sensor is still busy, retry
     * the read for up to ~50 ms before giving up. */
    uint8_t data[7] = {};
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (i2c_master_receive(dev_, data, sizeof(data), kI2cTimeoutMs) != ESP_OK) {
            ESP_LOGW(TAG, "AHT25 read failed");
            return false;
        }
        if ((data[0] & 0x80) == 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (data[0] & 0x80) {
        ESP_LOGW(TAG, "AHT25 still busy (status=0x%02X)", data[0]);
        return false;
    }
    if (Crc8(data, 6) != data[6]) {
        ESP_LOGW(TAG, "AHT25 CRC mismatch: got=0x%02X calc=0x%02X", data[6], Crc8(data, 6));
        return false;
    }

    const uint32_t raw_h = (static_cast<uint32_t>(data[1]) << 12) |
                           (static_cast<uint32_t>(data[2]) << 4) |
                           (static_cast<uint32_t>(data[3]) >> 4);
    const uint32_t raw_t = (static_cast<uint32_t>(data[3] & 0x0F) << 16) |
                           (static_cast<uint32_t>(data[4]) << 8) |
                           static_cast<uint32_t>(data[5]);
    const float t = static_cast<float>(raw_t) * 200.0f / 1048576.0f - 50.0f;
    const float h = static_cast<float>(raw_h) * 100.0f / 1048576.0f;
    if (!std::isfinite(t) || !std::isfinite(h) || t < -45.0f || t > 90.0f ||
        h < 0.0f || h > 100.5f) {
        ESP_LOGW(TAG, "AHT25 out-of-range reading: T=%.2f H=%.2f", t, h);
        return false;
    }

    *temperature = t;
    *humidity = h;
    return true;
}
