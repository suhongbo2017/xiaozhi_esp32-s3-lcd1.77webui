# 小智 ESP32-S3 LCD 1.77" WebUI 固件（`esp32s3-lcd-ui`）

面向 **ESP32-S3 + 1.77 寸 128×160 ST7735 LCD + ES8311 音频** 的独立单板型小智语音助手固件。
本仓库只支持 `esp32s3-lcd-ui` 一个板型，去掉了上游的多板型菜单与变体矩阵，开箱即可编译、烧录、使用。

> **English summary**: A single-board XiaoZhi voice-assistant firmware for ESP32-S3 with a
> 1.77" 128×160 ST7735 LCD and an ES8311 codec. Build with ESP-IDF v6.0.2; use
> `python scripts/build.py esp32s3-lcd-ui --name esp32s3-lcd-ui` or the documented
> `idf.py` command. The web admin UI is served at `http://<ip>/` (port 80). Wake word: 你好小智.

## 功能

- 语音对话：WebSocket / MQTT-UDP 双协议，AFE 唤醒 + VAD，麦克风上行、TTS 下行
- 语音唤醒词：**你好小智**（`CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS`，ESP-SR WN9）
- MCP 工具：设备状态、音量、屏幕亮度/主题/截图/图片预览、LED 工具等
- 音乐播放：在线音乐服务（搜索、歌词、OGG/Opus 流播放），播放时自动压低音量便于唤醒打断
- 股票行情：小屏自选行情页（128×160 下显示 2 行）
- 屏幕 UI：待机页、二维码页、微信气泡聊天、紧凑版式（`CONFIG_LCD_UI_COMPACT`）
- Web 管理页：`http://<ip>/`（80 端口），可配置 Wi-Fi、设备参数、GPIO、日志、OTA、资源
- OTA 升级与 assets 分区在线资源更新
- BOOT 键交互：单击对话/打断音乐、双击显示或隐藏管理页二维码、长按停止音乐

## 硬件规格

| 项目 | 规格 |
| --- | --- |
| SoC | ESP32-S3（rev 0.2），双核 Xtensa LX7，240 MHz |
| Flash | 16 MB |
| PSRAM | 8 MB，**Quad（4 线）@ 80 MHz**（ESP-PSRAM64H；必须覆盖默认的 OCT 配置） |
| 屏幕 | 1.77 寸 ST7735S，128×160，SPI3，40 MHz，背光常亮（无 GPIO 控制） |
| 音频 | ES8311 codec，I2S 双工（24 kHz），I2C 地址 7-bit **0x18**，PA 使能 GPIO8 |
| 按键 | BOOT（GPIO0），无触摸、无板载可控 LED（仅电源指示灯） |
| SD 卡 | SDMMC 4-bit 引出，**当前固件不可用**（mount 返回 `0x107` 超时） |
| 分区表 | `partitions/v2/16m.csv`（16 MB，双 OTA + 8 MB assets） |

## 引脚表

| 功能 | 信号 | GPIO |
| --- | --- | --- |
| LCD（SPI3） | MOSI | 17 |
| | CLK | 18 |
| | DC | 16 |
| | RST | 15 |
| | CS | 21 |
| | 背光 | 无（常亮） |
| 音频 I2S | MCLK | 5 |
| | BCLK | 3 |
| | WS | 4 |
| | DOUT（扬声器） | 7 |
| | DIN（麦克风） | 6 |
| ES8311 I2C | SDA | 1 |
| | SCL | 2 |
| | PA 使能（NS4150B SD） | 8 |
| 按键 | BOOT | 0 |
| SD 卡（当前不可用） | CLK | 36 |
| | CMD | 35 |
| | D0 / D1 / D2 / D3 | 37 / 38 / 33 / 34 |

说明：

- Quad PSRAM 占用 GPIO26–32，与上表无冲突。
- ES8311 的 AD0 接地，7-bit I2C 地址为 `0x18`；`esp_codec_dev` 使用 8-bit 地址并在内部右移，
  因此驱动层传入 `0x30`。板级启动会先探测 `0x18`，再兼容探测 `0x30`；都探测不到时回退到
  `NoAudioCodecSimplex` 并打印警告，不会因 codec 缺失而反复重启。
