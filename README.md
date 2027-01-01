# 小智 ESP32-S3 LCD 1.77" WebUI 固件（`esp32s3-lcd-ui`）

面向 **ESP32-S3 + 1.77 寸 128×160 ST7735 LCD + ES8311 音频** 的独立单板型小智语音助手固件。
本仓库只支持 `esp32s3-lcd-ui` 一个板型，去掉了上游的多板型菜单与变体矩阵，开箱即可编译、烧录、使用。

> **English summary**: A single-board XiaoZhi voice-assistant firmware for ESP32-S3 with a
> 1.77" 128×160 ST7735 LCD and an ES8311 codec. Build with ESP-IDF v6.0.2 using
> `python scripts/build.py esp32s3-lcd-ui --name esp32s3-lcd-ui`. The web admin UI is served at
> `http://<device-ip>/` (port 80). Wake word: 你好小智.

## 文档导航

| 文档 | 内容 |
| --- | --- |
| [docs/PINOUT.md](docs/PINOUT.md) | 全部引脚、用途、板载占用与可用 GPIO |
| [docs/HTTP_API.md](docs/HTTP_API.md) | 管理页 HTTP API 的请求/响应/错误 |
| [docs/GPIO_TIMER.md](docs/GPIO_TIMER.md) | 自定义 GPIO 开关、MCP 工具、定时与屏幕倒计时 |
| [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) | ES8311、SD 卡、panic、管理页、OTA/分区排查 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 从仓库首个提交到当前版本的变更记录 |

## 项目简介

- **单板型**：只编译 `esp32s3-lcd-ui`，对应 `main/boards/esp32s3-lcd-ui/`。
- **硬件沿用**：引脚、音频方案沿用 `esp32s3-lcd` 板（ST7735 128×160 + ES8311 + NS4150B）。
- **UI/功能来源**：从 `XIAOZHI_ESP32-S3_LCD20` 工程移植微信气泡、紧凑版式、待机页、管理页、
  音乐/股票等功能；针对 128×160 小屏做了降级，不改写成本板的 ST7789 240×320 / NS4168 / PDM 麦方案。
- **上游**：基于 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)。
- **许可证**：MIT，见 [LICENSE](LICENSE)。

## 功能

- 语音对话：WebSocket / MQTT-UDP 双协议，AFE 唤醒 + VAD，麦克风上行、TTS 下行
- 语音唤醒词：ESP-SR MultiNet（`CONFIG_USE_CUSTOM_WAKE_WORD` + `mn7_cn`），默认 **你好小智**
  （`ni hao xiao zhi`，阈值 20%），管理页可改拼音词条/显示名/阈值并保存重启
- MCP 工具：设备状态、音量、屏幕主题、音乐、股票、GPIO 开关与定时等
- 自定义 GPIO 开关：管理页配置名称/引脚/触发电平/上电状态，支持语音与 HTTP 控制
- GPIO 定时：`delay_seconds` 秒后执行，支持查询/取消；覆盖已有定时必须确认
- 屏幕倒计时：聊天、待机、二维码、音乐页底部显示最近一条定时，到点通知 2 秒
- 音乐播放：在线音乐服务（搜索、歌词、OGG/Opus 流播放），播放时自动压低音量便于唤醒打断
- 股票行情：小屏自选行情页（128×160 下显示 2 行）
- AHT25 温湿度：I2C SDA=GPIO1 / SCL=GPIO2（地址 0x38），待机页天气行显示 `室温25.3°C 48%`；
  未接传感器时回退显示网络天气；MCP 工具 `self.sensor.get_temp_humi` 支持语音询问温湿度
- 屏幕 UI：待机页、二维码页、微信气泡聊天、紧凑版式（`CONFIG_LCD_UI_COMPACT`）
- Web 管理页：`http://<设备IP>/`（**80 端口**），可配置显示/图片/声音/GPIO/系统诊断
- 云端 OTA 固件升级已禁用（`CONFIG_DISABLE_APP_OTA`），固件升级只走 USB 本地烧录/网页烧录；
  `CONFIG_OTA_URL` 仍用于激活、MQTT/WebSocket 配置与校时；assets 资源包仍可由管理页在线更新
