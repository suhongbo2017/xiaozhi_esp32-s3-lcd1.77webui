#ifndef AHT25_H
#define AHT25_H

#include <driver/i2c_master.h>
#include <esp_err.h>

#include <mutex>

/**
 * AHT25 温湿度传感器驱动（I2C 地址 0x38）。
 *
 * 接线：VDD=3.3V, GND, SDA=GPIO1, SCL=GPIO2（共用板级 I2C 总线）。
 * 协议参考 AHT25 Data Sheet V1.0：
 *   - 初始化/校准命令: 0xE1 0x08 0x00
 *   - 触发测量命令:   0xAC 0x33 0x00
 *   - 测量完成后读取 7 字节：status + 5 字节原始数据 + CRC8(0x31)
 *       RH = raw_h / 2^20 * 100
 *       T  = raw_t / 2^20 * 200 - 50
 *
 * 传感器不存在（0x38 无应答）时 Initialize 返回 false，后续 Read 直接失败，
 * 不影响设备启动和其它功能。
 */
class Aht25 {
public:
    static Aht25& GetInstance();

    /** 把传感器挂到已有 I2C master 总线上；可重复调用 */
    bool Initialize(i2c_master_bus_handle_t bus, uint8_t address = 0x38);

    bool IsAvailable() const;

    /** 触发一次测量并返回温度(°C)/湿度(%RH)；失败返回 false */
    bool Read(float* temperature, float* humidity);

private:
    Aht25() = default;
    ~Aht25() = default;
    Aht25(const Aht25&) = delete;
    Aht25& operator=(const Aht25&) = delete;

    bool ReadStatusLocked(uint8_t* status);
    bool WriteLocked(const uint8_t* data, size_t len);
    static uint8_t Crc8(const uint8_t* data, size_t len);

    mutable std::mutex mutex_;
    i2c_master_bus_handle_t bus_ = nullptr;
    i2c_master_dev_handle_t dev_ = nullptr;
    uint8_t address_ = 0x38;
    bool initialized_ = false;
    bool present_ = false;
};

#endif  // AHT25_H