- ES8311 双工要求输入/输出同采样率，本板统一 24 kHz；麦克风数据由 `AudioService` 重采样到
  16 kHz 上送。单麦、无参考声道，因此不启用设备端 AEC。

## 构建

### 环境要求

- **ESP-IDF v6.0.2**（CI 使用 `espressif/idf:v6.0.2` 镜像）
- Python 3、`git`
- 首次构建需要联网下载 Component Manager 依赖（约数百 MB，取决于缓存）

先初始化 ESP-IDF 环境：

```sh
# Linux / macOS
. $IDF_PATH/export.sh

# Windows PowerShell
C:\esp-idf\export.ps1
```

### 方式一：仓库构建脚本（推荐，与 CI 一致）

```sh
python scripts/build.py esp32s3-lcd-ui --name esp32s3-lcd-ui
```

脚本会设置 `IDF_TARGET=esp32s3`、写入板型 `sdkconfig`、执行 `idf.py build`，最后生成
`build/merged-binary.bin`。

可先确认唯一的板型：

```sh
python scripts/build.py --list-boards
```

### 方式二：原生 `idf.py`

```sh
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;main/boards/esp32s3-lcd-ui/sdkconfig.defaults" set-target esp32s3
idf.py build
idf.py merge-bin
```

三个 defaults 文件缺一不可：

- `sdkconfig.defaults`：16 MB flash、`partitions/v2/16m.csv`、LVGL/编译选项
- `sdkconfig.defaults.esp32s3`：QIO flash、240 MHz、唤醒词模型等 S3 默认项
- `main/boards/esp32s3-lcd-ui/sdkconfig.defaults`：本板 PSRAM **Quad 模式**、ST7735 128×160、
  微信气泡 + 紧凑 UI、Montserrat 24 等

> 注意：默认 S3 配置是 **OCT PSRAM**，本板是 Quad。若漏掉板级 defaults，启动会因 PSRAM
> 初始化失败而反复重启。

## 烧录

USB 连接开发板，确认串口（Windows 例如 `COM5`，Linux 例如 `/dev/ttyACM0`）：

```sh
idf.py -p COM5 flash monitor
```

`idf.py flash` 会同时写入 bootloader、分区表、应用和默认 assets 分区。

也可以直接烧写合并固件：

```sh
esptool.py -p COM5 -b 460800 --before default_reset --after hard_reset \
  write_flash 0x0 build/merged-binary.bin
```

### 分区说明（`partitions/v2/16m.csv`）

| 分区 | 类型 | 偏移 | 大小 |
| --- | --- | --- | --- |
| nvs | data/nvs | 0x9000 | 16 KB |
| otadata | data/ota | 0xd000 | 8 KB |
| phy_init | data/phy | 0xf000 | 4 KB |
| ota_0 | app/ota_0 | **0x20000** | 0x3f0000（4 MB） |
| ota_1 | app/ota_1 | 0x410000 | 0x3f0000（4 MB） |
| assets | data/spiffs | **0x800000** | 8 MB |

OTA 时写入非活动 `ota_x` 分区；assets 分区存放字体、表情、音效与语言资源，可由 OTA/管理页更新。

## 使用

1. 首次上电进入 Wi-Fi 配网（默认热点配网，也支持 ESP-BluFi）。
2. 配网成功后说出唤醒词 **“你好小智”**，听到提示音后开始对话。
3. 管理页：浏览器打开 `http://<设备IP>/`（**80 端口**）。单击 BOOT 可切对话/打断音乐，
   双击 BOOT 在屏幕上显示管理页二维码，手机扫码即可打开。
4. 管理页可修改 Wi-Fi、设备参数、自定义 GPIO、查看日志、执行 OTA 与资源更新。

### 定时开关（语音）

自定义 GPIO 开关支持定时翻转，一句话即可落到硬件上，不需要一直说“现在关”：