- BOOT 键交互：单击对话/打断音乐、双击显示或隐藏管理页二维码、长按停止音乐

## 硬件规格

| 项目 | 规格 |
| --- | --- |
| SoC | ESP32-S3（rev 0.2），双核 Xtensa LX7，240 MHz |
| Flash | 16 MB |
| PSRAM | 8 MB，**Quad（4 线）@ 80 MHz**（ESP-PSRAM64H；必须覆盖默认的 OCT 配置） |
| 屏幕 | 1.77 寸 ST7735S，128×160，SPI3，40 MHz，背光常亮（无 GPIO 控制） |
| 音频 | ES8311 codec，I2S 双工（24 kHz），I2C 7-bit 地址 **0x18**，PA 使能 GPIO8 |
| 功放 | NS4150B，SD/使能脚接 GPIO8 |
| 按键 | BOOT（GPIO0），无触摸、无板载可控 LED（仅电源指示灯） |
| SD 卡 | SDMMC 4-bit 引出，**当前固件不可用**（mount 返回 `0x107` 超时，详见已知问题） |
| 分区表 | `partitions/v2/16m.csv`（16 MB，双 OTA + 8 MB assets） |
| 供电 | 双 Type-C VBUS → SW1 → AMS1117-3.3；无电池座 |

## 引脚表

完整用途与备注见 [docs/PINOUT.md](docs/PINOUT.md)。下表逐项抄自
`main/boards/esp32s3-lcd-ui/config.h`：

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

- Quad PSRAM 占用 GPIO26–32；代码还把 GPIO26–37（封装内 flash/PSRAM）全部列为保留脚，
  因此自定义 GPIO 开关不能选 GPIO26–37。详见 [docs/PINOUT.md](docs/PINOUT.md)。
- ES8311 的 AD0 接地，7-bit I2C 地址为 `0x18`；`esp_codec_dev` 使用 8-bit 地址并在内部右移，
  因此驱动层传入 `0x30`。板级启动会先探测 `0x18`，再兼容探测 `0x30`；都探测不到时回退到
  `NoAudioCodecSimplex` 并打印警告，不会因 codec 缺失而反复重启。
- ES8311 双工要求输入/输出同采样率，本板统一 24 kHz；麦克风数据由 `AudioService` 重采样到
  16 kHz 上送。单麦、无参考声道，因此不启用设备端 AEC。
- 屏幕背光无 GPIO 控制；管理页的亮度滑块不会改变背光，`/api/status` 的 `brightness` 固定为 `80`。

## 供电说明

- 板上有两个 Type-C 接口，VBUS 汇流后经拨动开关 **SW1** 送入 **AMS1117-3.3** 稳压。
- 排针上的 **+5V** 与 **+3.3V** 与板上电源网络并联，可从排针取电，也可由此外接供电。
- **USB 与外接 5V 不可同时接入**：两路 5V 会直接顶在一起，可能倒灌 USB 口或损坏电源。
- **无电池座**，也没有电池充放电管理；断电即失电，NVS 配置保留，GPIO 定时不保留。

## 构建

### 环境要求

- **ESP-IDF v6.0.2**（CI 使用 `espressif/idf:v6.0.2` 镜像；`scripts/build.py` 的默认版本也是 6.0.2）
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

脚本会设置 `IDF_TARGET=esp32s3`、把板型选项写入 `sdkconfig`、执行 `idf.py build`，最后生成
`build/merged-binary.bin`。板型选项来自 `main/boards/esp32s3-lcd-ui/config.json` 的
`sdkconfig_append`（ST7735 128×160、紧凑 UI、微信气泡、PSRAM Quad 等）。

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

三个 defaults 文件的分工：

- `sdkconfig.defaults`：16 MB flash、`partitions/v2/16m.csv`、LVGL/编译选项
- `sdkconfig.defaults.esp32s3`：QIO flash、240 MHz、唤醒词模型等 S3 默认项
- `main/boards/esp32s3-lcd-ui/sdkconfig.defaults`：本板 PSRAM **Quad 模式**、ST7735 128×160、
  微信气泡 + 紧凑 UI、Montserrat 12/24 等

