# GPIO 开关与定时

本文覆盖四部分：管理页配置、MCP 工具、定时/覆盖确认语义、屏幕倒计时。实现主要在：

- `main/device/gpio_control.{h,cc}`：开关配置、引脚安全、定时器、MCP 工具
- `main/display/gpio_timer_countdown.{h,cc}`：倒计时标签注册表
- `main/display/lcd_display.cc`：1 秒轮询与聊天页底部 overlay
- `main/ui/standby_page.cc`、`main/ui/qr_page.cc`、`main/music/music_page.cc`：各页面倒计时行
- `main/web/admin_server.cc`：`GET/POST /api/gpio`
- `main/web/ui/admin_index.html`、`main/web/ui/app.js`：管理页“控制”标签

## 1. 管理页配置开关

进入管理页 **控制** 标签：

1. 在“新增开关”填写：
   - **名称**：例如 `台灯`、`打印机灯光`；不能为空，不能重复。
   - **GPIO**：下拉框只列当前可用引脚。
   - **触发电平**：`高电平点亮`（`active_high=true`）或 `低电平点亮`（`active_high=false`）。
     继电器模块多为低电平触发，选错会出现“说开反而关”。
   - **上电状态**：`关闭`（`initial_on=false`）或 `打开`（`initial_on=true`）。
2. 点“添加这一路”。管理页把整份列表 `POST /api/gpio`，字段为
   `{"devices":[{"name","gpio","active_high","initial_on"}]}`。
3. 列表里每一路可以：
   - 拨动开关：立即 `on`/`off`；
   - 输入 1–86400 秒后点“定时”：按 `toggle` 在到点后翻转；
   - 删除：从列表移除并保存。

规则与持久化：

- 最多 **4 路**开关（`kMaxDevices = 4`）。
- 配置保存在 NVS 命名空间 `gpio`、键 `config`，重启保留。
- **每次保存配置都会取消所有挂起定时**（日志 `timer canceled ... (config changed)`），并把新配置的
  引脚按 `initial_on` 重新输出；未配置的旧引脚复位为输入。
- 名称匹配支持：精确名称 → 忽略空格/引号/大小写后相同 → 唯一子串 → 序号 `1`–`4`。
- 引脚安全：固定禁止 GPIO0、19、20、26–37、43、44、46，以及板载声卡/屏幕/SD 使用的引脚；
  详见 [PINOUT.md](PINOUT.md)。GPIO22–25 在 ESP32-S3 上不存在。
- `active_high` 只决定“开”对应高电平还是低电平；`initial_on` 决定保存/上电后的初始状态。

## 2. MCP 工具

GPIO 工具在 `Application::Initialize()` 中注册：

```text
GpioControl::Initialize();
GpioControl::RegisterMcpTools();       // self.gpio.list / set / timer.*
GpioControl::RebuildPerDeviceTools();  // self.gpio.swN_on/_off/_state
```

### 工具一览

| 工具 | 参数 | 返回值（纯文本） |
| --- | --- | --- |
| `self.gpio.list` | 无 | 所有开关状态；有定时的标注剩余秒数 |
| `self.gpio.set` | `device`、`state`、`delay_seconds`（可选，默认 `"0"`）、`confirm`（可选，默认 `false`） | 执行结果/确认话术 |
| `self.gpio.timer.list` | 无 | 所有挂起定时：名称、目标状态、剩余秒数 |
| `self.gpio.timer.cancel` | `device` 或 `id`（二选一） | 取消结果 |
| `self.gpio.swN_on` | 无 | 立即打开第 N 路 |
| `self.gpio.swN_off` | 无 | 立即关闭第 N 路 |
| `self.gpio.swN_state` | 无 | 第 N 路当前状态 |

### `self.gpio.list`

无参数。返回示例：

```text
1) 台灯 [GPIO12] = 关（定时：28 秒后关）；2) 风扇 [GPIO9] = 开；
```

未配置任何开关：

```text
（未配置任何开关）
```

### `self.gpio.set`

参数：

| 参数 | 类型 | 必填 | 说明 |
| --- | --- | --- | --- |
| `device` | string | 是 | 开关名称或序号 `1`–`4` |
| `state` | string | 是 | `on` / `off` / `toggle`；兼容 `1`/`0`/`true`/`false`/`开`/`关`/`打开`/`关闭`/`翻转` |
| `delay_seconds` | string | 否 | 默认 `"0"`；接受 `"30"`、`"30s"`、`"30秒"`；范围 **0–86400**（24 小时） |
| `confirm` | bool | 否 | 默认 `false`；仅用于确认替换已有定时 |

语义：

- `delay_seconds` 缺省或 `0`：立即执行，返回当前实际状态。
- `delay_seconds > 0`：安排一次性 `esp_timer`，立即返回，不阻塞。
- 到点时按当时配置执行；`toggle` 翻转的是**到点时的当前状态**。
- 同名开关只保留一条定时；已有未到期定时且 `confirm=false` 时不会覆盖，返回确认话术（见第 3 节）。
- 定时器上限 **8 条**；每条执行/取消/替换后有 **1 秒**槽位冷却，避免复用槽位撞上已排队回调。

