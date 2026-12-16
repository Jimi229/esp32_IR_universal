#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_log.h>

#include "config.h"
#include "ir_dev.h"
#include "ir_store.h"

static const char* TAG = "IrDev";
static const char* NS = "irdev";

// 设备元信息存 "d<i>"（JSON 字符串：名称 + 类型），按键里只记设备索引
static Preferences s_prefs;
static int s_count = 0;

// ===== 遥控器布局表 =====
// 键位 id 写进按键，改动会让已学按键失去绑定，只能新增或改 label/位置

static const IrSlotDef kTvSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"mute", "静音", 1, 3, 1, IR_SLOT_NORMAL},
    {"src", "信号源", 2, 1, 1, IR_SLOT_NORMAL},
    {"menu", "菜单", 2, 3, 1, IR_SLOT_NORMAL},
    {"up", "↑", 3, 2, 1, IR_SLOT_NORMAL},
    {"lt", "←", 4, 1, 1, IR_SLOT_NORMAL},
    {"ok", "确定", 4, 2, 1, IR_SLOT_OK},
    {"rt", "→", 4, 3, 1, IR_SLOT_NORMAL},
    {"dn", "↓", 5, 2, 1, IR_SLOT_NORMAL},
    {"home", "主页", 6, 1, 1, IR_SLOT_NORMAL},
    {"back", "返回", 6, 3, 1, IR_SLOT_NORMAL},
    {"volp", "音量+", 7, 1, 1, IR_SLOT_NORMAL},
    {"chp", "频道+", 7, 3, 1, IR_SLOT_NORMAL},
    {"volm", "音量-", 8, 1, 1, IR_SLOT_NORMAL},
    {"chm", "频道-", 8, 3, 1, IR_SLOT_NORMAL},
    {"1", "1", 9, 1, 1, IR_SLOT_NORMAL},
    {"2", "2", 9, 2, 1, IR_SLOT_NORMAL},
    {"3", "3", 9, 3, 1, IR_SLOT_NORMAL},
    {"4", "4", 10, 1, 1, IR_SLOT_NORMAL},
    {"5", "5", 10, 2, 1, IR_SLOT_NORMAL},
    {"6", "6", 10, 3, 1, IR_SLOT_NORMAL},
    {"7", "7", 11, 1, 1, IR_SLOT_NORMAL},
    {"8", "8", 11, 2, 1, IR_SLOT_NORMAL},
    {"9", "9", 11, 3, 1, IR_SLOT_NORMAL},
    {"0", "0", 12, 2, 1, IR_SLOT_NORMAL},
};

static const IrSlotDef kAcSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"mode", "模式", 1, 3, 1, IR_SLOT_NORMAL},
    {"tup", "温度+", 2, 1, 1, IR_SLOT_NORMAL},
    {"tdn", "温度-", 2, 3, 1, IR_SLOT_NORMAL},
    {"fan", "风速", 3, 1, 1, IR_SLOT_NORMAL},
    {"swing", "扫风", 3, 3, 1, IR_SLOT_NORMAL},
    {"timer", "定时", 4, 1, 1, IR_SLOT_NORMAL},
    {"sleep", "睡眠", 4, 3, 1, IR_SLOT_NORMAL},
};

static const IrSlotDef kFanSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"timer", "定时", 1, 3, 1, IR_SLOT_NORMAL},
    {"spd", "风速", 2, 1, 1, IR_SLOT_NORMAL},
    {"swing", "摇头", 2, 3, 1, IR_SLOT_NORMAL},
    {"mode", "模式", 3, 1, 1, IR_SLOT_NORMAL},
    {"nat", "自然风", 3, 3, 1, IR_SLOT_NORMAL},
};

static const IrSlotDef kLightSlots[] = {
    {"pwr", "开关", 1, 1, 1, IR_SLOT_PWR},
    {"night", "夜灯", 1, 3, 1, IR_SLOT_NORMAL},
    {"bup", "调亮", 2, 1, 1, IR_SLOT_NORMAL},
    {"bdn", "调暗", 2, 3, 1, IR_SLOT_NORMAL},
    {"warm", "暖光", 3, 1, 1, IR_SLOT_NORMAL},
    {"cool", "冷光", 3, 3, 1, IR_SLOT_NORMAL},
};

