#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_log.h>

#include "config.h"
#include "wifi_mgr.h"

static const char* TAG = "Wifi";
static const char* NS = "wifi";

struct WifiCred {
  String ssid;
  String pass;
};

static Preferences s_prefs;
static WifiCred s_cred[WIFI_CRED_MAX];
static int s_count = 0;
// 每轮优先尝试的索引（上次连接成功的那组）
static int s_prefer = 0;

static bool s_connected = false;
static bool s_portal = false;
static DNSServer s_dns;
static String s_apSsid;

// 单次尝试状态：s_tryIdx>=0 表示正在连接该索引
static int s_tryIdx = -1;
static unsigned long s_deadline = 0;
static unsigned long s_nextAt = 0;
static bool s_tried[WIFI_CRED_MAX];

static void loadCreds() {
  s_count = s_prefs.getInt("cnt", 0);
  if (s_count < 0 || s_count > WIFI_CRED_MAX) {
    ESP_LOGW(TAG, "NVS 中 WiFi 凭据数量异常（%d），按 0 处理", s_count);
    s_count = 0;
  }
  for (int i = 0; i < s_count; i++) {
    char k[8];
    snprintf(k, sizeof(k), "s%d", i);
    s_cred[i].ssid = s_prefs.getString(k, "");
    snprintf(k, sizeof(k), "p%d", i);
    s_cred[i].pass = s_prefs.getString(k, "");
  }

  // 优先尝试上次连接成功的那组
  String last = s_prefs.getString("last", "");
  s_prefer = 0;
  for (int i = 0; i < s_count; i++) {
    if (s_cred[i].ssid == last) {
      s_prefer = i;
      break;
    }
  }
  ESP_LOGI(TAG, "已加载 %d 组 WiFi 凭据，优先尝试：%s", s_count,
           s_count > 0 ? s_cred[s_prefer].ssid.c_str() : "无");
}

static void saveCreds() {
  s_prefs.putInt("cnt", s_count);
  for (int i = 0; i < s_count; i++) {
    char k[8];
    snprintf(k, sizeof(k), "s%d", i);
    s_prefs.putString(k, s_cred[i].ssid);
    snprintf(k, sizeof(k), "p%d", i);
    s_prefs.putString(k, s_cred[i].pass);
  }
  for (int i = s_count; i < WIFI_CRED_MAX; i++) {
    char k[8];
    snprintf(k, sizeof(k), "s%d", i);
    s_prefs.remove(k);
    snprintf(k, sizeof(k), "p%d", i);
    s_prefs.remove(k);
  }
}

static void startPortal() {
  if (s_portal) return;

  uint8_t mac[6] = {0};
  WiFi.macAddress(mac);
  char buf[20];
  snprintf(buf, sizeof(buf), "esp32-ir-%02x%02x", mac[4], mac[5]);
  s_apSsid = buf;

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                    IPAddress(255, 255, 255, 0));
  WiFi.softAP(s_apSsid.c_str(), nullptr, 1, false, 4);
  // 手机连上热点后访问任意地址都跳到配置页
  s_dns.start(53, "*", WiFi.softAPIP());
  s_portal = true;

  ESP_LOGI(TAG, "配网热点已开启：%s（无密码），配置页 http://192.168.4.1/",
           s_apSsid.c_str());
}

static void stopPortal() {
  if (!s_portal) return;
  s_dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  s_portal = false;
  ESP_LOGI(TAG, "配网热点已关闭");
}

static void resetRound() {
  memset(s_tried, 0, sizeof(s_tried));
  s_tryIdx = -1;
  s_nextAt = millis() + WIFI_RETRY_INTERVAL_MS;
}

static void startAttempt(int idx) {
  s_tryIdx = idx;
  s_tried[idx] = true;
  WiFi.mode(s_portal ? WIFI_AP_STA : WIFI_STA);
  WiFi.setTxPower((wifi_power_t)WIFI_TX_POWER_RAW);
  WiFi.begin(s_cred[idx].ssid.c_str(), s_cred[idx].pass.c_str());
  s_deadline = millis() + WIFI_CONNECT_TIMEOUT_MS;
  ESP_LOGI(TAG, "尝试连接 WiFi：%s", s_cred[idx].ssid.c_str());
}

static int nextCandidate() {
  for (int k = 0; k < s_count; k++) {
    int i = (s_prefer + k) % s_count;
    if (!s_tried[i]) return i;
  }
  return -1;
}

static void onConnected() {
  s_connected = true;
  s_tryIdx = -1;
  s_nextAt = 0;
  memset(s_tried, 0, sizeof(s_tried));

  if (s_portal) stopPortal();

  String ssid = WiFi.SSID();
  ESP_LOGI(TAG, "WiFi 已连接：%s，IP %s，RSSI %d dBm", ssid.c_str(),
           WiFi.localIP().toString().c_str(), WiFi.RSSI());

  for (int i = 0; i < s_count; i++) {
    if (s_cred[i].ssid == ssid) {
      s_prefer = i;
      break;
    }
  }
  // 记住最后连接成功的网络，下次上电优先连它
  if (s_prefs.getString("last", "") != ssid) {
    s_prefs.putString("last", ssid);
    ESP_LOGI(TAG, "已记录优先网络：%s", ssid.c_str());
  }
}

