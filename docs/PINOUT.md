# 引脚表（`esp32s3-lcd-ui`）

来源：`main/boards/esp32s3-lcd-ui/config.h`。本板只支持这一份引脚定义，不要按 LCD20 的
ST7789 240×320 + NS4168 + PDM 麦方案改写。

## 总线引脚

| 功能 | 信号 | GPIO | 方向 | 用途/备注 |
| --- | --- | --- | --- | --- |
| LCD（SPI3） | MOSI | **17** | 输出 | 屏幕数据；SPI3_HOST，40 MHz，SPI mode 0 |
| | CLK | **18** | 输出 | 屏幕时钟；因此 LCD20 的 LAMP_GPIO 灯执行器没有移植 |
| | DC | **16** | 输出 | 命令/数据选择 |
| | RST | **15** | 输出 | 面板复位 |
| | CS | **21** | 输出 | 面板片选 |
| | MISO | — | — | 未接（`GPIO_NUM_NC`） |
| | 背光 | — | — | `GPIO_NUM_NC`，LEDA 常亮，无亮度控制 |
| 音频 I2S（双工） | MCLK | **5** | 输出 | ES8311 主时钟 |
| | BCLK | **3** | 输出 | I2S 位时钟 |
| | WS | **4** | 输出 | I2S 字选择/LRCK |
| | DOUT | **7** | 输出 | 扬声器数据：ESP32-S3 → ES8311 |
| | DIN | **6** | 输入 | 麦克风数据：ES8311 → ESP32-S3 |
| I2C（ES8311 / AHT25） | SDA | **1** | 双向 | ES8311 / AHT25（0x38）共用；代码启用内部上拉 |
| | SCL | **2** | 输出 | ES8311 / AHT25 控制总线时钟；代码启用内部上拉 |
| 功放 | PA 使能 | **8** | 输出 | 接 NS4150B 的 SD 脚；由 ES8311 codec 控制 |
| 按键 | BOOT | **0** | 输入 | 启动 strapping 脚；单击/双击/长按见下 |
| SD 卡（SDMMC） | CLK | **36** | 输出 | SDMMC slot 0 |
| | CMD | **35** | 双向 | SDMMC 命令 |
| | D0 | **37** | 双向 | SDMMC 数据 0 |
| | D1 | **38** | 双向 | SDMMC 数据 1 |
| | D2 | **33** | 双向 | SDMMC 数据 2 |
| | D3 | **34** | 双向 | SDMMC 数据 3；`SD_SPI_PROBE=1` 时借用为 SPI CS |

## 屏幕

- 面板：1.77 寸 **ST7735S**，128×160，RGB565。
- 总线：`SPI3_HOST`，`pclk_hz = 40 MHz`，`spi_mode = 0`，`trans_queue_depth = 10`。
- 初始化：`esp_lcd_new_panel_st7789()`（仓库沿用该串行面板驱动），
  `DISPLAY_MIRROR_X=true`、`DISPLAY_MIRROR_Y=true`、`DISPLAY_SWAP_XY=false`、
  `DISPLAY_INVERT_COLOR=false`、RGB 顺序、偏移 0。
- 背光没有 GPIO：`DISPLAY_BACKLIGHT_PIN = GPIO_NUM_NC`，`Board::GetBacklight()` 返回 `nullptr`。
  管理页亮度滑块和 `self.screen.set_brightness` 在本板不生效。

## 音频

- codec：ES8311，I2S **双工**；输入/输出都跑 **24 kHz**（`kEs8311DuplexSampleRate =
  AUDIO_OUTPUT_SAMPLE_RATE`），麦克风 24 kHz 数据由 `AudioService` 重采样到 16 kHz 上送。
- I2C：7-bit 地址 **0x18**（AD0 接地）。`esp_codec_dev` 使用 8-bit 地址并在内部右移，所以驱动层
  传 `0x30`。板级启动先探测 `0x18`，再兼容探测 `0x30`；都探测不到时回退
  `NoAudioCodecSimplex`，不会反复重启。
- PA：GPIO8 接 NS4150B 的 SD/使能脚；`AUDIO_CODEC_PA_PIN` 传给 `Es8311AudioCodec`。
- 单麦、`AUDIO_INPUT_REFERENCE=false`，没有参考声道，因此不启用设备端 AEC。
- `config.h` 里保留了一套 `AUDIO_I2S_METHOD_SIMPLEX` 宏，但默认未定义；实际使用双工。
- **AHT25 温湿度传感器**：I2C 地址 `0x38`，与 ES8311 共用 **SDA=GPIO1 / SCL=GPIO2**，
  VDD 接 3.3V、GND 共地；总线内部上拉已启用，长线建议模块自带 4.7 kΩ 上拉并把线控制在
  20–30 cm 内。启动时探测 0x38，存在则在待机页天气行显示 `室温25.3°C 48%`（每 5 秒测量一次，
  变化才刷新）；未接传感器时该行回退显示网络天气。MCP 工具 `self.sensor.get_temp_humi` 可直接语音询问温湿度。
- **替换音频模块（NS4168 I2S 功放 + PDM 数字麦，7 针小板）**：ES8311 探测失败时回退到
  `NoAudioCodecSimplexPdm`，接线如下：