返回示例：

```text
台灯 已关闭（GPIO12，高电平）
```

```text
已安排：30 秒后关闭「台灯」
```

```text
已替换：「台灯」原 15 秒后关闭 → 新 30 秒后关闭
```

### `self.gpio.timer.list`

无参数。返回示例：

```text
「台灯」：28 秒后关闭（GPIO12）；
```

没有挂起定时：

```text
当前没有挂起的定时。
```

### `self.gpio.timer.cancel`

参数：`device` 或 `id`（都为空时返回“请提供开关名称”）。取消只撤掉定时，不改变开关当前状态，
不需要 `confirm`。

返回示例：

```text
已取消「台灯」的定时（原定 15 秒后关闭）
```

该开关没有定时：

```text
「台灯」没有挂起的定时
```

定时刚好到期、无法取消：

```text
「台灯」的定时刚好到期，已无法取消
```

未知开关：

```text
没有这个开关：客厅灯，可用：台灯、风扇
```

### 每路独立工具 `self.gpio.swN_*`

保存配置后按当前列表重建（先移除所有 `self.gpio.sw` 前缀工具，再注册）：

| 工具 | 返回示例 |
| --- | --- |
| `self.gpio.sw1_on` | `台灯 已打开（GPIO12，高电平）` |
| `self.gpio.sw1_off` | `台灯 已关闭（GPIO12，高电平）` |
| `self.gpio.sw1_state` | `台灯 现在是开着的。` |

`N` 是 1 基序号，对应管理页列表顺序。这些工具只做立即开关；定时仍走 `self.gpio.set`。

## 3. 覆盖已有定时必须确认

同一开关已有未到期定时时，`self.gpio.set` / `POST /api/gpio` 默认**不替换**旧定时，而是返回：

```text
「台灯」已有定时：15 秒后关闭。要改成 30 秒后关闭吗？需要用户确认后才能替换；确认时重复本次 delay_seconds 并带 confirm=true 再调用。
```

设备端日志：

```text
[GPIO] timer replace needs confirm device=台灯 (old 15 秒后关闭)
```

模型必须：

1. 把这句话**原样转述**给用户；
2. 等用户明确同意；
3. 用相同的 `device` / `state` / `delay_seconds`，再加 `confirm=true` 重发；
4. 只有这次才替换旧定时，并返回：

```text
已替换：「台灯」原 15 秒后关闭 → 新 30 秒后关闭
```

约束：