void wifiMgrBegin() {
  if (!s_prefs.begin(NS, false)) {
    ESP_LOGE(TAG, "NVS 命名空间 %s 打开失败，WiFi 凭据无法保存", NS);
    s_count = 0;
  } else {
    loadCreds();
  }

  // 凭据只由本模块管理，不让 WiFi 库再往 NVS 写一份
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower((wifi_power_t)WIFI_TX_POWER_RAW);

  // 必须在 mode() 之后读 MAC，否则拿到的是全 0
  uint8_t mac[6] = {0};
  WiFi.macAddress(mac);
  ESP_LOGI(TAG, "WiFi MAC: %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1],
           mac[2], mac[3], mac[4], mac[5]);

  if (s_count == 0) {
    ESP_LOGW(TAG, "NVS 里没有 WiFi 凭据，直接开启热点配网");
    startPortal();
    return;
  }

  memset(s_tried, 0, sizeof(s_tried));
  s_tryIdx = -1;
  s_nextAt = millis();
}

void wifiMgrPoll() {
  if (s_portal) s_dns.processNextRequest();

  if (WiFi.status() == WL_CONNECTED) {
    if (!s_connected) onConnected();
    return;
  }

  if (s_connected) {
    s_connected = false;
    ESP_LOGW(TAG, "WiFi 已断开，重新开始连接");
    resetRound();
    s_nextAt = millis();
    return;
  }

  if (s_count == 0) return;

  unsigned long now = millis();

  if (s_tryIdx >= 0) {
    if ((long)(now - s_deadline) < 0) return;
    ESP_LOGW(TAG, "连接 %s 超时", s_cred[s_tryIdx].ssid.c_str());
    WiFi.disconnect(false);
    s_tryIdx = -1;
    s_nextAt = now + WIFI_RETRY_INTERVAL_MS;
  }

  if ((long)(now - s_nextAt) < 0) return;

  int idx = nextCandidate();
  if (idx < 0) {
    // 一轮全部失败：开热点配网，之后仍然继续轮询重试
    if (!s_portal) {
      ESP_LOGW(TAG, "已保存的 WiFi 都连不上，开启热点配网");
      startPortal();
    }
    resetRound();
    return;
  }
  startAttempt(idx);
}

bool wifiMgrConnected() { return s_connected; }

bool wifiMgrPortalActive() { return s_portal; }

const char* wifiMgrPortalSSID() { return s_apSsid.c_str(); }

int wifiMgrCredCount() { return s_count; }

const char* wifiMgrCredSSID(int i) {
  if (i < 0 || i >= s_count) return "";
  return s_cred[i].ssid.c_str();
}

bool wifiMgrCredAdd(const char* ssid, const char* password) {
  if (ssid == nullptr || ssid[0] == '\0') return false;

  String name(ssid);
  int idx = -1;
  for (int i = 0; i < s_count; i++) {
    if (s_cred[i].ssid == name) {
      idx = i;
      break;
    }
  }
  if (idx < 0) {
    // 满了就覆盖最后一组
    if (s_count < WIFI_CRED_MAX) {
      idx = s_count++;
    } else {
      idx = WIFI_CRED_MAX - 1;
    }
  }

  s_cred[idx].ssid = name;
  s_cred[idx].pass = password != nullptr ? password : "";
  saveCreds();

  // 下次连接先试这组
  s_prefer = idx;
  memset(s_tried, 0, sizeof(s_tried));
  s_tryIdx = -1;
  s_nextAt = millis();

  ESP_LOGI(TAG, "已保存 WiFi：%s（共 %d 组）", name.c_str(), s_count);
  return true;
}

bool wifiMgrCredRemove(const char* ssid) {
  if (ssid == nullptr) return false;

  for (int i = 0; i < s_count; i++) {
    if (s_cred[i].ssid != ssid) continue;

    for (int j = i; j < s_count - 1; j++) s_cred[j] = s_cred[j + 1];
    s_count--;
    s_cred[s_count].ssid = "";
    s_cred[s_count].pass = "";
    if (s_prefer >= s_count) s_prefer = 0;
    saveCreds();

    if (s_prefs.getString("last", "") == ssid) s_prefs.remove("last");
    memset(s_tried, 0, sizeof(s_tried));
    ESP_LOGI(TAG, "已删除 WiFi：%s（剩余 %d 组）", ssid, s_count);
    return true;
  }
  return false;
}

void wifiMgrRequestReconnect() {
  memset(s_tried, 0, sizeof(s_tried));
  s_tryIdx = -1;
  s_nextAt = millis();
}