| 模块引脚（丝印分组） | 接到 ESP32-S3 | 说明 |
| --- | --- | --- |
| VCC / GND（PWR） | 3.3V / GND | 必须共地 |
| LRCLK（SPK） | GPIO8 | I2S 帧时钟 |
| BCLK（SPK） | GPIO3 | I2S 位时钟 |
| SDA（SPK） | GPIO7 | **功放 I2S 数据输入 SDATA，不是 I2C** |
| CLK（MIC） | GPIO5 | PDM 时钟（ESP32 → 麦克风） |
| DATA（MIC） | GPIO6 | PDM 数据（麦克风 → ESP32） |
| JST 喇叭座 | 4Ω/8Ω 小喇叭 | 模块自带功放输出 |

  ES8311 的 I2C（GPIO1/2）和原 PA 脚在此模式下不用；旧 `NoAudioCodecSimplex` I2S 麦
  （GPIO4 WS / GPIO5 SCK / GPIO6 DIN）不适用于该 PDM 模块。

## 按键

BOOT 接 GPIO0，低电平按下：

| 操作 | 行为 |
| --- | --- |
| 单击 | `kDeviceStateStarting` 时进入 Wi-Fi 配网；音乐播放中停止音乐；否则切换对话状态 |
| 双击 | 显示/隐藏管理页二维码（默认 120 秒后自动隐藏） |
| 长按 | 音乐播放中停止音乐 |

没有触摸、音量键、实体切歌键；`TOUCH_BUTTON_GPIO`、`VOLUME_UP/DOWN_BUTTON_GPIO`、
`MUSIC_NEXT/PREV/STOP_BUTTON_GPIO` 都是 `GPIO_NUM_NC`。

## SD 卡

- 接口：SDMMC slot 0，4-bit 引出；`cd`/`wp` 不接。
- 引脚：CLK=36、CMD=35、D0=37、D1=38、D2=33、D3=34。
- 挂载顺序：4-bit@20 MHz → 1-bit@20 MHz → 1-bit@400 kHz；失败不影响启动，也不自动格式化。
- 当前实机常见结果是三次都返回 `0x107`（`ESP_ERR_TIMEOUT`），SD 功能不可用。详见
  [TROUBLESHOOTING.md](TROUBLESHOOTING.md#sd-卡0x107)。
- `SD_SPI_PROBE=1`（`config.h`，默认 0）时，SDMMC 全失败后会用同一组引脚走 SPI2 再探测：
  CLK=36 作 SCLK、CMD=35 作 MOSI、D0=37 作 MISO、D3=34 作 CS。仅诊断用，需重新编译。

## 电源相关

| 项目 | 说明 |
| --- | --- |
| Type-C | 两个 Type-C，VBUS 汇流后经 SW1 送 AMS1117-3.3 |
| 排针 | +5V、+3.3V 与板上电源网络并联，可取自排针或由排针外接 |
| 禁止 | **USB 与外接 5V 不可同时接入**，会倒灌/损坏电源 |
| 电池 | 无电池座、无充放电管理 |

## 保留引脚与可用引脚

固件把下面这些脚视为不可用于自定义 GPIO 开关：

### 固定危险脚（与板型无关）

| GPIO | 原因 |
| --- | --- |
| 0 | 启动键 BOOT |
| 19 | USB D- |
| 20 | USB D+ |
| 43 | 串口 UART0 TX |
| 44 | 串口 UART0 RX |
| 46 | ESP32-S3 启动模式 strapping 脚 |
| 26–37 | 封装内 flash/PSRAM；Quad PSRAM 实际占 26–32，代码把 26–37 全部保留 |

### 板载占用

| GPIO | 用途 |
| --- | --- |
| 0 | BOOT |
| 1 / 2 | ES8311 I2C SDA / SCL |
| 3 / 4 / 5 / 6 / 7 / 8 | I2S BCLK / WS / MCLK / DIN / DOUT / PA |
| 15 / 16 / 17 / 18 / 21 | LCD RST / DC / MOSI / CLK / CS |
| 33 / 34 / 35 / 36 / 37 / 38 | SD D2 / D3 / CMD / CLK / D0 / D1 |

### 仍可配置的引脚

未配置任何用户开关时，`GET /api/gpio` 的 `available` 为：

```text
9, 10, 11, 12, 13, 14, 39, 40, 41, 42, 45, 47, 48
```

GPIO22–25 在 ESP32-S3 上不存在，代码直接跳过。每占用一个用户开关，`available` 会少一个脚；
`used` 会同时列出固定危险脚、板载脚和已配置开关及原因。

## 快速核对表（与 README 相同）

| 功能 | 信号 | GPIO |
| --- | --- | --- |
| LCD | MOSI / CLK / DC / RST / CS | 17 / 18 / 16 / 15 / 21 |
| 音频 I2S | MCLK / BCLK / WS / DOUT / DIN | 5 / 3 / 4 / 7 / 6 |
| ES8311 I2C | SDA / SCL | 1 / 2 |
| 功放 | PA | 8 |
| 按键 | BOOT | 0 |
| SD | CLK / CMD / D0 / D1 / D2 / D3 | 36 / 35 / 37 / 38 / 33 / 34 |