// 投影仪：电视布局去掉数字键，保留信号源 / 菜单 / 方向 / 音量
static const IrSlotDef kProjSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"mute", "静音", 1, 3, 1, IR_SLOT_NORMAL},
    {"src", "信号源", 2, 1, 1, IR_SLOT_NORMAL},
    {"menu", "菜单", 2, 3, 1, IR_SLOT_NORMAL},
    {"up", "↑", 3, 2, 1, IR_SLOT_NORMAL},
    {"lt", "←", 4, 1, 1, IR_SLOT_NORMAL},
    {"ok", "确定", 4, 2, 1, IR_SLOT_OK},
    {"rt", "→", 4, 3, 1, IR_SLOT_NORMAL},
    {"dn", "↓", 5, 2, 1, IR_SLOT_NORMAL},
    {"back", "返回", 6, 1, 1, IR_SLOT_NORMAL},
    {"home", "主页", 6, 3, 1, IR_SLOT_NORMAL},
    {"volm", "音量-", 7, 1, 1, IR_SLOT_NORMAL},
    {"volp", "音量+", 7, 3, 1, IR_SLOT_NORMAL},
};

// 功放 / DVD：播放控制 + 音量
static const IrSlotDef kMediaSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"eject", "出仓", 1, 3, 1, IR_SLOT_NORMAL},
    {"up", "↑", 2, 2, 1, IR_SLOT_NORMAL},
    {"lt", "←", 3, 1, 1, IR_SLOT_NORMAL},
    {"ok", "确定", 3, 2, 1, IR_SLOT_OK},
    {"rt", "→", 3, 3, 1, IR_SLOT_NORMAL},
    {"dn", "↓", 4, 2, 1, IR_SLOT_NORMAL},
    {"menu", "菜单", 5, 1, 1, IR_SLOT_NORMAL},
    {"back", "返回", 5, 3, 1, IR_SLOT_NORMAL},
    {"rew", "快退", 6, 1, 1, IR_SLOT_NORMAL},
    {"play", "播放暂停", 6, 2, 1, IR_SLOT_NORMAL},
    {"fwd", "快进", 6, 3, 1, IR_SLOT_NORMAL},
    {"prev", "上一曲", 7, 1, 1, IR_SLOT_NORMAL},
    {"stop", "停止", 7, 2, 1, IR_SLOT_NORMAL},
    {"next", "下一曲", 7, 3, 1, IR_SLOT_NORMAL},
    {"volm", "音量-", 8, 1, 1, IR_SLOT_NORMAL},
    {"mute", "静音", 8, 2, 1, IR_SLOT_NORMAL},
    {"volp", "音量+", 8, 3, 1, IR_SLOT_NORMAL},
    {"src", "信号源", 9, 1, 1, IR_SLOT_NORMAL},
    {"home", "主页", 9, 3, 1, IR_SLOT_NORMAL},
};

// 热水器
static const IrSlotDef kHeaterSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"mode", "模式", 1, 3, 1, IR_SLOT_NORMAL},
    {"tdn", "温度-", 2, 1, 1, IR_SLOT_NORMAL},
    {"tup", "温度+", 2, 3, 1, IR_SLOT_NORMAL},
    {"timer", "定时", 3, 1, 1, IR_SLOT_NORMAL},
    {"fast", "速热", 3, 3, 1, IR_SLOT_NORMAL},
};

// 空气净化器
static const IrSlotDef kAirSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"timer", "定时", 1, 3, 1, IR_SLOT_NORMAL},
    {"spd", "风速", 2, 1, 1, IR_SLOT_NORMAL},
    {"mode", "模式", 2, 3, 1, IR_SLOT_NORMAL},
    {"night", "睡眠", 3, 1, 1, IR_SLOT_NORMAL},
    {"light", "灯光", 3, 3, 1, IR_SLOT_NORMAL},
};

