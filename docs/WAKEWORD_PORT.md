# 唤醒词 MultiNet 化与本地升级 — 开发节点记录

本文件记录从 `xiaozhi_esp32-s3-lcd20-261104` 移植唤醒词在线配置功能到本仓库
（`esp32s3-lcd-ui` / 128×160 LCD）的开发节点、修改范围与验证结果，供后续复查。

## 一句话结果

唤醒词从编译期固定的 WakeNet（`wn9_nihaoxiaozhi_tts`）切换为 ESP-SR MultiNet（`mn7_cn`），
支持管理页配置拼音词条/中文显示名/灵敏度并写入 NVS，重启后生效；云端固件 OTA 与 MCP
`self.upgrade_firmware` 工具已禁用，固件升级只保留本地 USB / GitHub Pages 网页烧录。

## 来源与移植基线

| 项 | 值 |
| --- | --- |
| 参考项目 | `H:/PI/xiaozhi_esp32-s3-lcd20-261104` |
| 参考提交 | `070292d`、`2ed506e`、`e7b48a5`、`31f55c1`、`f32900b`、`6841deb` |
| 当前项目基线 | `esp32s3-lcd-ui`，ESP-SR 2.4.7，ESP-IDF 5.5.5；已 rebase 到 `origin/main` `6830822`（含 AFE 防卡死与看门狗） |
| 目标运行 | ESP32-S3 + Quad PSRAM 8 MB + 16 MB Flash + ST7735 128×160 |

## 里程碑节点

| 节点 | 内容 | 提交 |
| --- | --- | --- |
| M1 | 禁用云端 OTA 与 MCP 固件升级；板级切 MultiNet/mn7_cn，默认 `ni hao xiao zhi` / `你好小智` / 阈值 20% | `12d43be` |
| M2 | 核心：NVS 词条持久化、注册状态、引擎感知阈值 `[0.05,0.99]`、MultiNet 运行时阈值下发 | `12d43be` |
| M3 | 管理页：`/api/status` 新字段、`/api/settings` 全量校验/NVS/延迟重启、唤醒词卡片保存并重启 | `b7c598b` |
| M4 | 待机页 128×160 紧凑底栏显示唤醒词与注册状态（失败红色，含短错误词） | `9c921c4` |
| 验证 | 主机测试、固件构建、真机 COM7 烧录、接口/日志/阈值与持久化验证（人声唤醒待现场确认） | 见下 |

## 主要修改文件

| 文件 | 改动 |
| --- | --- |
| `main/boards/esp32s3-lcd-ui/config.json` | 增加 `CONFIG_DISABLE_APP_OTA`、`CONFIG_USE_CUSTOM_WAKE_WORD`、`CONFIG_SR_MN_CN_MULTINET7_QUANT`、`CONFIG_CUSTOM_WAKE_WORD*` |
| `main/Kconfig.projbuild` | 新增 `DISABLE_APP_OTA` 选项 |
| `main/ota.cc` | `CheckVersion()` 在 `DISABLE_APP_OTA` 下强制 `has_new_version_=false`；`Ota::Upgrade()` 直接返回 false 并告警 |
| `main/application.cc/h` | 移除升级调用路径；`SetWakeWordThreshold` 按引擎夹取；MultiNet 默认阈值取 Kconfig；暴露引擎/注册查询 |
| `main/mcp_server.cc` | 删除 `self.upgrade_firmware` 工具注册 |
| `main/audio/wake_threshold.h` | 新增引擎阈值策略（MultiNet `[0.05,0.99]`，WakeNet `[0.40,0.99]`，编译期 `static_assert`） |
| `main/audio/wake_words/custom_wake_word.{cc,h}` | NVS `wake/pinyin`、`wake/display`、`wake/threshold` 读取；`esp_mn_commands_add` 移到 `create()` 后；注册状态/错误码/已注册词；`SetThreshold` |
| `main/audio/engines/afe_audio_engine.{cc,h}` | MultiNet 阈值走 AFE 控制任务；提供引擎类型/注册结果 |
| `main/audio/audio_engine.h`、`main/audio/audio_service.{cc,h}` | `WakeWordEngineKind`/`WakeWordRegistrationInfo` 接口透传 |
| `main/ui/standby_page.{cc,h}` | `SetHint` 替换为 `SetWakeInfo`，紧凑底栏显示唤醒词或失败原因 |
| `main/ui/standby_service.{cc,h}` | 每秒轮询注册结果，变化时才刷新 LVGL；短错误词映射 |
| `main/web/admin_server.cc` | 状态字段；唤醒词全量 JSON 校验（拼音正则/UTF-8/显示名长度/阈值 1-99）、直接写 NVS、延迟重启、413 body 上限 |
| `main/web/ui/admin_index.html`、`app.js`、`style.css` | 唤醒词卡片（拼音/显示名/注册状态/滑块 10–99/保存并重启）；控件禁用样式 |
| `sdkconfig.defaults.esp32s3`、`main/boards/esp32s3-lcd-ui/sdkconfig.defaults` | 与 `config.json` 同步的默认开关，保证原生 `idf.py` 构建一致 |
| `scripts/tests/test_build.py` | 更新默认配置断言（MultiNet/OTA off） |
| `docs/HTTP_API.md`、`README.md` | 接口字段、错误码、唤醒词说明与本地烧录说明 |

