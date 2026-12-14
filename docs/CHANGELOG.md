# 变更记录

本记录按 `git log` 的真实提交整理，覆盖仓库首个提交 `130933b` 到当前固件提交 `4e5cee3`。
本次仅补全 Markdown 文档，不改变固件行为，因此不单列提交。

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
