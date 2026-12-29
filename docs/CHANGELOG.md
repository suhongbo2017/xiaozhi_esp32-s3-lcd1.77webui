# 变更记录

本记录按 `git log` 的真实提交整理，覆盖仓库首个提交 `130933b` 到当前固件提交 `2.4.3`。
`2.4.2` 之前的文档补全不单列提交。唤醒词移植的完整节点与真机验证记录见
[`docs/WAKEWORD_PORT.md`](WAKEWORD_PORT.md)。

## 2026-12-29

### Added

- `12d43be` **MultiNet 自定义唤醒词**：板级构建切到 `CONFIG_USE_CUSTOM_WAKE_WORD=y` +
  `CONFIG_SR_MN_CN_MULTINET7_QUANT=y`（默认 `ni hao xiao zhi` / `你好小智` / 20%）；新增
  `wake_threshold.h` 按引擎夹取阈值（MultiNet `[0.05,0.99]`）；`custom_wake_word` 从 NVS
  `wake/{pinyin,display,threshold}` 读取词条并记录注册状态；`AfeAudioEngine` 支持 MultiNet
  运行时阈值下发；`Application` 暴露引擎类型与注册结果；版本升至 `2.4.3`。
- `b7c598b` **管理页唤醒词配置**：`/api/status` 返回 `wake_pinyin`/`wake_display`/
  `wake_registration_*`；`/api/settings` 全量校验拼音/显示名/阈值后写 NVS 并延迟重启，
  请求体上限 4095 字节（413）；页面声音卡片新增拼音/显示名/注册状态/滑块 10–99/保存并重启。
- `9c921c4` **待机页唤醒状态**：128×160 紧凑底栏显示当前唤醒词或注册失败原因，每秒轮询、
  变化时才刷新 LVGL。

### Changed

- `12d43be` **禁用云端固件升级**：新增 `CONFIG_DISABLE_APP_OTA`（板级默认开启），`Ota::CheckVersion`
  仍解析激活/MQTT/WebSocket/时间配置但强制 `has_new_version_=false`，`Ota::Upgrade` 直接拒绝；
  移除 MCP `self.upgrade_firmware` 工具与开机自动升级调用。固件升级只保留本地 USB / 网页烧录，
  `CONFIG_OTA_URL` 保留用于激活与配置。
- `12d43be` 构建与测试：`sdkconfig.defaults.esp32s3`、板级 `sdkconfig.defaults` 同步默认开关；
  更新主机测试断言默认配置为 MultiNet/OTA off。
- 文档：`docs/HTTP_API.md` 更新状态字段、设置字段、错误码与请求体限制；`README.md`
  更新唤醒词、管理页与本地烧录说明；新增 `docs/WAKEWORD_PORT.md` 记录开发节点与真机验证。

### Verified

- 主机测试 19 项通过，2 项主机 C++ 测试因本机无 C++ 编译器 skipped；固件构建成功
  （`xiaozhi.bin` 3,176,832 B，`generated_assets.bin` 3,605,230 B，`merged-binary.bin` 11,993,838 B）。
- COM7 真机仅刷 `0x20000` 与 `0x800000`：启动加载 `mn7_cn`，`detector: MultiNet`，默认词条注册成功；
  非法输入全部 400 且不重启；阈值 1 被夹到 5；改词 `xiao tu dou / 小土豆 / 25` 重启后从 NVS 加载并注册，
  恢复默认词条再次验证通过。
- 限制：真实人声唤醒与 128×160 待机页目视未自动化验证，见 `WAKEWORD_PORT.md`。

## 2026-12-14

### Added

- `9f571d2` **GPIO 定时开关（MCP）**：`self.gpio.set` 新增 `delay_seconds`，一次 `esp_timer` 到点执行；
  新增 `self.gpio.timer.list` / `self.gpio.timer.cancel`；`self.gpio.list` 显示剩余定时。
- `415fb91` **覆盖定时需确认**：已有未到期定时且 `confirm=false` 时保留旧定时并返回确认话术；
  `confirm=true` 才替换，返回“原 … → 新 …”。
- `2da4538` **HTTP 定时接口**：`POST /api/gpio` 支持 `delay_seconds`/`confirm`，返回
  `ok`/`need_confirm`/`message`；`GET /api/gpio` 增加 `devices[].timer_seconds_left`；管理页增加
  秒数输入和确认重试。
- `9fceb87` **状态栏倒计时**：`GpioControl` 暴露挂起定时与到点事件，`LcdDisplay` 每秒轮询，
  在右上状态区显示最近一条定时。
- `3c097c6` **共享倒计时行**：新增 `GpioTimerCountdown` 注册表，待机/二维码/音乐页各自注册一行；
  待机页复用底部提示行，二维码页和音乐页使用独立底部行；紧凑版 QR URL 换行、码图缩小。