## 本地升级路径（OTA 禁用后的唯一路径）

- GitHub Pages 网页烧录：`webflasher/index.html` 由 `.github/workflows/build.yml` 构建并部署，
  manifest 同时写入 `bootloader.bin @0x0`、`partition-table.bin @0x8000`、`ota-data-initial.bin @0xd000`、
  `xiaozhi.bin @0x20000`、`generated_assets.bin @0x800000`。
- 本地预览：`python scripts/build_webflasher.py` 后 `python -m http.server 4173 -d dist/webflasher`，
  浏览器打开 `http://localhost:4173`（Web Serial 需 localhost 或 HTTPS）。
- `CONFIG_OTA_URL` 仍保留给激活 / MQTT / WebSocket / 校时使用，仅固件下载被禁用。
- 烧录 MultiNet 固件必须同时更新 `xiaozhi.bin` 与 `generated_assets.bin`（含 `mn7_cn` 模型），
  不要只写 app 分区。

## 验证记录

（构建、烧录与测试结果见下文；完成后回填命令与输出摘要。）

### 主机测试

- `python -m unittest discover -s scripts/tests`：19 tests OK，2 项主机 C++ 测试因无本机 C++ 编译器 skipped（含 `test_target_and_board_defaults_are_the_supported_configuration` 更新后）
- `node --check main/web/ui/app.js`：语法通过

### 固件构建

- 构建命令：`python scripts/build.py esp32s3-lcd-ui --name esp32s3-lcd-ui`（IDF 5.5.5）
- 产物大小：`xiaozhi.bin` 3,176,832 B（0x307980，app 分区余 23%）；
  `generated_assets.bin` 3,605,230 B；`merged-binary.bin` 11,993,838 B
- `sdkconfig`：`CONFIG_USE_CUSTOM_WAKE_WORD=y`、`CONFIG_SR_MN_CN_MULTINET7_QUANT=y`、
  `CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS` 未设置、`CONFIG_CUSTOM_WAKE_WORD="ni hao xiao zhi"`、
  `CONFIG_CUSTOM_WAKE_WORD_DISPLAY="你好小智"`、`CONFIG_CUSTOM_WAKE_WORD_THRESHOLD=20`、
  `CONFIG_DISABLE_APP_OTA=y`
- 资源容量：`generated_assets.bin` 3.6 MB；assets 分区用户区外可用 6.5 MB（余 ~3.2 MB）；
  `ota_1` 4 MB 暂存区余 ~511 KB（`AssetOta` 若再增大需注意）

### 真机验证（COM7，烧录后 IP 192.168.99.10）