// 相机
static const IrSlotDef kCamSlots[] = {
    {"pwr", "电源", 1, 1, 1, IR_SLOT_PWR},
    {"mode", "模式", 1, 3, 1, IR_SLOT_NORMAL},
    {"up", "↑", 2, 2, 1, IR_SLOT_NORMAL},
    {"lt", "←", 3, 1, 1, IR_SLOT_NORMAL},
    {"ok", "确定", 3, 2, 1, IR_SLOT_OK},
    {"rt", "→", 3, 3, 1, IR_SLOT_NORMAL},
    {"dn", "↓", 4, 2, 1, IR_SLOT_NORMAL},
    {"shut", "快门", 5, 1, 1, IR_SLOT_NORMAL},
    {"play", "回放", 5, 3, 1, IR_SLOT_NORMAL},
    {"zfwd", "变焦+", 6, 1, 1, IR_SLOT_NORMAL},
    {"zbck", "变焦-", 6, 3, 1, IR_SLOT_NORMAL},
    {"menu", "菜单", 7, 1, 1, IR_SLOT_NORMAL},
    {"del", "删除", 7, 3, 1, IR_SLOT_NORMAL},
};

#define SLOT_COUNT(a) ((uint8_t)(sizeof(a) / sizeof((a)[0])))

static const IrLayout kLayouts[IR_DEV_TYPE_MAX] = {
    {"电视", 12, 3, SLOT_COUNT(kTvSlots), kTvSlots},
    {"空调", 4, 3, SLOT_COUNT(kAcSlots), kAcSlots},
    {"风扇", 3, 3, SLOT_COUNT(kFanSlots), kFanSlots},
    {"灯", 3, 3, SLOT_COUNT(kLightSlots), kLightSlots},
    {"自定义", 0, 3, 0, nullptr},
    {"机顶盒", 12, 3, SLOT_COUNT(kTvSlots), kTvSlots},
    {"盒子", 12, 3, SLOT_COUNT(kTvSlots), kTvSlots},
    {"投影仪", 7, 3, SLOT_COUNT(kProjSlots), kProjSlots},
    {"功放", 9, 3, SLOT_COUNT(kMediaSlots), kMediaSlots},
    {"DVD", 9, 3, SLOT_COUNT(kMediaSlots), kMediaSlots},
    {"热水器", 3, 3, SLOT_COUNT(kHeaterSlots), kHeaterSlots},
    {"空气净化器", 3, 3, SLOT_COUNT(kAirSlots), kAirSlots},
    {"相机", 7, 3, SLOT_COUNT(kCamSlots), kCamSlots},
};

static void keyOf(char* out, size_t n, int i) { snprintf(out, n, "d%d", i); }

static bool saveAt(int i, const IrDevice* d) {
  if (i < 0 || i >= IR_DEV_MAX || d == nullptr) return false;

  JsonDocument doc;
  doc["n"] = d->name;
  doc["t"] = d->type;
  doc["p"] = d->preset;
  doc["a"] = d->acBrand;
  doc["ap"] = d->acPower;
  doc["am"] = d->acMode;
  doc["at"] = d->acTemp;
  doc["af"] = d->acFan;

  String s;
  serializeJson(doc, s);
  char k[8];
  keyOf(k, sizeof(k), i);
  if (s_prefs.putString(k, s) == 0) {
    ESP_LOGE(TAG, "设备 %d 写入 NVS 失败", i);
    return false;
  }
  return true;
}

void irDevBegin() {
  if (!s_prefs.begin(NS, false)) {
    ESP_LOGE(TAG, "NVS 命名空间 %s 打开失败，设备无法保存", NS);
    s_count = 0;
    return;
  }

  int c = s_prefs.getInt("cnt", 0);
  if (c < 0 || c > IR_DEV_MAX) {
    ESP_LOGW(TAG, "NVS 中设备数量异常（%d），按 0 处理", c);
    c = 0;
  }
  s_count = c;

  // 首次启动（或从旧固件升级）时建一个自定义遥控器，
  // 旧按键没有设备字段，读出来默认就是 0 号设备，直接归到它名下
  if (s_count == 0) {
    IrDevice d;
    memset(&d, 0, sizeof(d));
    strlcpy(d.name, "我的遥控", sizeof(d.name));
    d.type = IR_DEV_TYPE_CUSTOM;
    d.preset = IR_DEV_NO_PRESET;
    d.acBrand = IR_DEV_NO_PRESET;
    if (saveAt(0, &d)) {
      s_count = 1;
      s_prefs.putInt("cnt", s_count);
      ESP_LOGW(TAG, "未发现设备，已创建设备 0「%s」", d.name);
    }
  }
  ESP_LOGI(TAG, "已加载 %d 个设备（上限 %d）", s_count, IR_DEV_MAX);
}