- 未得到用户确认时**禁止**自行传 `confirm=true`（工具描述里明确写了这一条）。
- `confirm` 只在“已有未到期定时”时起作用；没有旧定时时传不传都一样。
- `self.gpio.timer.cancel` 是显式取消，不需要确认。
- HTTP 语义完全相同：返回 `{"ok":false,"need_confirm":true,"message":"..."}`，确认后带
  `"confirm":true` 重发。见 [HTTP_API.md](HTTP_API.md#post-apigpio)。

## 4. 屏幕倒计时

### 位置

任一前台页面都在**底部一行**显示最近到期的一条定时：

| 页面 | 位置 | 字体/颜色 | 备注 |
| --- | --- | --- | --- |
| 聊天（微信气泡/普通） | 屏幕底部 `LV_ALIGN_BOTTOM_MID (0,0)`，宽度 `LV_HOR_RES-6` | 固定 `lv_font_montserrat_12`，主题文字色 | 挂在 `screen` 上，**不进入聊天 flex 布局**，不占聊天区高度；顶部状态栏（网络/音量/电池）宽度和位置不变 |
| 待机页 | `y = h - 22`（128×160 时 138），与底部提示同一行 | 主题文字字体，`kAccent`（0x00E5FF） | 有定时时隐藏“说‘你好小智’”提示，无定时恢复 |
| 二维码页（紧凑） | 屏幕底部 `LV_ALIGN_BOTTOM_MID (0,0)` | 主题文字字体，`0x1B2B3D` | 在 96×96 二维码和两行 URL 下方 |
| 音乐页 | 屏幕底部 `LV_ALIGN_BOTTOM_MID (0,0)` | 页面字体，`kAccent` | 不压进度条/时间 |

实现：`GpioTimerCountdown` 注册表 + `LcdDisplay` 的 1 秒 `esp_timer`。没有定时、没有到点事件且所有
标签都隐藏时，轮询直接返回，不取 LVGL 显示锁。标签只创建一次，每秒改文本，不重建对象。

### 格式

```text
<名称> <秒>s +N
```

- `+N`：还有 N 条其它挂起定时（`pending.size()-1`），只在字体能显示 `+`/数字时保留。
- 示例：`台灯 30s +1`。
- 中文字体缺字形时逐级回退：
  1. `<名称> <秒>s +N`
  2. `GPIO<编号> <秒>s +N`
  3. `<名称> <秒>s`
  4. `GPIO<编号> <秒>s`
  5. 都缺字：隐藏该行，恢复被占用的提示行。

例如字体没有“台灯”两个字，会显示：

```text
GPIO12 25s
```

而不是乱码或方框。倒计时按剩余秒数升序，只显示最先到期的一条。

### 到点通知

- 待机、二维码、音乐页：在各自倒计时行上短暂显示 **2 秒**通知，不额外弹窗。
- 聊天页：继续使用 `ShowNotification`，同样 2 秒。
- 文案：`<名称> 已打开` / `<名称> 已关闭`；缺字时回退 `GPIO<n> ON` / `GPIO<n> OFF`；
  仍缺字则不显示。
- 到点后该定时从列表移除，倒计时行显示下一条；没有下一条则隐藏。

### 线程与生命周期

- 倒计时行随页面创建注册、页面销毁前注销；聊天页的标签随 `LcdDisplay` 析构删除。
- 主题切换会重置标签字体/颜色，下一轮按新字体重新判断缺字。
- 定时到点事件队列最多保留 16 条；显示层每秒取走一次。

## 5. 日志

过滤：

```sh
curl "http://192.168.1.100/api/log?n=300"
```

| 日志 | 含义 |
| --- | --- |
| `[GPIO] timer scheduled device=台灯 state=off in=30s` | 新定时已挂起 |
| `[GPIO] timer scheduled device=台灯 state=off in=30s (replaced)` | 确认后替换旧定时并挂起 |
| `[GPIO] timer canceled device=台灯 (replaced)` | 替换时停掉旧定时 |
| `[GPIO] old timer already fired device=台灯 (replaced)` | 替换时旧定时刚好已触发 |
| `[GPIO] timer canceled device=台灯 (was 15 秒后关闭)` | 手动取消 |
| `[GPIO] timer canceled device=台灯 (config changed)` | 保存 GPIO 配置导致取消 |
| `[GPIO] timer fired device=台灯 state=off` | 到点触发 |
| `[GPIO] timer applied device=台灯: 台灯 已关闭（GPIO12，高电平）` | 触发后实际切换成功 |
| `[GPIO] timer apply failed device=台灯: ...` | 触发时开关已不存在/切换失败 |
| `[GPIO] timer dropped device=台灯 (switch removed or pin changed)` | 回调发现配置已变，丢弃 |
| `[GPIO] timer replace needs confirm device=台灯 (old 15 秒后关闭)` | 覆盖被确认门槛拦下 |
| `[GPIO] timer start failed device=台灯: ...` | `esp_timer_start_once` 失败 |
| `[GPIO] esp_timer_create failed: ...` | 定时器句柄创建失败 |

立即执行的开关不打印单独 `[GPIO]` 行，而是打印与返回话术相同的内容，例如
`台灯 已关闭（GPIO12，高电平）`。

## 6. 上限与生命周期

| 项目 | 上限/行为 |
| --- | --- |
| 开关数量 | 4 路（NVS 配置） |
| 挂起定时 | 8 条 |
| 每个开关的定时 | 1 条（新定时需确认替换） |
| `delay_seconds` | 0–86400 秒；0 表示立即 |
| 槽位冷却 | 取消/触发/替换后 1 秒内不可复用 |
| 重启 | **定时全部丢失**；开关配置、名称、引脚、触发电平、初始状态保留在 NVS |
| 保存配置 | 取消全部定时，按 `initial_on` 重新初始化引脚 |
| 时钟 | 使用 `esp_timer` 单调时间，不受系统时间/NTP 调整影响 |
| 并发 | 定时安排/取消用互斥锁串行化；触发回调不在持锁状态切引脚 |

注意：8 是定时槽位总数（`kMaxTimers`），不是开关数量；同一开关只保留一条定时。取消/触发/替换后
槽位有 1 秒冷却，期间不能被新定时复用。

## 7. HTTP 对照

管理页和语音共用同一实现：

```sh
# 立即关
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\"}"

# 30 秒后关
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30}"

# 用户确认后替换
curl -X POST http://192.168.1.100/api/gpio -H "Content-Type: application/json" -d "{\"name\":\"台灯\",\"state\":\"off\",\"delay_seconds\":30,\"confirm\":true}"

# 查询状态与 timer_seconds_left
curl http://192.168.1.100/api/gpio
```

完整字段、错误返回与其他接口见 [HTTP_API.md](HTTP_API.md)。

## 8. 边界与已知行为

- **空配置保存会删除全部开关**：`POST /api/gpio` 既没有 `name`+`state` 也没有 `devices` 时，
  当前实现按空数组保存。调用方必须带 `devices` 或 `name`+`state`。
- **确认字符串不算确认**：HTTP 的 `confirm` 只认 JSON 布尔 `true`；`"true"` 会被忽略。
- **MCP 的 `delay_seconds` 是字符串属性**：传数字也能被解析（工具层会把值转成文本），但推荐
  `"30"`；HTTP 同时接受数字和字符串。
- **定时不持久化**：重启后不会恢复；如果需要“每天几点开灯”，应在服务端/自动化侧重新下发。
- **删除/改引脚会让旧回调丢弃**：触发时校验名称和 GPIO，不一致只打印 `timer dropped`。
- **保存配置会重置输出**：所有开关回到 `initial_on`，不是保存前的实时状态。
- **低电平触发**：`active_high=false` 时，“开”输出低电平；接线前确认继电器/模块电平。
