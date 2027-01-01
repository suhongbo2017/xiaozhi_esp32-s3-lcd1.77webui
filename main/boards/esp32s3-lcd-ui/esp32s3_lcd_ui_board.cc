/*
 * ESP32-S3 LCD UI board — 1.77 inch 128x160 ST7735S LCD + ES8311 codec.
 *
 * 硬件沿用 esp32s3-lcd-board（引脚见 config.h），UI/功能从 esp32s3-lcd20 移植：
 *  - 微信消息样式（CONFIG_USE_WECHAT_MESSAGE_STYLE）与 128x160 紧凑版式；
 *  - BOOT 双击显示/隐藏管理页二维码，长按/单击打断音乐播放；
 *  - 可选实体切歌/停止键（默认未启用）；
 *  - 为网页自定义 GPIO 提供已占用引脚列表。
 *
 * 与 LCD20 的关键差异：屏幕是 ST7735 128x160（非 ST7789 240x320）、
 * 音频是 ES8311 + I2S 双工（非 NS4168 + PDM 麦）、GPIO18 是屏幕 SPI CLK
 * （因此不移植 LCD20 的 LAMP_GPIO 灯执行器）。
 */

#include "wifi_board.h"
#include "audio_codec.h"
#include "codecs/es8311_audio_codec.h"
#include "codecs/no_audio_codec.h"
#include "display/lcd_display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "led/single_led.h"
#include "music/music_player.h"
#include "ui/qr_page.h"
#include "device/aht25.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/sdmmc_host.h>
#include <driver/spi_common.h>
#if SD_SPI_PROBE
#include <driver/sdspi_host.h>
#endif
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

#define TAG "Esp32S3LcdUiBoard"

/* Es8311AudioCodec 断言输入/输出采样率相等：ES8311 双工只跑同一采样率。
 * 取输出 24k 保证 TTS 质量，麦克风 24k 由 AudioService 重采样到 16k。 */
static constexpr int kEs8311DuplexSampleRate = AUDIO_OUTPUT_SAMPLE_RATE;

class Esp32S3LcdUiBoard : public WifiBoard {
private:
    Button boot_button_;
    std::unique_ptr<Button> next_button_;
    std::unique_ptr<Button> prev_button_;
    std::unique_ptr<Button> stop_button_;
    LcdDisplay* display_ = nullptr;
    i2c_master_bus_handle_t i2c_bus_ = nullptr;
    /* ES8311 的 esp_codec_dev 8-bit 从机地址；0 表示总线上未探测到 codec */
    uint8_t es8311_addr_ = 0;