- `8ad9ca4` **到点通知**：待机/二维码/音乐页在倒计时行短暂显示“已打开/已关闭”通知 2 秒；聊天页保留
  `ShowNotification`。

### Fixed

- `5e1026d` **SD 三级回退**：4-bit@20 MHz → 1-bit@20 MHz → 1-bit@400 kHz 逐级重试，每次打印模式、
  频率和 `esp_err_t`；新增编译开关 `SD_SPI_PROBE`（默认 0），SDMMC 全失败后用 SPI 模式再探测。
- `2f20bb5` **SD 挂载失败后 panic**：删除多余的 `sdmmc_host_get_state()`/`sdmmc_host_deinit()`。
  `esp_vfs_fat_sdmmc_mount()` 失败时已内部释放 host，重复 deinit 会踩已释放的 `s_ctlr`，
  表现为 PSRAM 地址上的 `InstructionFetchError`。
- `fc9a3f7` **空闲时不再抢 LVGL 锁**：1 秒轮询在无定时/无事件/无可见标签时直接返回；倒计时在 UI
  创建完成后再启动；字体缺 `+` 时回退到不带 `+N` 的文本。
- `67f6194` **待机页颜色**：`GpioTimerCountdown::Register` 接收 `lv_color_t`，调用处把 `kAccent`
  包成 `lv_color_hex()`。
- `90a4ae1` **倒计时字体查询与二维码底部布局**：`lv_obj_get_style_text_font` 使用 `LV_PART_MAIN`；
  紧凑版 QR 缩到 96 px，抬高 URL 底边距，避免压住倒计时行。
- `eb66a91` **二维码 URL 两行上限**：紧凑版 URL 标签高度固定 30 px，第三行被裁掉，不会压住
  96 px 码图。
- `4e5cee3` **聊天倒计时改到底部 overlay**：从顶部状态栏移除倒计时，改为挂在 `screen` 的
  `LV_ALIGN_BOTTOM_MID`、12 px Montserrat，不进入聊天 flex 布局；网络/音量/电池宽度和位置不变。

### Changed

- `01d1bf7` **确认重试参数写清**：确认话术和工具描述明确要求“重复 `device/state/delay_seconds`
  并带 `confirm=true` 再调用”。

## 2026-12-12

### Added

- `130933b` **独立单板型固件**：导入 `esp32s3-lcd-ui` 唯一板型，移除上游多板型菜单/变体矩阵；
  硬件沿用 `esp32s3-lcd` 的 ST7735 128×160 + ES8311 + NS4150B + I2S 双工方案。
- `130933b` **LCD20 UI/功能**：微信气泡与紧凑版式、待机页、管理页二维码、音乐/股票、用户图片、
  assets 资源包热更新、OTA。
- `130933b` **管理页**：内嵌 `main/web/ui/` 的 HTML/CSS/JS，提供状态、设置、资源包、GPIO、图片、
  日志、MCP 工具、二维码、重启等接口。
- `130933b` **ES8311 探测**：先探 7-bit `0x18`，再兼容探 `0x30`；`esp_codec_dev` 使用左移后的
  8-bit 地址；都找不到时回退 `NoAudioCodecSimplex`，避免 codec 缺失导致启动循环。
- `130933b` **SDMMC 初始化**：SDMMC slot 0、4-bit、CLK=36/CMD=35/D0=37/D1=38/D2=33/D3=34。
- `130933b` **构建与 CI**：`scripts/build.py` 单板构建、host tests、`Build esp32s3-lcd-ui` workflow、
  合并固件 `build/merged-binary.bin`。

### Changed

- `130933b` **管理页端口 8080 → 80**：`config.server_port = 80`，浏览器直接打开
  `http://<设备IP>/`；控制端口改为 32769，避免与其它 httpd 实例冲突。
- `130933b` **单板型配置**：板级 `sdkconfig.defaults` 把 PSRAM 从默认 OCT 覆盖为 **Quad**，
  启用 ST7735 128×160、`CONFIG_LCD_UI_COMPACT`、微信气泡、Montserrat 12/24。
- `130933b` **小屏降级**：待机 24 px 时钟、行情 2 行且隐藏涨跌幅、天气隐藏湿度、微信气泡隐藏头像、
  底部提示缩短；二维码缩小以适配小屏（后续提交再调到 96 px 并限制 URL 两行）。
- `130933b` **文档**：README 记录硬件、构建、烧录、分区、已知问题、来源与 MIT 许可证。

### Fixed

- `130933b` **引脚冲突规避**：GPIO18 是屏幕 SPI CLK，因此不移植 LCD20 的 LAMP_GPIO 灯执行器；
  LCD20 的 ST7789 240×320 / NS4168 / PDM 麦配置不适用于本板。
- `130933b` **ES8311 双工采样率**：输入/输出统一 24 kHz，麦克风数据由 `AudioService` 重采样到
  16 kHz 上送，避免 `Es8311AudioCodec` 的采样率相等断言。