- 烧录方式：esptool 仅写 `0x20000 build/xiaozhi.bin` + `0x800000 build/generated_assets.bin`（未动 NVS）
- 启动日志：
  - `MODEL_LOADER: Successfully load srmodels`
  - `Ota: Current version: 2.4.3` / `Ota: OTA update disabled by CONFIG_DISABLE_APP_OTA, ignoring firmware version 2.4.3`
  - `AfeAudioEngine: Model 0: fst` / `Model 1: mn7_cn`
  - `CustomWakeWord: Wake word 'ni hao xiao zhi' (你好小智) from kconfig default`
  - `CustomWakeWord: Wake word threshold 0.20 from build default`
  - `CustomWakeWord: Wake word registered: 'ni hao xiao zhi' (你好小智), threshold 0.20`
  - `AfeAudioEngine: Initialized FD AFE, detector: MultiNet`
  - `Standby: wake panel: state=0 ...` → `state=1 word='你好小智' pinyin='ni hao xiao zhi'`
- `/api/status`：`version=2.4.3`、`wake_pinyin`、`wake_display`、`wake_registration_state=registered`、
  `wake_registration_error=0`、`wake_registered_command` 正确
- 非法输入（大写拼音、双空格、空显示名、阈值 0/100、缺阈值、`Ni Hao` 等）全部 HTTP 400 对应错误码，
  设备不重启、配置不变
- 阈值夹取：`POST {"wake_threshold":1}` 返回 ok，状态 `wake_threshold=5`，日志
  `wake threshold requested 0.01 applied 0.05 (engine=MultiNet, clamp=[0.05,0.99])`、
  `AfeAudioEngine: multinet threshold -> 0.050`
- 改词持久化：`POST {"wake_pinyin":"xiao tu dou","wake_display":"小土豆","wake_threshold":25}`
  返回 `{"ok":true,"reboot":true,...}`，设备自动重启；日志
  `Wake word 'xiao tu dou' (小土豆) from nvs`、`threshold 0.25 from nvs`、
  `Wake word registered: 'xiao tu dou'`，status 显示 `xiao tu dou / 小土豆 / 25 / registered`
- 恢复默认：`ni hao xiao zhi / 你好小智 / 20` 写入 NVS 重启后再次注册成功
- `wake_enabled=0/1` 立即生效；`/api/mcp_tools` 不再包含 `self.upgrade_firmware`
- 限制：自动化无法向麦克风喂人声，**真实人声唤醒需上电后人工确认**；128×160 待机页文字通过
  `standby` 标签页刷新日志验证，未做屏幕截图目视确认

## 已知限制与复查点

1. 当前板 PSRAM 为 Quad（参考项目为 Octal）；MultiNet 已编译并刷机验证，长期稳定性/功耗需继续观察。
2. `generated_assets.bin` 约 3.6 MB（参考项目约 4.05 MB）；`assets` 分区可用约 6.5 MB，
   但 `AssetOta` 暂存区 `ota_1` 为 4 MB，后续若再加入大字体/表情需重新核算暂存容量。
3. 128×160 紧凑待机页只显示一行：已注册显示 `说“<显示名>”`，失败显示红色
   `注册失败：<短原因>`；拼音不在待机页显示，管理页仍可配置。
4. 拼音词条由用户输入，暂未做中文→拼音自动转换。
5. 管理页 `POST /api/settings` 的 `wake_pinyin` 使用小写 ASCII 拼音和单空格分隔，非法输入设备不重启。

## 回滚

- 代码回滚：`git revert` 对应里程碑提交；恢复 WakeNet 默认需同时回退 `config.json`、
  `sdkconfig.defaults.esp32s3` 与 `main/Kconfig.projbuild`，并重新烧录 app + assets。
- 设备配置回滚：单条写入 NVS 的 `wake` 命名空间可由整片擦除/管理页重新保存默认词条恢复；
  保留 NVS 的分区烧录（不写 `0x9000–0xcfff`）会保留当前唤醒词配置。
