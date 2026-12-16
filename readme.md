# 万能红外遥控（ESP32-C3 SuperMini）

一块 ESP32-C3 SuperMini + 一个红外发射管 + 一个 38kHz 接收头，做成带网页界面的万能红外遥控：
既可以用内置协议码库直接发码，也可以用原遥控器对着它「学码」，学到的按键存在 NVS 里，断电不丢。

- 发射：GPIO4
- 接收学码：GPIO5（TSOP38238 等 38kHz 一体化接收头）
- 设备管理：可添加多个设备（电视 / 空调 / 机顶盒 / 盒子 / 投影仪 / 风扇 / 灯 / 空气净化器 / 功放 / DVD / 热水器 / 相机 / 自定义），每个设备有自己的仿真遥控器面板
- 控制方式：浏览器打开板子 IP，无需 App，无 JavaScript，纯原生表单提交

## 硬件接线

| 功能 | ESP32-C3 SuperMini | 外部元件 |
| --- | --- | --- |
| 红外发射 | GPIO4 | GPIO4 → 220Ω → 8050 基极；5V → 47Ω → 红外 LED → 集电极，发射极接地（低边驱动） |
| 红外接收 | GPIO5 | TSOP OUT → GPIO5，VCC → 3V3，GND → GND，电源端建议 100Ω 串阻 + 0.1uF 去耦 |
| 状态指示 | GPIO8（板载 LED，低电平点亮） | 无 |

板载 LED 指示：WiFi 未连接时慢闪（1 秒一个周期），每次发码时快闪约 0.64 秒。

## 功能

### 1. 设备列表 `/`

- 一个设备 = 一个遥控器，13 种类型可选（电视 / 空调 / 机顶盒 / 盒子 / 投影仪 / 风扇 / 灯 / 空气净化器 / 功放 / DVD / 热水器 / 相机 / 自定义），最多 8 个
- 「+ 添加设备」进 `/add`，先选类型，再按该类型挑码库品牌、空调品牌或手动学码
- 每个设备卡片显示类型、按键来源和按键数，可「打开遥控」或整个删除（连带删掉它的按键）

### 2. 添加设备 `/add`

模仿万能遥控 app 的做法：先选设备类型，能免学码就不学：

- **电视 / 机顶盒 / 盒子 / 投影仪 / 风扇 / 功放 / DVD / 相机（码库）**：选类型 → 选品牌 → 列出该品牌的多组现成码组 → 点「测试电源」，设备有反应的那组就是对的 → 「用这组创建」，整台设备直接可用（面板键位自动对上，码库里多的键进「其他按键」）；该类型暂时没有码组的（热水器 / 空气净化器 / 灯），页面直接给「手动学码」
- **空调（内置品牌）**：选品牌（格力 / 美的 / 海尔 / TCL / 日立 / 三菱 / 大金 / 东芝 / 松下 / 科龙 / LG / 三星）→ 再选**型号**：格力 5 个（本体 / YAW1F / YBOFB / YX1FSF / Kelvinator）、松下 7 个（本体 / LKE / NKE / DKE / JKE / CKP / RKR）、LG 6 个（本体 / GE6711A / AKB75215403 / AKB74955603 / AKB73757604 / LG6711A20083V）、TCL 3 个（本体 / TAC09CHSD / GZ055BE1）→ 添加后温度、模式、风速都由固件按品牌协议整帧生成，一个键都不用学；对不上就换一个型号再建一台试
- **手动添加（学码）**：码库里没有的电器，先按类型建空设备，再用原遥控器逐个学键；键位按该类型的遥控器面板摆放

码表由 [tools/gen_presets.py](tools/gen_presets.py) 从公开码库生成到 `src/ir_presets_data.h`，按 Flipper-IRDB 的分类目录分别抽取：