> 注意：默认 S3 配置是 **OCT PSRAM**，本板是 Quad。若漏掉板级 defaults，启动会因 PSRAM
> 初始化失败而反复重启。

### CI

`.github/workflows/build.yml` 在 push/PR 到 `main` 时跑两个 job：

1. **Host tests**：`python -m unittest discover -s scripts/tests -v`
2. **Build esp32s3-lcd-ui**：`python scripts/build.py esp32s3-lcd-ui --name esp32s3-lcd-ui`，
   上传 `build/merged-binary.bin`

## 烧录

USB 连接开发板，确认串口（Windows 例如 `COM5`，Linux 例如 `/dev/ttyACM0`）。

> 本仓库固件已禁用云端 OTA（`CONFIG_DISABLE_APP_OTA=y`，MCP `self.upgrade_firmware` 工具已移除），
> 升级只走下面的 USB 烧录或“网页烧录”章节的 ESP Web Tools 页面。
> 切换到 MultiNet 唤醒词后，`xiaozhi.bin` 与 `generated_assets.bin`（含 `mn7_cn` 模型）必须一起更新：
> 本地网页烧录 manifest 已同时包含两者；手工 esptool 烧录时不要只写 `0x20000`。

### 常规整机烧录

```sh
idf.py -p COM5 flash monitor
```

`idf.py flash` 会写入 bootloader、分区表、应用和**默认 assets 分区**。它不会主动擦除 NVS
（Wi-Fi、音量、主题、GPIO 配置保留），但会用构建产物覆盖 assets 里的字体/表情/语言资源；
自定义开机图/背景图存放在 assets 分区尾部 1 MB，也不会被默认 assets 的写入范围覆盖。

### 只更新 bootloader + 应用（保留 NVS/assets）

首次烧录仍需写分区表：

```sh
python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode qio --flash_size 16MB 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x20000 build/xiaozhi.bin
```

已经分过区的设备，日常升级只写 bootloader 和 app 即可，NVS 与 assets 都不动：

```sh
python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode qio --flash_size 16MB 0x0 build/bootloader/bootloader.bin 0x20000 build/xiaozhi.bin
```

> 不要写 `0x800000`（assets）和 `0x9000`（NVS），否则会覆盖资源包/自定义图片或 Wi-Fi/GPIO 配置。

### 合并固件

```sh
python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash 0x0 build/merged-binary.bin
```

合并固件从 `0x0` 连续写入 bootloader、分区表、应用及构建系统加入的 assets；适合新板首刷或整机恢复。
只想保留 NVS/assets 时，用上一节的逐分区写法。

### 整片备份与恢复

16 MB flash 的完整镜像大小是 `0x1000000`：

```sh
# 备份
python -m esptool -p COM5 -b 460800 read_flash 0 0x1000000 flash-backup-16mb.bin

# 恢复
python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash 0x0 flash-backup-16mb.bin
```

备份包含 bootloader、NVS、OTA 状态、应用与 assets，出问题时可整片回滚。

### 分区说明（`partitions/v2/16m.csv`）

| 分区 | 类型 | 偏移 | 大小 |
| --- | --- | --- | --- |
| nvs | data/nvs | 0x9000 | 16 KB |
| otadata | data/ota | 0xd000 | 8 KB |
| phy_init | data/phy | 0xf000 | 4 KB |
| ota_0 | app/ota_0 | **0x20000** | 0x3f0000（4 MB） |
| ota_1 | app/ota_1 | 0x410000 | 0x3f0000（4 MB） |
| assets | data/spiffs | **0x800000** | 8 MB |

云端 OTA 已禁用（`CONFIG_DISABLE_APP_OTA=y`），固件只通过 USB 网页烧录/esptool 本地更新；
`ota_1` 仅作 `AssetOta` 资源包暂存区。assets 分区存放字体、表情、音效与语言资源，可由管理页资源包更新。
assets 分区最后 1 MB 预留给用户开机图/待机背景图/聊天背景图，资源包热更新只擦除 assets.bin
实际占用的扇区，不会动这块用户区。

