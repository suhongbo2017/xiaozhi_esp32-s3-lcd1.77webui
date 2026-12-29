# 管理页 HTTP API

设备管理页与接口都跑在 **80 端口**，无鉴权、无 HTTPS，只在局域网内使用。所有示例把设备 IP
写成 `192.168.1.100`，复制执行前替换成你的设备 IP。

```text
http://192.168.1.100/
```

- 静态页面：`GET /`、`GET /style.css`、`GET /app.js`（由 `main/web/ui/` 内嵌）。
- API 响应除 `/api/log`（纯文本）和 `/api/image`（JPEG）外都是 JSON。
- `/api/settings` 失败时返回 400/413/500 JSON（含 `error` 代码和 `message`），其它接口多数错误只
  通过 JSON `ok:false` 表达；`/api/image` 图片校验失败返回 400，读取不到图片返回 404/500。
- 请求体上限：`/api/settings` 为 4095 字节（超长返回 413 `body_too_large`），`/api/gpio` 只读
  1023 字节，`/api/assets` 只读 511 字节。
- 示例是单行 curl，bash 与 Windows `cmd.exe` 通用。Windows PowerShell 5.1 的 `curl` 可能是
  `Invoke-WebRequest` 别名，请改用 `curl.exe`。

接口一览：

| 方法 | 路径 | 用途 |
| --- | --- | --- |
| GET | `/api/status` | 设备状态与当前设置 |
| POST | `/api/settings` | 修改显示/声音/待机/音乐服务等设置 |
| POST | `/api/assets` | 下载字体/表情资源包，重启后写入 |
| POST | `/api/reboot` | 重启设备 |
| POST | `/api/chat_test` | 往聊天页插入固定演示消息（**忽略请求体**） |
| GET | `/api/mcp_tools` | 当前注册的 MCP 工具名 |
| GET | `/api/log?n=` | 最近日志（纯文本） |
| POST | `/api/qr?seconds=` | 在设备屏幕显示管理页二维码 |
| GET / POST | `/api/gpio` | 查询/控制自定义 GPIO 开关，或保存配置 |
| GET / POST | `/api/image` | 读取/上传/清除开机图与背景图 |
| POST | `/api/led/clear` | 在指定引脚发一帧 WS2812 全 0（诊断） |

---

## GET /api/status

用途：返回板型、固件版本、MAC、主题、音量、唤醒词、待机页等状态。管理页每 30 秒轮询一次。

请求：

```sh
curl http://192.168.1.100/api/status
```

响应示例：

```json
{
  "board": "esp32s3-lcd-ui",
  "version": "esp32s3-lcd-ui/2.4.3",
  "mac": "AA:BB:CC:DD:EE:FF",
  "theme": "dark",
  "brightness": 80,
  "volume": 70,
  "duck": 60,
  "api": "http://47.116.199.150:2233",
  "led_supported": false,
  "last_reset": "power_on",
  "wake_enabled": 1,
  "wake_threshold": 20,
  "wake_pinyin": "ni hao xiao zhi",
  "wake_display": "你好小智",
  "wake_registration_state": "registered",
  "wake_registration_error": 0,
  "wake_registration_error_name": "ESP_OK",
  "wake_registered_command": "ni hao xiao zhi",
  "wake_words": "",
  "standby": 1,
  "standby_city": "上海",
  "standby_symbols": "usIXIC,usINX,sh000001"
}
```