| 来源 | 覆盖 | 说明 |
| --- | --- | --- |
| irdb | 电视类：三星 / LG / 索尼 / 东芝 / 日立 / 三洋 / AOC / 根德 / 汤姆逊 等 | 自定义授权（见其 LICENSE.md），允许随产品分发，但要求在产品中保留署名并向作者报备 |
| Flipper-IRDB | 电视 / 机顶盒 / 盒子 / 投影仪 / 功放 / DVD / 相机 / 风扇 各分类（空气净化器、灯的码表多为 raw 帧或库外协议，暂未收录） | CC0 1.0，国产品牌覆盖比 irdb 好 |

只收录能映射到固件内置协议的码组：**NEC 系、SAMSUNG、SONY（SIRC 12/15/20）**；其它协议（RC5、RC6、Sharp、Panasonic、RCA、Aiwa 等）暂时跳过，所以不少分类品牌偏少（例如小米的 Flipper 码表全是 raw 帧、TCL 的 irdb 码表是 RCA 协议，都没收；功放 / DVD 大量用 RC5 / RC6，覆盖率也不高）。

码库数据署名：*Contains/accesses irdb by Simon Peter and contributors*（https://github.com/probonopd/irdb）；Flipper-IRDB（https://github.com/logickworkshop/Flipper-IRDB，CC0 1.0）。码表里存的是 `sendNEC/sendSAMSUNG/sendSony` 需要的 raw 位序，与学码得到的按键同格式。

### 3. 仿真遥控器 `/dev?i=0`

- 按设备类型渲染成一块遥控器面板，键位位置固定（电视类：电源左上、方向键居中、数字键 3×4；功放 / DVD：方向键 + 播放 / 停止 / 上下曲 / 快进快退 / 出仓；投影仪：电视面板去掉数字键；热水器 / 净化器：电源、模式、温度或风速、定时等小面板）
- 按键来源优先级：**手学的键 > 码库里的键 > 空（显示虚线「学习」）**，所以码库不合适的个别键可以单独学一个覆盖
- 空调设备显示的是整帧遥控面板：电源 / 温度± / 模式 / 风速，改一次状态重发一整帧
- 空键位显示为虚线框「学习」，点进去自动带着「设备 + 键位」去学码，学完自动绑到该键位
- 「其他按键」区放码库里没落到面板上的键、手学的未绑定键，自定义类型设备的全部按键也在这里
- 「按键管理」可展开，查看码库来源、逐个查看手学键的键位归属 / 编码类型并删除

### 4. 学码 `/learn`

- 点「开始学习」后 15 秒内，把原遥控器对准接收头按一下要学习的键
- 能识别成内置 22 种协议之一的，可以「存为协议编码」（只存编码，省空间）
- 识别不了的（库外协议、空调长帧等），可以「存为原始时序」，按微秒级时序原样重放
- 页面在等待期间每秒自动刷新；从空白键位进入时名称和键位都已预填，直接保存即可
- 同一键位重复学习会先删掉旧按键，不会出现一个键位两个码

### 5. 手动发码 `/manual`

- 选内置协议 + 填十六进制编码 + 可选位数，可直接发送或「发送并保存」成按键
- 「发送并保存」时可选择保存到哪个设备；保存后自动跳回该设备的遥控器
- 内置格力空调预设（YAW1F 型号，制冷 24℃、自动风），一键开机 / 关机，内部连发 2 帧

内置协议（22 种，索引顺序写进 NVS，只能在末尾追加）：

```
NEC / SAMSUNG / SONY / RC5 / RC6 / LG / JVC / PANASONIC / MITSUBISHI / SHARP / DENON
DISH / SANYO(LC7461) / RCMM / WHYNTER / COOLIX / MIDEA / GREE / SHERWOOD / NIKAI / AIRWELL / TECO
```

### 6. 状态 `/status`

纯文本输出：固件版本、WiFi 状态与 RSSI、MAC、设备 / 按键 / 码库数量、引脚、学码状态、空闲堆、系统时间（NTP 对时结果）。
排查问题时先看这个页面。

## 网页鉴权

所有页面默认需要 HTTP Basic 认证：

