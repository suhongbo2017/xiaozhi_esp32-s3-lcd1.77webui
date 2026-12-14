# 故障排查

先按现象定位：

| 现象 | 先看 |
| --- | --- |
| 管理页打不开 / 二维码显示失败 | [管理页与网络](#管理页与网络) |
| 没有声音、开机反复重启、日志出现 `assert` | [ES8311 音频](#es8311-音频) |
| 日志有 `SD mount failed ... 0x107` | [SD 卡 0x107](#sd-卡0x107) |
| SD 挂载失败后 panic、PC 在 PSRAM 地址 | [vfs_fat 二次 deinit panic](#vfs_fat-二次-deinit-panic) |
| OTA 后不进系统、分区/烧录问题 | [OTA 与分区](#ota-与分区) |
| 串口收不到日志 | [日志与诊断](#日志与诊断) |

所有命令中的 `192.168.1.100` 替换为设备实际 IP。

## 管理页与网络

管理页固定 **80 端口**：

```text
http://<设备IP>/
```

不是 8080，也不是 HTTPS。

### 检查顺序

1. **设备是否拿到 IP**：串口日志出现
   `admin web: http://<device-ip>/ (port 80)` 说明 HTTP 服务已启动；日志里的 `<device-ip>` 是占位符，
   实际 IP 从路由器 DHCP 列表、串口 WiFi 日志或双击 BOOT 显示的二维码获取。
2. **是否同一局域网**：手机/电脑与设备必须在同一 WiFi/网段；访客网络、AP 隔离、VLAN 会阻断。
3. **直接访问 API**：

   ```sh
   curl http://192.168.1.100/api/status
   ```

   - 返回 JSON：网络和 HTTP 服务正常，问题在浏览器缓存/页面。强制刷新（Ctrl+F5）或换浏览器。
   - 连接超时：查 IP、防火墙、是否连错 WiFi。
   - 连接被拒绝：HTTP 服务没起来，看串口。
4. **看启动失败日志**：

   ```text
   E (...) AdminServer: failed to start admin server on port 80/32769: ... (port in use?)
   ```

   管理页使用 `server_port=80`、`ctrl_port=32769`；端口被占用或 httpd 启动失败时不会自动换端口。
5. **二维码失败**：`POST /api/qr` 返回 `{"ok":false,"error":"no_ip"}` 表示还没拿到 IP，或显示/PSRAM
   初始化失败（实现把所有 `Show()` 失败统一报成 `no_ip`）。先确认 `/api/status` 可访问。

### 常见原因

- 设备还在配网热点模式，未连上路由器。
- 电脑连的是 5G SSID、设备连的是 2.4G SSID，且路由器做了客户端隔离。
- 使用了 `https://` 或 8080 端口。
- 路由器给设备换了 IP；双击 BOOT 重新扫码。
- 浏览器缓存了旧 `app.js`/`style.css`；页面带 `Cache-Control`，但代理可能缓存，强制刷新。

## ES8311 音频

### 正常启动日志

```text
I (...) Esp32S3LcdUiBoard: ES8311 found at 7-bit 0x18 (driver 8-bit addr 0x30)
```

或兼容探测命中：

```text
W (...) Esp32S3LcdUiBoard: ES8311 probe 0x18 failed: ESP_ERR_TIMEOUT
I (...) Esp32S3LcdUiBoard: ES8311 found at 7-bit 0x30 (driver 8-bit addr 0x60)
```

### 地址：0x18 vs 0x30

- ES8311 的 AD0 接地时，**7-bit 地址是 0x18**。
- `esp_codec_dev` 的 API 使用 **8-bit 地址**并在内部右移，所以驱动层传 `0x30`（`0x18 << 1`）。
- 板级用 `i2c_master_probe()` 探测 7-bit 地址，顺序是 `0x18`、`0x30`；命中后把探测到的 7-bit
  地址左移一位作为驱动地址。
- 如果 AD0 接高，7-bit 地址会变成 `0x19`，当前代码不会探测；会走“未找到”分支。
- 探测不到时日志：

  ```text
  W (...) Esp32S3LcdUiBoard: ES8311 not found at 0x18/0x30; audio codec disabled, falling back to NoAudioCodecSimplex
  ```

  这是有意的降级，不会因为 codec 缺失而反复重启。但 `NoAudioCodecSimplex` 的回退引脚里
  `LRCK=GPIO8` 与 PA 脚相同，只用于避免启动循环，不能当作正常音频方案；要恢复声音仍需修好
  ES8311 的供电/I2C。

### assert：输入/输出采样率必须相等

`main/audio/codecs/es8311_audio_codec.cc` 有两处：

```cpp
assert(input_sample_rate_ == output_sample_rate_);   // 构造函数
assert(input_sample_rate_ == output_sample_rate_);   // 配置采样率
```

ES8311 双工只能跑同一采样率。本板在 `esp32s3_lcd_ui_board.cc` 中把输入/输出都设为
`kEs8311DuplexSampleRate = AUDIO_OUTPUT_SAMPLE_RATE`（24000）：

```cpp
Es8311AudioCodec(..., kEs8311DuplexSampleRate, kEs8311DuplexSampleRate, ...);
```

`config.h` 里的 `AUDIO_INPUT_SAMPLE_RATE=16000` 是 **AudioService 上送/重采样目标**，不是 ES8311
的 I2S 输入率。把 codec 构造改成 16000/24000 会直接触发 assert 重启。

### 其它 assert

`Es8311AudioCodec` 还会断言：

- `data_if_ != NULL`
- `ctrl_if_ != NULL`
- `gpio_if_ != NULL`
- `dev_ != NULL`

如果 I2C 能探测到地址但 codec 初始化失败（供电不足、I2C 被拉低、ES8311 虚焊），会在
`assert(dev_ != NULL)` 处 abort。先看 I2C 波形/供电，再考虑换片。

### 有日志但没声音

1. 确认 `ES8311 found ...` 出现；没有就是地址/供电问题。
2. 确认 PA：GPIO8 接 NS4150B 的 SD 脚；PA 未使能时 codec 有输出但喇叭无声。
3. 确认喇叭接在 NS4150B 输出，而不是 ESP32 的 DOUT。
4. 管理页音量不要太低；音乐播放时还有 duck 压低。
5. I2C 上拉：代码启用内部上拉，但长走线/多设备时建议外部 4.7k–10k。
6. 单麦无参考声道，AEC 依赖服务端；回声/自激不是 codec 故障。

## SD 卡（0x107）

### 当前挂载策略

`InitializeSdCard()` 依次尝试：

```text
4-bit @ 20000 kHz
1-bit @ 20000 kHz
1-bit @ 400 kHz (SDMMC_FREQ_PROBING)
```

每次都会重新初始化 host 与 slot，并打印模式、频率、`esp_err_t`。失败不格式化卡，不影响其它功能。

### 日志判读

成功：

```text
I (...) Esp32S3LcdUiBoard: SD card mounted at /sdcard (1-bit @ 20000 kHz)
```

说明 4-bit 失败但 1-bit 可用：卡座可能只接了 CLK/CMD/D0，或 D1–D3 有断线/短路。功能可用，速度较慢。

三次都失败：

```text
W (...) Esp32S3LcdUiBoard: SD mount failed [4-bit @ 20000 kHz]: ESP_ERR_TIMEOUT (0x107)
W (...) Esp32S3LcdUiBoard: SD mount failed [1-bit @ 20000 kHz]: ESP_ERR_TIMEOUT (0x107)
W (...) Esp32S3LcdUiBoard: SD mount failed [1-bit-probing @ 400 kHz]: ESP_ERR_TIMEOUT (0x107)
E (...) Esp32S3LcdUiBoard: 未检测到 SD 卡：4-bit/1-bit/400kHz 三次尝试均失败，SD 功能已跳过；请查卡座接触、3V3 供电、CMD 上拉(~10k) 以及 CLK/CMD/D0 走线
```

`0x107 = ESP_ERR_TIMEOUT`：卡对 CMD1/ACMD41 完全无响应。优先查：

- 卡座弹片/焊接、卡是否插到底；
- 3V3 供电与地；
- CMD 上拉约 10k 到 3V3；
- CLK/CMD/D0 走线、短路、串阻；
- 换一张已知良好的 FAT32 卡（固件不自动格式化）。

其它错误码：

- `ESP_ERR_NOT_FOUND`、`ESP_FAIL`：卡在初始化/FAT 阶段失败，多为接触不良或卡本身问题。

### SD_SPI_PROBE 诊断

`main/boards/esp32s3-lcd-ui/config.h`：

```c
#define SD_SPI_PROBE 0
```

改成 `1` 后重新构建烧录。SDMMC 全失败后会再走 SPI2：

```text
I (...) Esp32S3LcdUiBoard: SD SPI probe: CLK=36 MOSI=35 MISO=37 CS=34 @ 400 kHz
```

- 探测成功：卡本身和供电基本正常，问题在 SDMMC 数据线/时序/上拉。
- 探测失败：更像供电、接触、接线问题。
- 探测完把宏改回 `0`，避免把 GPIO34 借给 SPI CS。

## vfs_fat 二次 deinit panic

### 现象

SD 挂载失败后设备 panic，backtrace 类似：

```text
InstructionFetchError
PC : 0x3c......
```

PC 落在 PSRAM 堆地址附近，而不是正常 flash 代码段。复位原因 `last_reset=panic`。

### 原因

`esp_vfs_fat_sdmmc_mount()` 失败时内部已经调用 `host.deinit_p(slot)` 释放控制器。
IDF v6.0.2 的 `sdmmc_host_deinit_slot()` 只把 slot 置空，没有清 `s_ctlr`；如果再调用
`sdmmc_host_get_state()`，它会拿已释放的 `s_ctlr` 报告 `host_initialized=true`，随后
`sdmmc_host_deinit()` 从释放内存里取 `del_ctlr` 函数指针并跳到野地址。

旧实现额外做了“兜底释放”，因此二次 deinit 触发 panic。提交 `2f20bb5` 删除了这段代码：

```text
fix(sd): remove double SDMMC host deinit that panicked after mount failures
```

### 现在的行为

- 三次 mount 失败后只打印错误并返回，**不再触碰 SDMMC host**。
- 重试时 `sdmmc_host_init()` 会覆盖 `s_ctlr`。
- 不要在 mount 失败后自行调用 `sdmmc_host_get_state()`/`sdmmc_host_deinit()`；也不要为了
  “清理”再 deinit 一次。

## OTA 与分区

### 分区表

`partitions/v2/16m.csv`：

| 分区 | 偏移 | 大小 |
| --- | --- | --- |
| nvs | 0x9000 | 16 KB |
| otadata | 0xd000 | 8 KB |
| phy_init | 0xf000 | 4 KB |
| ota_0 | **0x20000** | 0x3f0000（4 MB） |
| ota_1 | 0x410000 | 0x3f0000（4 MB） |
| assets | **0x800000** | 8 MB |

- 应用必须从 `0x20000` 开始；bootloader 在 `0x0`，分区表在 `0x8000`。
- OTA 写入非活动的 `ota_0`/`ota_1`，由 otadata 选择启动分区。
- `sdkconfig.defaults` 开启 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`；新固件未标记 valid 时可能
  回滚，OTA 过程中不要断电。
- assets 是独立分区，OTA 应用不会自动更新字体/表情/语言资源；资源包走
  `POST /api/assets` 或整片烧录。

### 烧录注意

- 只更新应用：

  ```sh
  python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode qio --flash_size 16MB 0x0 build/bootloader/bootloader.bin 0x20000 build/xiaozhi.bin
  ```

  不写 `0x9000`/`0x800000`，保留 NVS 和 assets。

- 首次或分区表变更：加写 `0x8000 build/partition_table/partition-table.bin`。
- `idf.py erase-flash` 会清空整片 flash，包括 NVS（Wi-Fi/音量/主题/GPIO 配置）与 assets
  （字体/图片）；除非要恢复出厂，否则不要用。
- 整片备份/恢复：

  ```sh
  python -m esptool -p COM5 -b 460800 read_flash 0 0x1000000 flash-backup-16mb.bin
  python -m esptool -p COM5 -b 460800 --before default_reset --after hard_reset write_flash 0x0 flash-backup-16mb.bin
  ```

- flash size 必须是 16 MB（`CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`）；用 8 MB 配置会导致 assets
  分区越界/启动异常。
- 应用超过 0x3f0000 时链接/烧录会失败或无法启动；先精简组件或调整分区表，不要硬写。

### OTA 后异常

- 串口看 bootloader 日志是否 `invalid header`、`partition table` 错误。
- `last_reset=panic` 且有 OTA 记录：可能是新固件启动即崩溃，等待回滚或重新烧录。
- 不要只烧 `merged-binary.bin` 的应用部分；合并镜像从 `0x0` 连续写，会覆盖 bootloader/分区表。
- 管理页/网页资源包更新只写 assets，不会修应用崩溃；应用问题仍需重新烧 app。

## 日志与诊断

### 串口

```sh
idf.py -p COM5 monitor
```

退出 `Ctrl+]`。启动阶段重点看：

- `ES8311 found/not found`
- `SD mount attempt` / `SD card mounted` / `SD mount failed`
- `LCD 128x160 ready`
- `admin web: http://<device-ip>/ (port 80)`
- panic/abort backtrace

### HTTP 日志

USB Serial/JTAG 偶尔失效（串口收不到字，设备仍在跑）时：

```sh
curl "http://192.168.1.100/api/log?n=300"
```

- 8 KB 环形缓冲，`n` 1–500，超出按 120。
- 重启后清空。
- 单行超过缓冲只保留尾部。

### 工具与状态

```sh
curl http://192.168.1.100/api/status
curl http://192.168.1.100/api/mcp_tools
curl http://192.168.1.100/api/gpio
```

- `last_reset` 判断复位原因：`power_on`、`panic`、`task_wdt`、`brownout` 等。
- `mcp_tools` 缺 `self.music.*`/`self.stock.*`：对应模块没初始化或服务地址不可用。
- `mcp_tools` 缺 `self.gpio.*`：GPIO 工具未注册/配置加载失败。
- `gpio` 的 `timer_seconds_left` 为 0 且日志有 `replace needs confirm`：需要在用户确认后带
  `confirm=true` 重发。

### 其它已知现象

- **`POST /api/chat_test` 忽略 body**：固定插入 4 条演示消息，传什么都一样。
- **管理页亮度无效**：本板无背光控制，`/api/status` 的 `brightness` 固定 80。
- **屏幕黑但设备在跑**：背光常亮，黑屏更像 LCD 初始化/排线问题；看 `LCD 128x160 ready` 与
  `esp_lcd` 错误。PSRAM 配置错（OCT/Quad）会启动即重启，确认使用板级 defaults。
- **聊天样式重载后显示默认**：`/api/status` 不返回 `chat_style`，页面重载按 0 显示；设备实际样式
  仍由 NVS `ui/chat_style` 决定。