    void InitializeI2c() {
        i2c_master_bus_config_t i2c_bus_cfg = {};
        i2c_bus_cfg.i2c_port = I2C_NUM_0;
        i2c_bus_cfg.sda_io_num = AUDIO_CODEC_I2C_SDA_PIN;
        i2c_bus_cfg.scl_io_num = AUDIO_CODEC_I2C_SCL_PIN;
        i2c_bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
        i2c_bus_cfg.glitch_ignore_cnt = 7;
        i2c_bus_cfg.intr_priority = 0;
        i2c_bus_cfg.trans_queue_depth = 0;
        i2c_bus_cfg.flags = { .enable_internal_pullup = 1 };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &i2c_bus_));

        /* ES8311 AD0=GND 时 7-bit 地址为 0x18；i2c_master_probe() 用 7-bit 地址。
         * 0x18 优先，0x30 兼容把 8-bit 地址直接当 7-bit 用的接线/旧配置。
         * 注意 esp_codec_dev 内部会把传进来的地址 >>1，所以给 codec 的是 8-bit 形式。 */
        static constexpr uint8_t kProbeAddrs[] = {0x18, 0x30};
        uint8_t probe_addr = 0;
        for (uint8_t addr : kProbeAddrs) {
            esp_err_t err = i2c_master_probe(i2c_bus_, addr, 100);
            if (err == ESP_OK) {
                probe_addr = addr;
                break;
            }
            ESP_LOGW(TAG, "ES8311 probe 0x%02X failed: %s", addr, esp_err_to_name(err));
        }
        if (probe_addr != 0) {
            es8311_addr_ = static_cast<uint8_t>(probe_addr << 1);
            ESP_LOGI(TAG, "ES8311 found at 7-bit 0x%02X (driver 8-bit addr 0x%02X)", probe_addr,
                     es8311_addr_);
        } else {
            ESP_LOGW(TAG, "ES8311 not found at 0x18/0x30; falling back to NS4168 + PDM mic "
                          "(NoAudioCodecSimplexPdm)");
        }

        /* AHT25 温湿度传感器复用同一条 I2C 总线：SDA=GPIO1, SCL=GPIO2, 地址 0x38。
         * 不存在时只打警告，不影响启动与其它功能。 */
        Aht25::GetInstance().Initialize(i2c_bus_);
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &panel_io));

        ESP_LOGD(TAG, "Install LCD driver");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 16;
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        display_ = new SpiLcdDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                     DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X,
                                     DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
        ESP_LOGI(TAG, "LCD %dx%d ready", DISPLAY_WIDTH, DISPLAY_HEIGHT);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            if (MusicPlayer::GetInstance().playing()) {
                ESP_LOGI(TAG, "BOOT button: interrupt music playback");
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Stop(); });
                return;
            }
            app.ToggleChatState();
        });

        /* 双击 BOOT：把管理页地址显示成二维码（手机扫一扫打开设置页） */
        boot_button_.OnDoubleClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                return;
            }
            auto* qr = &QrPage::GetInstance();
            if (qr->visible()) {
                qr->Hide();
            } else {
                qr->Show(GetDisplay(), "", 120);
            }
        });

        boot_button_.OnLongPress([this]() {
            if (MusicPlayer::GetInstance().playing()) {
                ESP_LOGI(TAG, "BOOT long press: interrupt music playback");
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Stop(); });
            }
        });
    }

    /* 可选实体切歌键：按键另一端接 GND，内部上拉，按下为低电平 */
    void InitializeMusicButtons() {
        if (MUSIC_NEXT_BUTTON_GPIO != GPIO_NUM_NC) {
            next_button_ = std::unique_ptr<Button>(new Button(MUSIC_NEXT_BUTTON_GPIO));
            next_button_->OnClick([]() {
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Next(); });
            });
            next_button_->OnDoubleClick([]() {
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Stop(); });
            });
            next_button_->OnLongPress([]() {
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Stop(); });
            });
            ESP_LOGI(TAG, "music next button: GPIO%d (click=next, double/long=stop)",
                     MUSIC_NEXT_BUTTON_GPIO);
        }
        if (MUSIC_STOP_BUTTON_GPIO != GPIO_NUM_NC) {
            stop_button_ = std::unique_ptr<Button>(new Button(MUSIC_STOP_BUTTON_GPIO));
            stop_button_->OnClick([]() {
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Stop(); });
            });
            ESP_LOGI(TAG, "music stop button: GPIO%d", MUSIC_STOP_BUTTON_GPIO);
        }
        if (MUSIC_PREV_BUTTON_GPIO != GPIO_NUM_NC) {
            prev_button_ = std::unique_ptr<Button>(new Button(MUSIC_PREV_BUTTON_GPIO));
            prev_button_->OnClick([]() {
                Application::GetInstance().Schedule([]() { MusicPlayer::GetInstance().Prev(); });
            });
            ESP_LOGI(TAG, "music prev button: GPIO%d (click=prev)", MUSIC_PREV_BUTTON_GPIO);
        }
    }

    /* SD 卡挂载：4-bit → 1-bit → 1-bit@400kHz 逐级回退。
     * 本板 TF 座若只接了 CLK/CMD/D0，4-bit 初始化会在 CMD1/ACMD41 超时（0x107）；
     * 高速下走线/上拉不足时也表现为卡不识别，故最后再用 probing 频率试一次。
     * esp_vfs_fat_sdmmc_mount() 失败时内部会调用 host.deinit() 释放控制器
     * （IDF vfs_fat_sdmmc.c cleanup → call_host_deinit），因此可以直接重试。 */
    bool MountSdCardWithSdmmc(const char* mode, int width, int freq_khz) {
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        host.slot = SDMMC_HOST_SLOT_0;
        host.max_freq_khz = freq_khz;

        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        slot.width = width;
        slot.clk = SDMMC_CLK_GPIO;
        slot.cmd = SDMMC_CMD_GPIO;
        slot.d0 = SDMMC_D0_GPIO;
        /* 1-bit 模式下未接的数据线必须显式置为 NC，避免驱动去占/拉高悬空脚 */
        slot.d1 = (width == 1) ? GPIO_NUM_NC : SDMMC_D1_GPIO;
        slot.d2 = (width == 1) ? GPIO_NUM_NC : SDMMC_D2_GPIO;
        slot.d3 = (width == 1) ? GPIO_NUM_NC : SDMMC_D3_GPIO;
        slot.cd = SDMMC_SLOT_NO_CD;
        slot.wp = SDMMC_SLOT_NO_WP;
        slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

        const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
            .format_if_mount_failed = false,
            .max_files = 5,
            .allocation_unit_size = 16 * 1024,
        };

        ESP_LOGI(TAG, "SD mount attempt: %s @ %d kHz", mode, freq_khz);
        sdmmc_card_t* card = nullptr;
        esp_err_t ret = esp_vfs_fat_sdmmc_mount(SD_CARD_MOUNT_POINT, &host, &slot, &mount_config,
                                                &card);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "SD mount failed [%s @ %d kHz]: %s (0x%x)", mode, freq_khz,
                     esp_err_to_name(ret), ret);
            return false;
        }
        sdmmc_card_print_info(stdout, card);
        ESP_LOGI(TAG, "SD card mounted at %s (%s @ %d kHz)", SD_CARD_MOUNT_POINT, mode, freq_khz);
        return true;
    }

    /* 注意：不要在这里调用 sdmmc_host_get_state()/sdmmc_host_deinit() 做“兜底释放”。
     * esp_vfs_fat_sdmmc_mount() 失败时已经通过 host.deinit_p(slot) 释放了控制器
     * （IDF v6.0.2 vfs_fat_sdmmc.c cleanup → call_host_deinit）。
     * 而 IDF v6.0.2 的 sdmmc_host_deinit_slot() 只把 slot 置空，没有清 s_ctlr：
     *   sdmmc_host_deinit_slot() { ...; sd_host_del_controller(s_ctlr); ... } // s_ctlr 残留
     * 随后 sdmmc_host_get_state() 会拿这个已释放的 s_ctlr 报告 host_initialized=true，
     * 再调 sdmmc_host_deinit() 就会从释放内存里取 del_ctlr 函数指针并跳到野地址
     * （实机表现为 InstructionFetchError，PC 落在 PSRAM 堆地址）。
     * 因此失败后直接返回/重试；重试时 sdmmc_host_init() 会覆盖 s_ctlr。 */