- “30 秒后关掉台灯”
- “过一分钟打开风扇”（模型会换算成 `delay_seconds=60`）
- “十秒后关”
- “取消台灯的定时” / “还有哪些定时”

设备端工具（可在 `GET /api/mcp_tools` 的返回里确认已注册）：

| 工具 | 参数 | 说明 |
| --- | --- | --- |
| `self.gpio.set` | `device`, `state`, `delay_seconds`（可选）, `confirm`（可选，默认 false） | `state` 为 `on`/`off`/`toggle`；`delay_seconds` 缺省 0 表示立即执行，大于 0 表示安排定时并立即返回；已有定时时只有 `confirm=true` 才覆盖 |
| `self.gpio.timer.list` | 无 | 列出挂起的定时：开关名、目标状态、剩余秒数 |
| `self.gpio.timer.cancel` | `device`（或 `id`） | 取消该开关的定时，不影响开关当前状态 |
| `self.gpio.list` | 无 | 开关状态；已设定时的会显示“（定时：28 秒后关）” |

规则：

- **覆盖已有定时必须先确认**：该开关已有未到期的定时时，默认调用不会取消/替换旧定时，
  而是返回一句确认话术（含旧定时剩余秒数）。模型必须把这句话转述给用户并等待明确同意，
  之后带 `confirm=true` 再调用才会替换；新回复形如“已替换：「台灯」原 15 秒后关闭 → 新 30 秒后打开”。
- `self.gpio.timer.cancel` 是显式取消意图，不需要 `confirm`。
- 每个开关只保留一条定时，设备端最多 8 条；设备重启后定时自然消失，**不影响 NVS 里的开关配置**。
- 定时到点后按当时配置执行（`toggle` 为翻转当时状态）。

HTTP 接口（与 MCP 同一语义，便于无语音验证）：

```sh
# 30 秒后关闭台灯；若已有定时则返回 ok:false + need_confirm:true
curl -s -X POST http://<设备IP>/api/gpio -H 'Content-Type: application/json' \
  -d '{"name":"台灯","state":"off","delay_seconds":30}'

# 用户确认后带 confirm=true 才替换
curl -s -X POST http://<设备IP>/api/gpio -H 'Content-Type: application/json' \
  -d '{"name":"台灯","state":"off","delay_seconds":30,"confirm":true}'

# GET /api/gpio 的 devices[*].timer_seconds_left 给出剩余秒数（无定时为 0）
curl -s http://<设备IP>/api/gpio
```

覆盖确认的对话示例：

```text
用户：30 秒后关掉台灯
小智：台灯已有定时：15 秒后关闭。要改成 30 秒后关闭吗？需要用户确认后才能替换。
用户：好，改吧
（模型带相同的 device/state/delay_seconds 和 confirm=true 再次调用 self.gpio.set）
小智：已替换：「台灯」原 15 秒后关闭 → 新 30 秒后关闭。
```

验证：该开关当前没有定时时，对设备说“30 秒后关掉台灯”，管理页日志接口应依次出现
`[GPIO] timer scheduled device=台灯 state=off in=30s` 和约 30 秒后的
`[GPIO] timer fired device=台灯 state=off`：

```sh
curl "http://<设备IP>/api/log?n=200" | grep "\[GPIO\] timer"
```

定时挂起期间再次唤醒小智说“台灯现在是什么状态”或直接问“还有哪些定时”，
`self.gpio.list` / `self.gpio.timer.list` 会返回剩余秒数；到点后开关状态应改变。

覆盖确认可这样验证：先安排一个 60 秒的定时，再要求改成 30 秒但不确认。日志应出现
`[GPIO] timer replace needs confirm`，且 `self.gpio.timer.list` 仍是原来的 60 秒定时；
用户明确同意后模型带 `confirm=true` 再调用，日志才出现 `[GPIO] timer canceled ... (replaced)`
和新的 `[GPIO] timer scheduled ...`。

## 已知问题与限制