- 用户名：`admin`
- 密码：`ir@2026`（默认值，首次启动写入 NVS，见 `include/config.h` 的 `WEB_PASS_DEFAULT`）
- 修改密码：管理员访问 `/pass?new=<新密码>`（需当前 Basic Auth 密码），至少 8 位，只写 NVS 无需重烧，旧密码立即失效
- 更方便的方式：管理员登录后点导航「设置」标签（`/settings`），在页面里改密码、换令牌、查看家人分享链接，无需手拼 URL；设置页仅管理员可见，家人（免密令牌）访问会被拒绝

另外提供**免密令牌链接**，方便家人从手机桌面图标进入（不用记密码）：

- 用管理员密码打开 `/settings` 或 `/status`，会给出形如 `https://<域名>/?k=<令牌>` 的免密链接
- 家人在手机浏览器打开该链接一次，会自动写入 Cookie（1 年有效），之后点桌面图标直接进
- 令牌首次启动用 `WEB_TOKEN_DEFAULT` 写入 NVS，**公网暴露前务必更换**：在「设置」页修改，或管理员访问 `/token?new=<新令牌>`（需 Basic Auth 密码），换完旧链接与旧 Cookie 立即失效
- 令牌至少 8 位；更换只写 NVS，无需重烧固件

## 远程访问（公网）

板子只有局域网 IP，默认只能在家内网控制。要在外网（手机流量）控制，用 **Cloudflare Tunnel** 穿透，无需公网 IP、无需改固件：

1. 有一台常开设备（NAS / 软路由 / 树莓派）跑 `cloudflared`（Docker 最方便）
2. 一个已把 NS 托管到 Cloudflare 的域名，在 CF 控制台建 Tunnel，Public Hostname 指向板子的局域网 IP：`http://192.168.x.x:80`
3. 手机流量打开 `https://<域名>`，CF 自动提供 HTTPS，Basic Auth 密码在传输层加密

注意：

- 板子必须在路由器上做**静态 IP 绑定**，否则 DHCP 租约一变隧道就断
- 公网暴露后默认密码 `ir@2026` 会被扫描爆破，**上线前先换密码和令牌**（见上节）
- ESP32 的 WebServer 是单连接同步处理，CF 边缘预连接可能造成偶发「点一下没反应」，再点一次即可，不是故障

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

当前占用：RAM 13.5%（44332/327680）、Flash 55.8%（1133878/2031616）。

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
| `IR_BTN_MAX` / `IR_BTN_NAME_MAX` | 全部设备共用的按键上限 40 / 名称长度上限 20 |
| `IR_DEV_MAX` / `IR_DEV_NAME_MAX` | 设备（遥控器）上限 8 / 设备名长度上限 16 |
| `GREE_TARGET_TEMP` | 格力预设温度，24℃ |
| `WDT_TIMEOUT_S` | 看门狗超时 30 秒，主循环卡死自动重启 |
| `WEB_PASS_DEFAULT` | Basic Auth 默认密码，首次启动写入 NVS（公网暴露前必换） |
| `WEB_TOKEN_DEFAULT` | 免密令牌默认值，首次启动写入 NVS，家人免密链接用（公网暴露前必换） |
| `FIRMWARE_VERSION` | 固件版本，日期格式，发布新固件必须递增 |

## 数据存储

按键保存在 NVS，命名空间 `irbtn`：

- `cnt`：按键数量
- `m<i>`：第 i 个按键的元信息（JSON 字符串：名称 `n`、键位 id `s`、类型 `k`、所属设备 `d`、协议索引 `p` 或载波频率 `f`、编码 `c`、位数 `b`、时序点数 `l`）
- `r<i>`：第 i 个按键的原始时序（二进制，2 字节/点，单位微秒）

`kind=0` 只存元信息（协议编码），`kind=1` 额外存原始时序。删除按键时后续项前移，两个 key 一起重写。`s` 为键位 id（如 `pwr`、`volp`），空串表示没绑定面板键位；`d` 是设备索引。

设备保存在 NVS，命名空间 `irdev`：`cnt`（设备数量）+ `d<i>`（JSON 字符串：名称 `n`、类型 `t`、码库组 `p`、空调品牌 `a`、空调状态 `ap`/`am`/`at`/`af`）。删除设备会连带删掉它的全部按键，并把后面设备的索引前移。