#if SD_SPI_PROBE
    /* 可选探测：同一组引脚改走 SPI（CLK/CMD→MOSI/D0→MISO，CS 借用 D3）。
     * 仅用于定位问题，失败不影响启动。 */
    bool ProbeSdCardSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = SDMMC_CMD_GPIO;
        buscfg.miso_io_num = SDMMC_D0_GPIO;
        buscfg.sclk_io_num = SDMMC_CLK_GPIO;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = 4096;
        esp_err_t ret = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "SD SPI probe: spi_bus_initialize failed: %s (0x%x)",
                     esp_err_to_name(ret), ret);
            return false;
        }

        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = SPI2_HOST;
        host.max_freq_khz = SDMMC_FREQ_PROBING;

        sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
        slot.host_id = SPI2_HOST;
        slot.gpio_cs = SDMMC_D3_GPIO;
        slot.gpio_cd = SDSPI_SLOT_NO_CD;
        slot.gpio_wp = SDSPI_SLOT_NO_WP;

        const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
            .format_if_mount_failed = false,
            .max_files = 5,
            .allocation_unit_size = 16 * 1024,
        };

        ESP_LOGI(TAG, "SD SPI probe: CLK=%d MOSI=%d MISO=%d CS=%d @ %d kHz", SDMMC_CLK_GPIO,
                 SDMMC_CMD_GPIO, SDMMC_D0_GPIO, SDMMC_D3_GPIO, SDMMC_FREQ_PROBING);
        sdmmc_card_t* card = nullptr;
        ret = esp_vfs_fat_sdspi_mount(SD_CARD_MOUNT_POINT, &host, &slot, &mount_config, &card);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "SD SPI probe failed: %s (0x%x), 更像供电/接触/接线问题",
                     esp_err_to_name(ret), ret);
            spi_bus_free(SPI2_HOST);
            return false;
        }
        sdmmc_card_print_info(stdout, card);
        ESP_LOGI(TAG, "SD SPI probe OK: 卡在 SPI 模式可用，重点复查 SDMMC 数据线与时序");
        return true;
    }