- **SD 卡挂载仍不稳**：早期固件 4-bit 挂载返回 `0x107`（`ESP_ERR_TIMEOUT`，卡对 CMD1/ACMD41
  无响应），旧 2.4.2 固件同硬件同样失败，不是移植引入。现在按 **4-bit@20MHz → 1-bit@20MHz →
  1-bit@400kHz** 逐级回退（不同频率/位宽都重新初始化 host 与 slot），每次尝试都会打印模式、频率和
  `esp_err_t`，失败不影响其它功能，也不会自动格式化卡：
  - `SD card mounted at /sdcard (1-bit @ 20000 kHz)`：卡座只接了 CLK/CMD/D0，或 4-bit 数据线有问题；
    功能可用，只是读写比 4-bit 慢。
  - 三条 `SD mount failed [...]` 都是 `ESP_ERR_TIMEOUT (0x107)`：卡完全不应答，优先查卡座接触、
    3V3 供电、CMD 上拉电阻（约 10k）以及 CLK/CMD/D0 走线与短路；软件侧无法再救。
  - 出现其它错误码（如 `ESP_ERR_NOT_FOUND`、`ESP_FAIL`）：卡在初始化/FAT 阶段失败，多为接触不良或卡
    本身有问题。
  - 可选诊断开关 `SD_SPI_PROBE`（`boards/esp32s3-lcd-ui/config.h`，默认 `0`）：SDMMC 全部失败后，
    同一组引脚以 SPI 模式（CS 借用 GPIO34）再探测一次。探测成功说明卡本身正常、问题在 SDMMC 数据线
    或时序；连 SPI 也失败则更像是供电/接触/接线问题。
- **128×160 小屏降级**：待机时钟使用 Montserrat 24；行情仅 2 行并隐藏涨跌幅列（价格仍按涨跌着色）；
  天气隐藏湿度；二维码缩至 112×112 并裁切 URL；微信气泡隐藏头像；底部提示文案缩短。
- **无设备端 AEC**：单麦、无参考声道，回声消除依赖服务端（或在安静环境使用）。
- **无板载可控 LED**：`self.led.*` 工具仍存在，但本板没有可控制的 LED。
- **音乐与股票**依赖外部自建服务（`MUSIC_API_URL` / `MUSIC_API_SECRET`），默认地址可用性不保证；
  可在管理页或 NVS 中覆盖。

## 目录结构

```text
.
├── CMakeLists.txt
├── README.md
├── partitions/v2/16m.csv          # 16 MB 双 OTA + 8 MB assets
├── sdkconfig.defaults             # 通用默认配置
├── sdkconfig.defaults.esp32s3     # ESP32-S3 默认配置
├── main/
│   ├── boards/
│   │   ├── common/                # 板级公共框架（WiFi/按钮/显示/音频等）
│   │   └── esp32s3-lcd-ui/        # 唯一板型：引脚、板级初始化、板级 sdkconfig
│   ├── audio/                     # 编解码、AFE、唤醒词、重采样
│   ├── display/  led/  ui/        # LCD/LVGL、LED、页面
│   ├── music/  market/            # 在线音乐、股票
│   ├── web/                       # 80 端口管理页与资源/OTA 服务
│   ├── protocols/                 # WebSocket / MQTT-UDP
│   ├── mcp_server.*               # 设备端 MCP 工具
│   ├── application.*              # 主事件循环与业务状态
│   ├── Kconfig.projbuild          # 仅保留本板板型与通用功能项
│   └── CMakeLists.txt             # 单板型源文件与依赖
├── scripts/
│   ├── build.py                   # 唯一构建入口
│   ├── build_default_assets.py    # assets 生成
│   ├── gen_lang.py                # 语言头生成
│   └── tests/                     # 主机侧单板型测试
└── .github/workflows/build.yml    # host tests + 单板型构建
```

## 来源与许可证

本工程由 **xiaozhi-esp32-s3-lcd20** 工程移植而来，只保留 `esp32s3-lcd-ui` 板型；硬件引脚与音频方案
沿用 `esp32s3-lcd` 板，UI/功能（微信气泡、紧凑版式、管理页、音乐/股票等）来自 LCD20 工程。
上游基于 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)。

许可证：**MIT**，见 [LICENSE](LICENSE)。