字段来源：`main/web/admin_server.cc` 的 `BuildStatusJson()`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `board` | string | `BOARD_NAME`，本板为 `esp32s3-lcd-ui` |
| `version` | string | `BOARD_NAME/应用版本`，版本来自 `CMakeLists.txt` 的 `PROJECT_VER`（2.4.3） |
| `mac` | string | 设备 MAC |
| `theme` | string | `dark` / `light` |
| `brightness` | number | 默认 80；本板无背光控制，固定 80 |
| `volume` | number | 当前输出音量 |
| `duck` | number | 音乐播放时压低到的百分比，默认 60 |
| `api` | string | 音乐/股票服务地址 |
| `led_supported` | bool | 固定 `false`（本板无板载可控 LED） |
| `last_reset` | string | `esp_reset_reason()`：`unknown`/`power_on`/`ext`/`sw`/`panic`/`int_wdt`/`task_wdt`/`wdt`/`deepsleep`/`brownout`/`sdio` |
| `wake_enabled` | number | `1` 开启唤醒词检测，`0` 关闭 |
| `wake_threshold` | number | 当前生效阈值 ×100 的整数。MultiNet 默认 20，范围 `[5,99]`（管理页滑块 10–99）；WakeNet `[40,99]` |
| `wake_pinyin` | string | 生效中的 MultiNet 拼音词条（NVS `wake/pinyin` 优先，空则回退 `CONFIG_CUSTOM_WAKE_WORD`） |
| `wake_display` | string | 生效中的中文显示名（NVS `wake/display` 优先，空则回退 `CONFIG_CUSTOM_WAKE_WORD_DISPLAY`） |
| `wake_registration_state` | string | MultiNet 注册结果：`registered` / `failed` / `uninitialized` |
| `wake_registration_error` | number | 最近一次注册失败的 `esp_err_t`（成功/未注册为 0） |
| `wake_registration_error_name` | string | 上述错误码名称（`esp_err_to_name`） |
| `wake_registered_command` | string | 已注册的唤醒词条（WakeNet 为内置词列表） |
| `wake_words` | string | 引擎内置唤醒词列表，多个用 ` / ` 分隔（MultiNet 下通常为空） |
| `standby` | number | `1` 启用待机页 |
| `standby_city` | string | 待机页城市 |
| `standby_symbols` | string | 指数/个股代码，逗号分隔 |

注意：当前 `BuildStatusJson()` **不返回 `chat_style`**。管理页重新加载时按默认值 `0`
（微信浅色）显示样式选中态，实际样式仍保存在 NVS `ui/chat_style` 并由设备屏幕使用。

错误返回：无。显示或 codec 不存在时使用默认值（`theme=dark`、`brightness=80`、`volume=70`）。

---

## POST /api/settings

用途：修改主题、音量、音乐服务地址、唤醒词、待机页、聊天样式等。字段可选，只处理请求里出现且
类型正确的字段。

请求示例：

```sh
curl -X POST http://192.168.1.100/api/settings -H "Content-Type: application/json" -d "{\"theme\":\"light\",\"volume\":40,\"duck\":50,\"wake_enabled\":1,\"wake_threshold\":60,\"standby\":1,\"standby_city\":\"上海\",\"standby_symbols\":\"usIXIC,usINX\"}"
```

请求字段：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `theme` | string | `dark` / `light`；主题不存在则忽略 |
| `brightness` | number | 设置背光亮度；本板 `GetBacklight()` 为 `nullptr`，**不生效** |
| `volume` | number | 输出音量，写入 NVS `audio/output_volume` |
| `duck` | number | 音乐压低百分比，写入 NVS `music/duck_volume_percent` |
| `api` | string | 音乐/股票服务地址，长度必须 >7；写入后 `MusicApiClient::Reload()` |
| `wake_enabled` | number | `0` 关闭，非 0 开启；立即生效 |
| `wake_pinyin` | string | MultiNet 拼音词条，`^[a-z]+( [a-z]+)*$`，最长 3999 字节 |
| `wake_display` | string | 唤醒后发给服务器的显示名，合法 UTF-8，1–32 字节 |
| `wake_threshold` | number | 整数百分比 1–99；MultiNet 夹取到 `[5,99]`，WakeNet 夹取到 `[40,99]`（管理页滑块 10–99）。单独发送时立即应用并写 NVS |
| 三者同时发送 | — | `wake_pinyin` + `wake_display` + `wake_threshold` 为“全量唤醒词配置”：全部校验通过后一次写入 NVS `wake/{pinyin,display,threshold}`，返回 `{"ok":true,"reboot":true,...}`，约 0.5 秒后重启；任一字段非法返回 400，不写 NVS、不重启 |
| `standby` | number | `0` 关闭，非 0 开启待机页 |
| `standby_city` | string | 非空才更新 |
| `standby_symbols` | string | 非空才更新，逗号分隔 |
| `chat_style` | number | `0` 微信浅色、`1` 微信深色、`2` iMessage、`3` 极简；超出范围按 0 |

响应示例：

```json
{"ok":true}
```

错误返回示例：

