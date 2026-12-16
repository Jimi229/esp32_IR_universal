# 万能红外遥控（ESP32-C3 SuperMini）

一块 ESP32-C3 SuperMini + 一个红外发射管 + 一个 38kHz 接收头，做成带网页界面的万能红外遥控：
既可以用内置协议码库直接发码，也可以用原遥控器对着它「学码」，学到的按键存在 NVS 里，断电不丢。

- 发射：GPIO4
- 接收学码：GPIO5（TSOP38238 等 38kHz 一体化接收头）
- 控制方式：浏览器打开板子 IP，无需 App，无 JavaScript，纯原生表单提交

## 硬件接线

| 功能 | ESP32-C3 SuperMini | 外部元件 |
| --- | --- | --- |
| 红外发射 | GPIO4 | GPIO4 → 220Ω → 8050 基极；5V → 47Ω → 红外 LED → 集电极，发射极接地（低边驱动） |
| 红外接收 | GPIO5 | TSOP OUT → GPIO5，VCC → 3V3，GND → GND，电源端建议 100Ω 串阻 + 0.1uF 去耦 |
| 状态指示 | GPIO8（板载 LED，低电平点亮） | 无 |

板载 LED 指示：WiFi 未连接时慢闪（1 秒一个周期），每次发码时快闪约 0.64 秒。

## 功能

### 1. 按键面板 `/`

- 列出所有已保存按键，点一下即发射
- 支持删除
- 学码或手动发码保存后，按键自动出现在这里

### 2. 学码 `/learn`

- 点「开始学习」后 15 秒内，把原遥控器对准接收头按一下要学习的键
- 能识别成内置 22 种协议之一的，可以「存为协议编码」（只存编码，省空间）
- 识别不了的（库外协议、空调长帧等），可以「存为原始时序」，按微秒级时序原样重放
- 页面在等待期间每秒自动刷新

### 3. 手动发码 `/manual`

- 选内置协议 + 填十六进制编码 + 可选位数，可直接发送或「发送并保存」成按键
- 内置格力空调预设（YAW1F 型号，制冷 24℃、自动风），一键开机 / 关机，内部连发 2 帧

内置协议（22 种，索引顺序写进 NVS，只能在末尾追加）：

```
NEC / SAMSUNG / SONY / RC5 / RC6 / LG / JVC / PANASONIC / MITSUBISHI / SHARP / DENON
DISH / SANYO(LC7461) / RCMM / WHYNTER / COOLIX / MIDEA / GREE / SHERWOOD / NIKAI / AIRWELL / TECO
```

### 4. 状态 `/status`

纯文本输出：固件版本、WiFi 状态与 RSSI、MAC、按键数量、引脚、学码状态、空闲堆、系统时间（NTP 对时结果）。
排查问题时先看这个页面。

## 网页鉴权

所有页面都需要 HTTP Basic 认证：

- 用户名：`admin`
- 密码：`ir@2026`（默认值，见 `include/config.h` 的 `WEB_PASS_DEFAULT`）

## 编译与烧录

依赖 PlatformIO，`pio` 不在 PATH 时用全路径：

```powershell
& "C:\Users\user\.platformio\penv\Scripts\pio.exe" run -e esp32c3-supermini
& "C:\Users\user\.platformio\penv\Scripts\pio.exe" run -e esp32c3-supermini -t upload
```

- 首次烧录需按住 BOOT(GPIO9) 再插 USB，串口按实际情况改 `platformio.ini` 里的 `upload_port`（当前为 COM5）
- 首次切换自定义分区表必须通过 USB 烧录，之后才能 OTA
- SuperMini 无 USB 转串口芯片，固件已强制开 USB CDC（`ARDUINO_USB_CDC_ON_BOOT=1`），串口日志 115200
- C 盘紧张时可先设环境变量把构建目录挪走：`$env:PLATFORMIO_BUILD_DIR = "D:\pio_build\esp32_IR_universal\build"`

当前占用：RAM 13.3%（43468/327680）、Flash 48.4%（983654/2031616）。

## 配置

所有可调参数集中在 `include/config.h`：

| 宏 | 作用 |
| --- | --- |
| `WIFI_SSID` / `WIFI_PASS` | WiFi 账号（当前 `Froad`），未连上不阻塞主流程，每 15 秒重连一次 |
| `WIFI_TX_POWER_RAW` | 发射功率，78 = 19.5dBm（C3 陶瓷天线穿墙弱，默认开满） |
| `NTP_SERVER1/2`、`NTP_TZ` | NTP 对时，日志时间戳用（`CST-8`） |
| `IR_RECV_BUF` | 接收缓冲，1024（空调整帧较长，别调小） |
| `IR_RAW_MAX` | 单个按键最多保存的时序点数，600，超出会截断 |
| `IR_LEARN_TIMEOUT_MS` | 学码等待超时，15 秒 |
| `IR_BTN_MAX` / `IR_BTN_NAME_MAX` | 按键数量上限 20 / 名称长度上限 20 |
| `GREE_TARGET_TEMP` | 格力预设温度，24℃ |
| `WDT_TIMEOUT_S` | 看门狗超时 30 秒，主循环卡死自动重启 |
| `FIRMWARE_VERSION` | 固件版本，日期格式，发布新固件必须递增 |

## 数据存储

按键保存在 NVS，命名空间 `irbtn`：

- `cnt`：按键数量
- `m<i>`：第 i 个按键的元信息（JSON 字符串：名称、类型、协议索引或载波频率、编码、位数、时序点数）
- `r<i>`：第 i 个按键的原始时序（二进制，2 字节/点，单位微秒）

`kind=0` 只存元信息（协议编码），`kind=1` 额外存原始时序。删除按键时后续项前移，两个 key 一起重写。

## 源码结构

```
platformio.ini      编译配置（esp32c3-supermini / USB CDC / 双 OTA 分区 / 依赖）
partitions.csv      4MB Flash 双 OTA 分区表（nvs 0x9000 / ota_0 / ota_1 各 0x1F0000 / spiffs）
include/config.h    引脚、WiFi、NTP、学码与存储上限、版本号
src/main.cpp        WiFi 连接与重连、NTP、看门狗、主循环
src/led.cpp         板载 LED 慢闪 / 快闪（非阻塞）
src/ir_codes.cpp    22 种内置协议发码 + 格力空调预设
src/ir_learn.cpp    接收学码状态机，输出解码结果与原始时序
src/ir_store.cpp    按键 NVS 读写（元信息 + 原始时序）
src/web_ui.cpp      网页：面板 / 学码 / 手动发码 / 状态，Basic 认证
```

## 已知限制

- 只有能解码、且协议在内置 22 种表里的帧才提供「存为协议编码」，其余只能存原始时序
- C3 的 RMT 资源有限，发射与接收共用，WiFi 忙时偶发丢帧；学码时尽量远离路由器干扰
- 学到的一帧超过 `IR_RAW_MAX`（600 点）会被截断，重放可能不完整
- 按键上限 20 个，名称上限 20 字符
- 红外是单向的，没有回执，发没发成功只能看设备有没有反应