## 网页烧录（GitHub Pages + Web Serial）

静态安装页在 `webflasher/index.html`，由 `.github/workflows/build.yml` 在每次 push 到 `main`
构建后组装并部署到 GitHub Pages：

```text
https://suhongbo2017.github.io/xiaozhi_esp32-s3-lcd1.77webui/
```

- 首次使用需在仓库 **Settings → Pages → Build and deployment → Source** 选择 **GitHub Actions**。
- 页面基于 ESP Web Tools（Web Serial），通过 USB 串口在桌面版 Chrome/Edge 中直接烧录，
  不需要安装 ESP-IDF/esptool；不支持手机浏览器，也不能用 `file://` 直接打开。
- 写入 bootloader `0x0`、分区表 `0x8000`、otadata `0xd000`、app `0x20000`、默认资源
  `0x800000`；不写 NVS（`0x9000–0xcfff`），勾选不擦除即可保留 WiFi/设置/GPIO。
- 本地生成与预览：

```sh
python scripts/build_webflasher.py        # 输出到 dist/webflasher/
python -m http.server 4173 -d dist/webflasher
# 打开 http://localhost:4173
```

## 管理页

设备联网后，浏览器打开：

```text
http://<设备IP>/
```

- 端口固定 **80**（`config.server_port = 80`），不是 8080；不支持 HTTPS。
- 单击 BOOT 切换对话/打断音乐；**双击 BOOT** 在屏幕显示管理页二维码（默认 120 秒后自动隐藏），
  手机扫码即可打开。
- 管理页与设备使用同一 WiFi/局域网；跨网段、访客网络隔离、AP 隔离会导致打不开。
- 页面每 30 秒轮询 `/api/status`，保存设置后立即生效（部分设置需重启）。

各标签页：

| 标签 | 功能 |
| --- | --- |
| **屏幕** | 主题（深色/浅色）、屏幕亮度滑块（本板无背光控制，不生效）、聊天样式（微信浅色/微信深色/iMessage/极简）、待机页开关、城市、指数/个股代码、240×320 网页模拟预览 |
| **图片** | 开机图、待机背景图、聊天背景图（选择/裁切/上传/清除）；字体+表情资源包（a20_e64 / a16_e32 / a30_e64）在线应用并自动重启 |
| **声音** | 输出音量、音乐播放时压低到的百分比、唤醒词检测开关、唤醒词拼音词条/中文显示名/注册状态、灵敏度滑块（10–99，越小越易唤醒）与“保存并重启”；改词条后约 8 秒重启生效 |
| **控制** | “我的开关”列表（状态、触发电平、上电状态、剩余定时）、单路定时输入（1–86400 秒后翻转）、新增/删除开关、已占用引脚说明 |
| **系统** | 音乐服务地址、设备状态键值、诊断按钮（二维码显示到屏幕、预览聊天气泡、MCP 工具、最近日志）、重启设备 |

> “设备屏幕预览”是网页按设置模拟出的 240×320 画布，不是设备真实截图；真实屏幕是 128×160。

完整接口说明见 [docs/HTTP_API.md](docs/HTTP_API.md)。

## 语音

1. 首次上电进入 Wi-Fi 配网（默认热点配网，也支持 ESP-BluFi）。
2. 配网成功后说出唤醒词 **“你好小智”**，听到提示音后开始对话。
3. 单击 BOOT 可切换对话/打断音乐；双击 BOOT 显示/隐藏管理页二维码；长按 BOOT 停止音乐。

可用指令示例：

| 场景 | 说法示例 | 设备侧动作 |
| --- | --- | --- |
| 对话 | “你好小智，今天天气怎么样？” | 进入对话，调用服务端/工具 |
| 音量 | “把音量调到 40” | `self.audio_speaker.set_volume` |
| 主题 | “切换到浅色主题” | `self.screen.set_theme` |
| 开关 | “打开台灯” / “关掉打印机灯光” | `self.gpio.swN_on/off` 或 `self.gpio.set` |
| 定时 | “30 秒后关掉台灯” / “过一分钟打开风扇” / “十秒后关” | `self.gpio.set` + `delay_seconds` |
| 查询定时 | “还有哪些定时” / “台灯什么时候关” | `self.gpio.timer.list` |
| 取消定时 | “取消台灯的定时” / “别关了” | `self.gpio.timer.cancel` |
| 状态 | “台灯现在是什么状态” | `self.gpio.list` / `self.gpio.swN_state` |
| 音乐 | “放一首钢琴曲” / “下一首” / “暂停音乐” | `self.music.*` |
| 股票 | “纳指现在多少” / “查一下英伟达” | `self.stock.quote/search` |