#endif

    void InitializeSdCard() {
        ESP_LOGI(TAG, "SD pins: CLK=%d CMD=%d D0=%d D1=%d D2=%d D3=%d (slot0)", SDMMC_CLK_GPIO,
                 SDMMC_CMD_GPIO, SDMMC_D0_GPIO, SDMMC_D1_GPIO, SDMMC_D2_GPIO, SDMMC_D3_GPIO);

        struct SdAttempt {
            const char* mode;
            int width;
            int freq_khz;
        };
        const SdAttempt attempts[] = {
            {"4-bit", 4, SDMMC_FREQ_DEFAULT},
            {"1-bit", 1, SDMMC_FREQ_DEFAULT},
            {"1-bit-probing", 1, SDMMC_FREQ_PROBING},
        };
        for (const SdAttempt& attempt : attempts) {
            if (MountSdCardWithSdmmc(attempt.mode, attempt.width, attempt.freq_khz)) {
                return;
            }
        }

#if SD_SPI_PROBE
        if (ProbeSdCardSpi()) {
            return;
        }
#else
        ESP_LOGW(TAG, "SD SPI probe skipped (SD_SPI_PROBE=0)");
#endif

        /* 三次失败路径都已由 mount 内部 deinit；这里只报告，不再触碰 SDMMC host。 */
        ESP_LOGE(TAG, "未检测到 SD 卡：4-bit/1-bit/400kHz 三次尝试均失败，SD 功能已跳过；"
                      "请查卡座接触、3V3 供电、CMD 上拉(~10k) 以及 CLK/CMD/D0 走线");
    }

public:
    Esp32S3LcdUiBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeI2c();
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeMusicButtons();
        InitializeSdCard();
    }

    /* 本板无板载可控 LED；返回 SingleLed(NC) 与 esp32s3-lcd 板行为一致 */
    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
        if (es8311_addr_ != 0) {
            static Es8311AudioCodec audio_codec(
                i2c_bus_,
                I2C_NUM_0,
                kEs8311DuplexSampleRate,
                kEs8311DuplexSampleRate,
                AUDIO_I2S_GPIO_MCLK,
                AUDIO_I2S_GPIO_BCLK,
                AUDIO_I2S_GPIO_WS,
                AUDIO_I2S_GPIO_DOUT,
                AUDIO_I2S_GPIO_DIN,
                AUDIO_CODEC_PA_PIN,
                es8311_addr_,
                AUDIO_INPUT_REFERENCE);
            return &audio_codec;
        }
        /* 没有 ES8311 时不要再构造 Es8311AudioCodec（会 assert 重启）。
         * 换成外置 NS4168（I2S 输入功放）+ PDM 麦克风模块时使用
         * NoAudioCodecSimplexPdm：扬声器标准 I2S + 麦克风 PDM。 */
        static NoAudioCodecSimplexPdm audio_codec(
            AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_PDM_MIC_GPIO_CLK, AUDIO_PDM_MIC_GPIO_DIN);
        return &audio_codec;
    }

    /* 网页自定义 GPIO 时禁止占用板上已使用的引脚 */
    std::vector<std::pair<int, std::string>> ReservedGpios() override {
        return {
            {BOOT_BUTTON_GPIO, "启动键 BOOT"},
            {AUDIO_CODEC_I2C_SDA_PIN, "音频 I2C SDA"},
            {AUDIO_CODEC_I2C_SCL_PIN, "音频 I2C SCL"},
            {AUDIO_CODEC_PA_PIN, "功放使能"},
            {AUDIO_I2S_GPIO_MCLK, "音频 MCLK"},
            {AUDIO_I2S_GPIO_BCLK, "音频 BCLK"},
            {AUDIO_I2S_GPIO_WS, "音频 WS"},
            {AUDIO_I2S_GPIO_DOUT, "喇叭数据"},
            {AUDIO_I2S_GPIO_DIN, "麦克风数据"},
            {DISPLAY_CLK_PIN, "屏幕 SPI CLK"},
            {DISPLAY_MOSI_PIN, "屏幕 SPI MOSI"},
            {DISPLAY_RST_PIN, "屏幕复位"},
            {DISPLAY_DC_PIN, "屏幕 DC"},
            {DISPLAY_CS_PIN, "屏幕 CS"},
            {SDMMC_CLK_GPIO, "SD 卡 CLK"},
            {SDMMC_CMD_GPIO, "SD 卡 CMD"},
            {SDMMC_D0_GPIO, "SD 卡 D0"},
            {SDMMC_D1_GPIO, "SD 卡 D1"},
            {SDMMC_D2_GPIO, "SD 卡 D2"},
            {SDMMC_D3_GPIO, "SD 卡 D3"},
        };
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        return nullptr;
    }
};

DECLARE_BOARD(Esp32S3LcdUiBoard);
