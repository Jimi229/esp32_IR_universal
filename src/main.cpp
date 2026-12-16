#include <Arduino.h>
#include <WiFi.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <time.h>

#include "config.h"
#include "ir_codes.h"
#include "ir_learn.h"
#include "ir_store.h"
#include "led.h"
#include "web_ui.h"

static const char* TAG = "Main";

static bool s_wifiReady = false;
static unsigned long s_wifiRetryAt = 0;
static bool s_ntpStarted = false;

static void ntpBegin() {
  configTime(0, 0, NTP_SERVER1, NTP_SERVER2);
  setenv("TZ", NTP_TZ, 1);
  tzset();
  s_ntpStarted = true;
  ESP_LOGI(TAG, "NTP 已启动：%s / %s", NTP_SERVER1, NTP_SERVER2);
}

static void wifiBegin() {
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  ESP_LOGI(TAG, "WiFi STA MAC: %02X:%02X:%02X:%02X:%02X:%02X（如需 MAC 白名单用这个）",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  WiFi.mode(WIFI_STA);
  WiFi.setTxPower((wifi_power_t)WIFI_TX_POWER_RAW);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  s_wifiRetryAt = millis() + WIFI_RETRY_INTERVAL_MS;
  ESP_LOGI(TAG, "正在连接 WiFi：%s", WIFI_SSID);
}

static void wifiPoll() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!s_wifiReady) {
      s_wifiReady = true;
      ESP_LOGI(TAG, "WiFi 已连接：IP %s，RSSI %d dBm，网关 %s",
               WiFi.localIP().toString().c_str(), WiFi.RSSI(),
               WiFi.gatewayIP().toString().c_str());
      if (!s_ntpStarted) ntpBegin();
    }
    return;
  }

  // 掉线：清标记并安排重试
  if (s_wifiReady) {
    s_wifiReady = false;
    s_wifiRetryAt = millis() + WIFI_RETRY_INTERVAL_MS;
    ESP_LOGW(TAG, "WiFi 已断开，%lu ms 后重试", (unsigned long)WIFI_RETRY_INTERVAL_MS);
    return;
  }

  // 没连上：每隔固定间隔重新发起，不阻塞其他流程
  if ((long)(millis() - s_wifiRetryAt) >= 0) {
    s_wifiRetryAt = millis() + WIFI_RETRY_INTERVAL_MS;
    ESP_LOGW(TAG, "WiFi 仍未连上，重新发起连接");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  ESP_LOGI(TAG, "===== 万能红外遥控 %s =====", FIRMWARE_VERSION);

  // 看门狗：主循环卡死自动重启
  esp_task_wdt_init(WDT_TIMEOUT_S, true);
  esp_task_wdt_add(NULL);

  ledBegin();
  irSendBegin();
  irLearnBegin();
  irStoreBegin();

  wifiBegin();
  webBegin();
}

void loop() {
  esp_task_wdt_reset();

  wifiPoll();
  webHandle();
  irLearnPoll();
  ledTask();

  delay(2);
}