```json
{"ok":false,"error":"invalid_wake_pinyin","message":"wake_pinyin must match ^[a-z]+( [a-z]+)*$: ..."}
{"ok":false,"error":"invalid_wake_display","message":"wake_display must be valid UTF-8 ..."}
{"ok":false,"error":"invalid_wake_threshold","message":"wake_threshold must be an integer percent in [1,99], got 0"}
{"ok":false,"error":"nvs_write_failed","message":"failed to write namespace 'wake': ESP_OK"}
{"ok":false,"error":"body_too_large","message":"settings body exceeds 4095 bytes"}
{"ok":false,"error":"bad_json","message":"request body is not valid JSON"}
```

常见错误码：`empty_body`、`bad_json`、`bad_request`、`body_too_large`、`invalid_wake_pinyin`、
`invalid_wake_display`、`invalid_wake_threshold`、`nvs_write_failed`。

说明：

- 所有字段都合法时即使没有任何字段被应用也返回 `{"ok":true}`。
- 未列出的字段被忽略。
- `api` 需要包含协议，实际使用 `http://host:port` 形式。
- 改唤醒词拼音/显示名需要重启生效；保存后重启由固件独立任务执行（约 500 ms），管理页约 9 秒后重新加载。
- 唤醒词阈值按当前引擎夹取，日志输出 `wake threshold requested ... applied ... (engine=..., clamp=[...])`。

---

## POST /api/assets

用途：从 URL 下载字体/表情资源包（`assets.bin`），先暂存到 `ota_1` 分区，返回成功后设备自动重启；
启动早期由 `AssetOta::ApplyIfPending()` 写入 assets 分区。

请求示例：

```sh
curl -X POST http://192.168.1.100/api/assets -H "Content-Type: application/json" -d "{\"url\":\"http://47.116.199.150:2233/assets/a20_e64.bin\"}"
```

请求字段：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `url` | string | 资源包 URL，长度必须 ≥10；必须能通过 HTTP 下载 |

成功响应：

```json
{"ok":true,"reboot":true}
```

错误返回：

```json
{"ok":false,"error":"empty"}
```

```json
{"ok":false,"error":"bad json"}
```

```json
{"ok":false,"error":"bad url"}
```

```json
{"ok":false,"error":"stage_failed"}
```

说明：

- 下载在响应前完成；`stage_failed` 包括网络失败、长度非法、头部/校验和不匹配、暂存分区写入失败。
- 成功响应发出约 300 ms 后 `esp_restart()`；重启后应用资源包，期间不要断电。
- 资源包不能超过 `ota_1`（约 4 MB）和 assets 分区（8 MB）容量；下载内容必须是固件约定的
  assets 格式（前 12 字节为文件数、校验和、数据长度）。
- 资源包写入只擦除 assets.bin 实际长度对应的扇区，保留 assets 分区尾部 1 MB 的用户图片区。

---

## POST /api/reboot

用途：立即重启设备。管理页“重启设备”按钮使用它。

请求：

```sh
curl -X POST http://192.168.1.100/api/reboot
```

响应示例：

```json
{"ok":true,"reboot":true}
```

说明：响应发出约 200 ms 后重启，连接会断开；约 8 秒后可重新访问。无错误返回。

---

## POST /api/chat_test

用途：往聊天页插入固定的 4 条演示消息，用来检查微信气泡/主题样式，不需要真实对话。

请求：

```sh
curl -X POST http://192.168.1.100/api/chat_test
```

**请求体被完全忽略**：传 `{"foo":"bar"}`、空 body 或不传 `Content-Type` 都执行同一套固定内容：

- `system`：`样式预览 · 微信风格气泡`
- `user`：`今天天气怎么样？帮我看看纳指涨了没有`
- `assistant`：`上海今天多云，12 度，湿度 54%。纳指 24089，涨 6.51%，标普 7237，涨 4.73%。`
- `user`：`好的谢谢`

成功响应：

```json
{"ok":true}
```

错误返回（没有显示设备时）：

```json
{"ok":false,"error":"no display"}
```

---

## GET /api/mcp_tools

用途：列出当前已注册给大模型的 MCP 工具名，管理页“MCP 工具”按钮使用它。

请求：

```sh
curl http://192.168.1.100/api/mcp_tools
```

响应示例（结构固定为 `tools` 字符串数组 + `count`，名字数量随配置变化）：