自定义 GPIO 开关与定时的完整语义、确认话术、屏幕倒计时和日志见
[docs/GPIO_TIMER.md](docs/GPIO_TIMER.md)。

### 定时开关最小示例

```sh
# 30 秒后关闭台灯；若已有定时，返回 ok:false + need_confirm:true
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30}"

# 用户确认后带 confirm=true 才替换旧定时
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30,\"confirm\":true}"

# 查看开关状态与剩余定时
curl http://192.168.1.100/api/gpio
```

日志中应依次出现：

```text
[GPIO] timer scheduled device=台灯 state=off in=30s
[GPIO] timer fired device=台灯 state=off
```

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
  - 可选诊断开关 `SD_SPI_PROBE`（`main/boards/esp32s3-lcd-ui/config.h`，默认 `0`）：SDMMC 全部失败后，
    同一组引脚以 SPI 模式（CS 借用 GPIO34）再探测一次。探测成功说明卡本身正常、问题在 SDMMC 数据线
    或时序；连 SPI 也失败则更像是供电/接触/接线问题。该开关是编译期宏，修改后需重新构建烧录。
- **128×160 小屏降级**：待机时钟使用 Montserrat 24；行情仅 2 行并隐藏涨跌幅列（价格仍按涨跌着色）；
  天气隐藏湿度；二维码缩至 96×96，URL 用 12px 字体折两行；微信气泡隐藏头像；底部提示文案缩短。
- **聊天倒计时位置**：聊天页的定时倒计时是屏幕底部 overlay（12px），不进入聊天 flex 布局，
  顶部状态栏（网络/音量/电池）宽度和位置不变。
- **无设备端 AEC**：单麦、无参考声道，回声消除依赖服务端（或在安静环境使用）。
- **无板载可控 LED**：`self.led.*` 工具仍会注册（`SingleLed` 声明支持颜色），但本板没有可控制的
  WS2812，调用不会点亮任何灯；`/api/led/clear` 只用于诊断。
- **背光不可调**：`GetBacklight()` 返回 `nullptr`，屏幕背光常亮；管理页亮度和
  `self.screen.set_brightness` 在本板无效，`/api/status` 的 `brightness` 固定为 `80`。
- **`POST /api/chat_test` 忽略请求体**：它固定插入 4 条演示消息（system/user/assistant/user），
  只用于检查气泡样式，不能自定义文案。
- **管理页预览不是实机截图**：网页模拟画布为 240×320，实际屏幕 128×160。
- **音乐与股票**依赖外部自建服务（`MUSIC_API_URL` / `MUSIC_API_SECRET`），默认地址可用性不保证；
  可在管理页或 NVS 中覆盖。

## 故障排查

先确认设备已联网，再按下面顺序取信息：

1. **串口日志**：

   ```sh
   idf.py -p COM5 monitor
   ```

   关注启动阶段的 `ES8311 found at ...`、`SD mount attempt ...`、`SD card mounted ...`、
   `admin web: http://<device-ip>/ (port 80)`，以及 panic/abort backtrace。

2. **管理页打不开**：确认端口 80、设备 IP、手机/电脑与设备在同一 WiFi，且没有 AP 隔离；
   用 `curl http://192.168.1.100/api/status` 验证。仍不行时看串口是否有
   `failed to start admin server on port 80/32769`。

3. **取最近日志**（USB 串口失效时最有用）：

   ```sh
   curl "http://192.168.1.100/api/log?n=200"
   ```

   日志环形缓冲 8 KB，`n` 允许 1–500，超出范围按 120 处理。

