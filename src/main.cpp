#include <Arduino.h>
#include <WiFi.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <time.h>

#include "config.h"
#include "ir_ac.h"
#include "ir_codes.h"
#include "ir_dev.h"
#include "ir_learn.h"
#include "ir_store.h"
#include "led.h"
#include "web_ui.h"
#include "wifi_mgr.h"

static const char* TAG = "Main";

static bool s_wifiReady = false;
static bool s_ntpStarted = false;

static void ntpBegin() {
  configTime(0, 0, NTP_SERVER1, NTP_SERVER2);
  setenv("TZ", NTP_TZ, 1);
  tzset();
  s_ntpStarted = true;
  ESP_LOGI(TAG, "NTP 已启动：%s / %s", NTP_SERVER1, NTP_SERVER2);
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
  irDevBegin();
  irAcBegin();

  // 必须先初始化 WiFi（拉起 lwIP tcpip 任务，无凭据时顺便开配网热点），
  // 再启动 WebServer；否则 s_server.begin() 会因 tcpip 未就绪触发 Invalid mbox 断言。
  wifiMgrBegin();
  webBegin();
}

void loop() {
  esp_task_wdt_reset();

  wifiMgrPoll();

  bool conn = wifiMgrConnected();
  if (conn != s_wifiReady) {
    s_wifiReady = conn;
    if (conn && !s_ntpStarted) ntpBegin();
  }

  webHandle();
  irLearnPoll();
  ledTask();

  delay(2);
}