```json
{
  "tools": [
    "self.get_device_status",
    "self.audio_speaker.set_volume",
    "self.screen.set_theme",
    "self.gpio.list",
    "self.gpio.set",
    "self.gpio.timer.list",
    "self.gpio.timer.cancel",
    "self.gpio.sw1_on",
    "self.gpio.sw1_off",
    "self.gpio.sw1_state"
  ],
  "count": 10
}
```

说明：

- `count` 等于 `tools` 数组长度，不是固定值。
- 每配置 1 路 GPIO 开关，会额外注册 `self.gpio.swN_on/_off/_state` 3 个工具（`N` 从 1 开始）。
- 本板没有背光，因此 `self.screen.set_brightness` 不会注册；`self.led.*` 因 `SingleLed` 声明支持颜色
  仍会注册，但硬件没有可控 WS2812。
- 音乐/股票工具需要对应模块初始化成功；否则不会出现在数组里。
- 错误返回：无。

---

## GET /api/log?n=

用途：读取最近日志（8 KB 环形缓冲，来自 `esp_log_set_vprintf` 钩子）。USB 串口失效时用它抓日志。

请求：

```sh
curl "http://192.168.1.100/api/log?n=200"
```

响应示例（纯文本，按输出顺序，非 JSON）：

```text
I (1234) Esp32S3LcdUiBoard: ES8311 found at 7-bit 0x18 (driver 8-bit addr 0x30)
I (1456) Esp32S3LcdUiBoard: SD mount attempt: 4-bit @ 20000 kHz
W (1789) Esp32S3LcdUiBoard: SD mount failed [4-bit @ 20000 kHz]: ESP_ERR_TIMEOUT (0x107)
I (1900) AdminServer: admin web: http://<device-ip>/ (port 80)
```

参数：

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `n` | 120 | 最近 n 行；`n<=0` 或 `n>500` 时按 120 处理 |

说明：

- 返回 `text/plain; charset=utf-8`，带 `Cache-Control: no-store`。
- 日志缓冲只有 8 KB，单行超过 8 KB 只保留尾部；重启后清空。
- 无错误 JSON；缓冲未初始化时返回空文本。

---

## POST /api/qr?seconds=

用途：把 `http://<设备IP>/` 生成二维码显示到设备屏幕。BOOT 双击也能触发同样页面。

请求：

```sh
curl -X POST "http://192.168.1.100/api/qr?seconds=120"
```

参数：

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `seconds` | 60 | 自动隐藏秒数；`<=0` 表示不自动隐藏，需再次双击 BOOT 或刷新页面隐藏 |

成功响应：

```json
{"ok":true}
```

失败响应：

```json
{"ok":false,"error":"no_ip"}
```

说明：

- 设备尚未拿到 IP 时失败；`Show()` 的其它失败（无显示、PSRAM 分配失败）也统一返回 `no_ip`。
- 二维码内容为 `http://<ip>/`，128×160 紧凑版码图 96×96，URL 用 12px 字体折两行。
- 页面显示期间底部倒计时行仍会更新（如果存在 GPIO 定时）。

---

## GET /api/gpio

用途：查询自定义 GPIO 开关配置、实时状态、剩余定时，以及引脚占用/可选列表。

请求：

```sh
curl http://192.168.1.100/api/gpio
```

响应示例（配置了 1 路“台灯”，30 秒后有定时）：

```json
{
  "devices": [
    {
      "name": "台灯",
      "gpio": 12,
      "active_high": true,
      "initial_on": false,
      "on": false,
      "timer_seconds_left": 30
    }
  ],
  "reserved": [0, 1, 2, 8, 5, 3, 4, 7, 6, 18, 17, 15, 16, 21, 36, 35, 37, 38, 33, 34],
  "used": [
    {"gpio": 0, "reason": "启动键(BOOT)"},
    {"gpio": 12, "reason": "台灯（已配置）"},
    {"gpio": 19, "reason": "USB D-"},
    {"gpio": 26, "reason": "闪存"}
  ],
  "available": [9, 10, 11, 13, 14, 39, 40, 41, 42, 45, 47, 48]
}
```