`p` 是码库组索引（`0xFF` 表示没用码库，按键全靠学），`a` 是空调品牌索引（`0xFF` 表示手学）。空调的型号变体（格力的 YAW1F / YBOFB / YX1FSF / Kelvinator、松下的 LKE…、LG 的 AKB…、TCL 的 TAC…）也是同一张品牌表里的追加条目，设备里存的仍然是 `a` 索引。码库和空调品牌的按键都不占 NVS，只在 Flash 里查表发码，所以从码库添加的设备不消耗按键配额。

旧固件升级上来时没有 `irdev` 数据，首次启动会自动创建 0 号设备「我的遥控」（自定义类型），老按键（没有 `d` 字段，默认 0）直接归到它名下。

鉴权信息保存在 NVS，命名空间 `web`：`pass`（Basic Auth 密码）、`token`（免密令牌）。首次启动缺失时分别用 `WEB_PASS_DEFAULT` / `WEB_TOKEN_DEFAULT` 写入。

## 源码结构

```
platformio.ini      编译配置（esp32c3-supermini / USB CDC / 双 OTA 分区 / 依赖）
partitions.csv      4MB Flash 双 OTA 分区表（nvs 0x9000 / ota_0 / ota_1 各 0x1F0000 / spiffs）
include/config.h    引脚、WiFi、NTP、设备/学码/存储上限、版本号
src/main.cpp        WiFi 连接与重连、NTP、看门狗、主循环
src/led.cpp         板载 LED 慢闪 / 快闪（非阻塞）
src/ir_codes.cpp    22 种内置协议发码 + 格力空调预设
src/ir_ac.cpp       空调内置品牌：按状态用 IRac 生成整帧
src/ir_presets.cpp  码库查询与发码（码表在 ir_presets_data.h，编译期常量）
src/ir_dev.cpp      设备 NVS 读写 + 各类型遥控器的键位布局表
src/ir_learn.cpp    接收学码状态机，输出解码结果与原始时序
src/ir_store.cpp    按键 NVS 读写（元信息 + 原始时序，含设备/键位归属）
src/web_ui.cpp      网页：设备列表 / 添加设备 / 仿真遥控器 / 学码 / 手动发码 / 状态
tools/gen_presets.py 从 irdb + Flipper-IRDB 生成码表（见文件头注释里的 clone 命令）
```

## 已知限制

- 只有能解码、且协议在内置 22 种表里的帧才提供「存为协议编码」，其余只能存原始时序
- C3 的 RMT 资源有限，发射与接收共用，WiFi 忙时偶发丢帧；学码时尽量远离路由器干扰
- 学到的一帧超过 `IR_RAW_MAX`（600 点）会被截断，重放可能不完整
- 设备上限 8 个、手学按键共 40 个（码库/空调品牌的按键不占这个配额），名称上限 20 字符
- NVS 分区只有 20KB，原始时序按键（每个最多 1.2KB）存不了太多；满了会提示保存失败。协议编码按键只占百来字节，几乎不占空间
- 键位 id 写进了按键，改布局表的 id 会让已学按键失去绑定（改 label/位置不受影响）；设备类型编号同样写进了 NVS，只能在末尾追加
- 码库只做了 NEC 系 / SAMSUNG / SONY 三种协议：遇到 RC5、RC6、Sharp、Panasonic、RCA、Aiwa 等协议的机型码组会被跳过，所以功放 / DVD / 相机等分类品牌偏少（当前码表：58 组 / 8 个类型 / 36 个品牌）；同一品牌多组码时只能靠「测试电源」逐个试，没有码组的型号只能学码
- 空调走 IRac 整帧生成，机型差异（尤其摆风、定时、特殊功能）可能对不上；格力 / 松下 / LG / TCL 可以换型号再建一台试，其它品牌对不上就改用学码
- 码库数据是第三方公开数据，准确性由上游决定；码表只写进固件，重新生成要 `python tools/gen_presets.py`（需要本地 clone 两个码库仓库，见脚本头注释）