4. **确认 MCP 工具是否注册**：

   ```sh
   curl http://192.168.1.100/api/mcp_tools
   ```

   返回 `tools` 数组和 `count`。看不到 `self.gpio.*` 说明 GPIO 工具未注册或配置未加载；
   看不到 `self.music.*` / `self.stock.*` 说明对应模块未初始化。

5. **GPIO 定时不生效**：`curl http://192.168.1.100/api/gpio` 看 `timer_seconds_left`；
   日志过滤 `[GPIO] timer`，确认出现 `scheduled` 而不是 `replace needs confirm`。

6. **复位原因**：`/api/status` 的 `last_reset` 取 `esp_reset_reason()`，常见值
   `power_on`、`panic`、`task_wdt`、`brownout`。

更多分场景排查（ES8311 地址/assert、SD 0x107、vfs_fat 二次 deinit panic、OTA/分区）见
[docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md)。

## 目录结构

```text
.
├── CMakeLists.txt                  # 项目版本 2.4.3
├── README.md
├── LICENSE
├── docs/
│   ├── PINOUT.md                   # 引脚表与占用说明
│   ├── HTTP_API.md                 # 管理页 HTTP API
│   ├── GPIO_TIMER.md               # GPIO 开关/定时/倒计时
│   ├── TROUBLESHOOTING.md          # 故障排查
│   └── CHANGELOG.md                # 变更记录
├── partitions/v2/16m.csv           # 16 MB 双 OTA + 8 MB assets
├── sdkconfig.defaults              # 通用默认配置
├── sdkconfig.defaults.esp32s3      # ESP32-S3 默认配置
├── main/
│   ├── boards/
│   │   ├── common/                 # 板级公共框架（WiFi/按钮/显示/音频等）
│   │   └── esp32s3-lcd-ui/         # 唯一板型：config.h、板级初始化、板级 defaults/config.json
│   ├── audio/                      # 编解码、AFE、唤醒词、重采样
│   ├── display/                    # LCD/LVGL；gpio_timer_countdown.* 为共享倒计时
│   ├── device/                     # gpio_control.* 自定义开关与定时
│   ├── ui/                         # 待机页、二维码页、用户图片
│   ├── music/  market/             # 在线音乐、股票
│   ├── web/                        # 80 端口管理页；ui/ 下为内嵌 HTML/CSS/JS
│   ├── protocols/                  # WebSocket / MQTT-UDP
│   ├── mcp_server.*                # 设备端 MCP 工具
│   ├── application.*               # 主事件循环与业务状态
│   ├── Kconfig.projbuild           # 仅保留本板板型与通用功能项
│   └── CMakeLists.txt              # 单板型源文件与依赖
├── scripts/
│   ├── build.py                    # 唯一构建入口
│   ├── build_default_assets.py     # assets 生成
│   ├── gen_lang.py                 # 语言头生成
│   └── tests/                      # 主机侧单板型测试
└── .github/workflows/build.yml     # Host tests + 单板型构建
```

## 改动来源

| 来源 | 内容 |
| --- | --- |
| `XIAOZHI_ESP32-S3_LCD20` | 微信气泡、紧凑版式、待机页、二维码页、管理页、音乐/股票、用户图片等 UI/功能 |
| `esp32s3-lcd` 板 | 引脚定义、ST7735 128×160、ES8311 + NS4150B + I2S 双工、SDMMC 引脚 |
| [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) | 上游语音助手框架 |

与 LCD20 的关键差异（本仓库以本板为准）：

- 屏幕是 **ST7735S 128×160**，不是 ST7789 240×320；所有页面按 128×160 紧凑版式适配。
- 音频是 **ES8311 + I2S 双工**，不是 NS4168 + PDM 麦；单麦、无参考声道，不启用设备端 AEC。
- **GPIO18 是屏幕 SPI CLK**，因此不移植 LCD20 的 LAMP_GPIO 灯执行器。
- 自定义 GPIO 开关用独立实现（`main/device/gpio_control.*`），支持定时、确认覆盖和屏幕倒计时。

## 许可证

MIT，见 [LICENSE](LICENSE)。