字段：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `devices[].name` | string | 开关名称 |
| `devices[].gpio` | number | GPIO 号 |
| `devices[].active_high` | bool | `true` 高电平点亮，`false` 低电平点亮 |
| `devices[].initial_on` | bool | 上电/保存配置后的初始状态 |
| `devices[].on` | bool | 当前状态 |
| `devices[].timer_seconds_left` | number | 该开关剩余定时秒数；无定时为 `0` |
| `reserved` | number[] | 板级声明占用的引脚（未排序） |
| `used[].gpio` / `used[].reason` | number / string | 固定危险脚 + 板载占用 + 已配置开关，按 GPIO 升序 |
| `available` | number[] | 当前还能选的引脚，升序 |

> `devices` 示例只列 1 路；`used`/`available` 只截取部分条目说明结构。真机返回完整数组。

说明：

- 最多 **4 路**开关；名称不能为空/重复；GPIO 范围 0–48，且不能是板载/闪存/USB/UART 保留脚。
- GPIO 配置保存在 NVS 命名空间 `gpio`、键 `config`，重启保留。
- 保存配置会先取消所有挂起定时，并把旧配置引脚复位为输入。

---

## POST /api/gpio

用途：即时/定时控制某个开关，或保存整份开关配置。语义与 MCP `self.gpio.set` 一致。

### 即时控制

请求：

```sh
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\"}"
```

响应示例：

```json
{"ok":true,"need_confirm":false,"message":"台灯 已关闭（GPIO12，高电平）"}
```

### 定时控制

请求：

```sh
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30}"
```

成功响应：

```json
{"ok":true,"need_confirm":false,"message":"已安排：30 秒后关闭「台灯」"}
```

`delay_seconds` 支持 JSON 数字或字符串：`30`、`"30"`、`"30s"`、`"30秒"`。允许范围 **0–86400**
（24 小时）；`0`/缺省表示立即执行。

### 已有定时且未确认

同一开关已有未到期定时、请求未带 `confirm=true` 时，**不会覆盖旧定时**，返回：

```json
{"ok":false,"need_confirm":true,"message":"「台灯」已有定时：15 秒后关闭。要改成 30 秒后关闭吗？需要用户确认后才能替换；确认时重复本次 delay_seconds 并带 confirm=true 再调用。"}
```

用户明确同意后，用相同的 `name`/`state`/`delay_seconds` 加 `confirm=true` 重发：

```sh
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30,\"confirm\":true}"
```

替换成功：

```json
{"ok":true,"need_confirm":false,"message":"已替换：「台灯」原 15 秒后关闭 → 新 30 秒后关闭"}
```

`confirm` 必须是 JSON 布尔 `true`；字符串 `"true"` 会被当作 `false`。

### 控制字段

| 字段 | 类型 | 必填 | 说明 |
| --- | --- | --- | --- |
| `name` | string | 是 | 开关名称，也支持序号 `1`–`4`；名称匹配忽略空格/引号/大小写，唯一子串也可命中 |
| `state` | string | 是 | `on`/`off`/`toggle`；兼容 `1`/`0`/`true`/`false`/`开`/`关`/`打开`/`关闭`/`翻转` |
| `delay_seconds` | number 或 string | 否 | 0–86400 秒；缺省 0 表示立即执行 |
| `confirm` | bool | 否 | 默认 `false`；仅用于确认替换已有定时 |

### 保存配置

请求：

```sh
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"devices\":[{\"name\":\"台灯\",\"gpio\":12,\"active_high\":true,\"initial_on\":false}]}"
```

成功响应：

```json
{"ok":true}
```

失败响应：

```json
{"ok":false,"error":"GPIO0 是启动键(BOOT)，不能用"}
```

实际错误文案由校验决定，包括：

- `最多 4 路`
- `名称不能为空`
- `名称重复：<name>`
- `GPIO 范围 0~48：<name>`
- `GPIO<n> 是<占用原因>，不能用`
- `GPIO<n> 重复配置`

配置字段：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `devices[].name` | string | 名称，非空且不重复 |
| `devices[].gpio` | number | 0–48，不能是保留脚 |
| `devices[].active_high` | bool | 缺省 `true`；继电器低电平触发填 `false` |
| `devices[].initial_on` | bool | 缺省 `false`；保存后立即按此状态输出 |

### 错误返回

请求体为空：

```json
{"ok":false,"error":"empty"}
```

JSON 解析失败：

```json
{"ok":false,"error":"bad json"}
```

`delay_seconds` 类型非法（既不是数字也不是字符串）：

```json
{"ok":false,"need_confirm":false,"message":"delay_seconds 必须是整数秒或字符串"}
```

