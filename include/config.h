#pragma once

// ===== 引脚 =====
// GPIO4：红外发射，8050 低边驱动（GPIO4→220Ω→基极，5V→47Ω→LED→集电极）
#define PIN_IR_LED   4
// GPIO5：红外接收头（TSOP38238 等 38kHz）OUT 脚，VCC→3V3，GND→GND，
// 电源端建议 100Ω 串阻 + 0.1uF 去耦，否则容易收到电源噪声
#define PIN_IR_RECV  5

// ===== 板载 LED =====
#define PIN_LED          8
// 1=高电平点亮，0=低电平点亮
#define LED_ACTIVE_HIGH  0
#define LED_SLOW_MS      500   // 慢闪半周期（断网指示，1 秒一个周期）
#define LED_FAST_MS      80    // 快闪半周期（发送红外指示）
#define LED_IR_FLASH_MS  640UL // 发送红外后快闪时长

// ===== WiFi =====
#define WIFI_SSID   "Froad"
#define WIFI_PASS   "Froad@520"
// 0.25dBm/step → 78 = 19.5dBm（C3 陶瓷天线穿墙弱，必须开满）
#define WIFI_TX_POWER_RAW       78
#define WIFI_RETRY_INTERVAL_MS  15000UL

// ===== NTP 对时（用于日志时间戳）=====
#define NTP_SERVER1 "ntp.aliyun.com"
#define NTP_SERVER2 "pool.ntp.org"
#define NTP_TZ      "CST-8"           // 中国标准时间 UTC+8

// ===== 版本 =====
// 日期格式 YYYY.MM.DD，发布新固件时必须递增
#define FIRMWARE_VERSION  "2026.12.16"

// ===== 学码 =====
// AC 整帧较长（格力约 140 个时序点，大金可达 580），接收缓冲必须够大
#define IR_RECV_BUF         1024
// 点"开始学习"后等待按键的最长时间
#define IR_LEARN_TIMEOUT_MS 15000UL
// 单个按键最多保存的时序点数（NVS 中按 2 字节/点存二进制）
#define IR_RAW_MAX          600
// 学习结果的载波频率，接收头都是 38kHz，rawbuf 不带频率信息
#define IR_LEARN_FREQ_KHZ   38

// ===== 按键存储 =====
#define IR_BTN_MAX       20
#define IR_BTN_NAME_MAX  20

// ===== 空调内置预设 =====
#define GREE_TARGET_TEMP 24

// 看门狗：主循环超过该秒数未喂狗则重启
#define WDT_TIMEOUT_S 30

// ===== Web 鉴权 =====
// 用户名固定；密码首次启动写入 NVS，之后可在 /status 页面查看提示的默认值
#define WEB_AUTH_USER      "admin"
#define WEB_PASS_DEFAULT   "ir@2026"