int irDevCount() { return s_count; }

bool irDevLoad(int i, IrDevice* out) {
  if (i < 0 || i >= s_count || out == nullptr) return false;

  char k[8];
  keyOf(k, sizeof(k), i);
  String s = s_prefs.getString(k, "");
  if (s.isEmpty()) {
    ESP_LOGW(TAG, "设备 %d 元信息缺失", i);
    return false;
  }

  JsonDocument doc;
  if (deserializeJson(doc, s) != DeserializationError::Ok) {
    ESP_LOGW(TAG, "设备 %d 元信息解析失败", i);
    return false;
  }

  strlcpy(out->name, doc["n"] | "", sizeof(out->name));
  out->type = doc["t"] | IR_DEV_TYPE_CUSTOM;
  if (out->type >= IR_DEV_TYPE_MAX) out->type = IR_DEV_TYPE_CUSTOM;

  int p = doc["p"] | -1;
  out->preset = (p < 0 || p > 254) ? IR_DEV_NO_PRESET : (uint8_t)p;
  int a = doc["a"] | -1;
  out->acBrand = (a < 0 || a > 254) ? IR_DEV_NO_PRESET : (uint8_t)a;
  out->acPower = doc["ap"] | 0;
  out->acMode = doc["am"] | 1;
  out->acTemp = doc["at"] | 26;
  out->acFan = doc["af"] | 0;
  return true;
}

bool irDevAdd(const char* name, uint8_t type) {
  if (s_count >= IR_DEV_MAX) {
    ESP_LOGW(TAG, "设备已达上限 %d，无法再新增", IR_DEV_MAX);
    return false;
  }
  if (name == nullptr || name[0] == '\0') return false;

  IrDevice d;
  memset(&d, 0, sizeof(d));
  strlcpy(d.name, name, sizeof(d.name));
  d.type = type < IR_DEV_TYPE_MAX ? type : IR_DEV_TYPE_CUSTOM;
  d.preset = IR_DEV_NO_PRESET;
  d.acBrand = IR_DEV_NO_PRESET;
  if (!saveAt(s_count, &d)) return false;

  s_count++;
  s_prefs.putInt("cnt", s_count);
  ESP_LOGI(TAG, "已添加设备 %d：%s（%s）", s_count - 1, d.name, irDevTypeName(d.type));
  return true;
}

bool irDevSave(int i, const IrDevice* d) {
  if (i < 0 || i >= s_count || d == nullptr) return false;
  return saveAt(i, d);
}

bool irDevRemove(int i) {
  if (i < 0 || i >= s_count) return false;

  // 先删掉该设备的按键，再把后面设备（及其按键）的下标前移
  irStoreRemoveDev((uint8_t)i);
  irStoreShiftDev((uint8_t)i);

  IrDevice d;
  for (int j = i; j < s_count - 1; j++) {
    if (irDevLoad(j + 1, &d)) saveAt(j, &d);
  }
  char k[8];
  keyOf(k, sizeof(k), s_count - 1);
  s_prefs.remove(k);
  s_count--;
  s_prefs.putInt("cnt", s_count);
  ESP_LOGI(TAG, "已删除设备 %d，剩余 %d 个", i, s_count);
  return true;
}

int irDevTypeCount() { return IR_DEV_TYPE_MAX; }

const char* irDevTypeName(uint8_t type) {
  if (type >= IR_DEV_TYPE_MAX) return "?";
  return kLayouts[type].name;
}

const IrLayout* irDevLayout(uint8_t type) {
  if (type >= IR_DEV_TYPE_MAX) return nullptr;
  return &kLayouts[type];
}

const IrSlotDef* irDevFindSlot(uint8_t type, const char* id) {
  const IrLayout* lay = irDevLayout(type);
  if (lay == nullptr || id == nullptr || id[0] == '\0') return nullptr;
  for (int i = 0; i < lay->count; i++) {
    if (strcmp(lay->slots[i].id, id) == 0) return &lay->slots[i];
  }
  return nullptr;
}