`delay_seconds` 越界或不是整数：

```json
{"ok":false,"need_confirm":false,"message":"delay_seconds 范围 0~86400（24 小时）"}
```

```json
{"ok":false,"need_confirm":false,"message":"delay_seconds 必须是整数秒，例如 30；0 表示立即执行"}
```

未知开关：

```json
{"ok":false,"need_confirm":false,"message":"没有这个开关：客厅灯，可用：台灯、风扇"}
```

未配置任何开关时：

```json
{"ok":false,"need_confirm":false,"message":"还没有配置任何 GPIO 开关"}
```

定时器已满：

```json
{"ok":false,"need_confirm":false,"message":"定时器已满（最多 8 个），请先用 self.gpio.timer.cancel 取消"}
```

> 注意：如果 JSON 里既没有字符串 `name`+`state`，也没有 `devices` 数组，当前实现会按
> **空配置保存**，即删除所有已配置开关并取消全部定时。调用方应始终带 `devices` 或
> `name`+`state`。

---

## GET /api/image

用途：读取已保存的开机图/待机背景图/聊天背景图的原始 JPEG。

请求：

```sh
curl -o boot.jpg "http://192.168.1.100/api/image?kind=boot"
```

参数：

| 参数 | 必填 | 说明 |
| --- | --- | --- |
| `kind` | 是 | `boot` 开机图、`bg` 待机背景图、`chat` 聊天背景图；其它值按 `boot` 处理 |

响应：

- 成功：`Content-Type: image/jpeg`，`Cache-Control: no-store`，body 为原始 JPEG。
- 该槽位没有图片：HTTP 404。
- PSRAM/内存分配失败或读取失败：HTTP 500。
- 缺少 `kind`：body `{"ok":false,"error":"no kind"}`（HTTP 200）。

---

## POST /api/image

用途：上传或清除开机图/待机背景图/聊天背景图。请求体是 **JPEG 原始字节**，不是 multipart。

### 上传

```sh
curl -X POST --data-binary "@boot.jpg" "http://192.168.1.100/api/image?kind=boot"
```

限制：

- 长度 64 字节 – 400 KB（`400 * 1024`）。
- 必须是 JPEG；固件回读 JPEG 头，宽或高超过 1024 会被拒绝。
- 浏览器端会先裁切/缩放到 240×320 再上传（管理页画布），设备再解码成 RGB565。
- `kind` 缺省返回 `{"ok":false,"error":"no kind"}`；未知值按 `boot` 处理。

成功响应：

```json
{"ok":true}
```

失败响应：

```json
{"ok":false,"error":"bad size"}
```

```json
{"ok":false,"error":"erase failed"}
```

```json
{"ok":false,"error":"image_too_large_or_invalid"}
```

- `bad size`：长度不在 64 B–400 KB。
- `erase failed`：`BeginWrite()` 无法擦除槽位。
- `image_too_large_or_invalid`：写入中断或 JPEG 尺寸/格式校验失败，HTTP 状态 **400**，槽位被清空。
- 内存不足：HTTP 500。

### 清除

```sh
curl -X POST "http://192.168.1.100/api/image?kind=boot&clear=1"
```

响应：

```json
{"ok":true,"cleared":true}
```

说明：

- 清除/上传待机背景图会触发 `StandbyService::ReloadBackground()`；清除/上传聊天背景图会触发
  `Display::ApplyChatStyle()`，无需重启。
- 开机图改动需要重启才能看到。

---

## POST /api/led/clear

用途：诊断用。在指定 GPIO 上临时创建一个 1 颗 WS2812 的 RMT 设备，发一帧全 0（熄灭），然后删除
设备并 `gpio_reset_pin()`。用于定位真正的 LED 数据脚。

请求：

```sh
curl -X POST "http://192.168.1.100/api/led/clear?pin=48"
```

参数：

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `pin` | 48 | 目标 GPIO 号 |

响应示例：

```json
{"ok":true,"pin":48}
```

说明：

- `ok` 表示 `led_strip_clear()` 是否成功；RMT 创建失败时为 `false`，但响应里没有单独的错误码。
- 串口会打印 `led clear probe: GPIO48 new=... clear=...`。
- 本板没有板载可控 WS2812；该接口只做诊断。对任意引脚发 RST 帧可能产生短暂电平脉冲，
  不要对正在使用的功能引脚调用。
