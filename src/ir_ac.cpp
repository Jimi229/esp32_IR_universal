#include <Arduino.h>
#include <IRac.h>
#include <IRremoteESP8266.h>
#include <esp_log.h>

#include "config.h"
#include "ir_ac.h"

static const char* TAG = "IrAc";

// 只放 IRac 支持、且国内常见的品牌；model 传 -1 用协议默认机型。
// parent >= 0 表示这是某个品牌下的型号变体（协议相同、型号位不同），
// 索引写进 NVS，只能在末尾追加。
struct AcBrandDef {
  const char* name;
  decode_type_t proto;
  int16_t model;
  int8_t parent;
};

static const AcBrandDef kAcBrands[] = {
    {"格力", GREE, -1, -1},
    {"美的", MIDEA, -1, -1},
    {"海尔", HAIER_AC, -1, -1},
    {"TCL", TCL112AC, -1, -1},
    {"日立", HITACHI_AC, -1, -1},
    {"三菱", MITSUBISHI_AC, -1, -1},
    {"大金", DAIKIN, -1, -1},
    {"东芝", TOSHIBA_AC, -1, -1},
    {"松下", PANASONIC_AC, -1, -1},
    {"科龙", KELON, -1, -1},
    {"LG", LG, -1, -1},
    {"三星", SAMSUNG_AC, -1, -1},
    // 格力在国内挂机里有多个型号位（老遥控器 YAP0F/YBOFB/YX1FSF…），
    // 库内只区分这几个型号，协议相同、只是 ModelA 位等不同
    {"格力 YAW1F", GREE, (int16_t)gree_ac_remote_model_t::YAW1F, 0},
    {"格力 YBOFB", GREE, (int16_t)gree_ac_remote_model_t::YBOFB, 0},
    {"格力 YX1FSF", GREE, (int16_t)gree_ac_remote_model_t::YX1FSF, 0},
    // 部分 YAP0F 遥控器在库里同时归到 Kelvinator 协议（16 字节状态）
    {"格力 Kelvinator", KELVINATOR, -1, 0},
    // TCL：两种遥控器型号
    {"TCL TAC09CHSD", TCL112AC, (int16_t)tcl_ac_remote_model_t::TAC09CHSD, 3},
    {"TCL GZ055BE1", TCL112AC, (int16_t)tcl_ac_remote_model_t::GZ055BE1, 3},
    // 松下：库内按遥控器型号区分（LKE/NKE/DKE/JKE/CKP/RKR）
    {"松下 LKE", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicLke, 8},
    {"松下 NKE", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicNke, 8},
    {"松下 DKE", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicDke, 8},
    {"松下 JKE", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicJke, 8},
    {"松下 CKP", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicCkp, 8},
    {"松下 RKR", PANASONIC_AC, (int16_t)panasonic_ac_remote_model_t::kPanasonicRkr, 8},
    // LG：28 位协议下几种遥控器版本
    {"LG GE6711A", LG, (int16_t)lg_ac_remote_model_t::GE6711AR2853M, 10},
    {"LG AKB75215403", LG, (int16_t)lg_ac_remote_model_t::AKB75215403, 10},
    {"LG AKB74955603", LG, (int16_t)lg_ac_remote_model_t::AKB74955603, 10},
    {"LG AKB73757604", LG, (int16_t)lg_ac_remote_model_t::AKB73757604, 10},
    {"LG LG6711A20083V", LG, (int16_t)lg_ac_remote_model_t::LG6711A20083V, 10},
};
static const int kAcBrandCount = sizeof(kAcBrands) / sizeof(kAcBrands[0]);

static const char* const kModeNames[] = {"自动", "制冷", "制热", "除湿", "送风"};
static const char* const kFanNames[] = {"自动", "低", "中", "高"};

static IRac s_rac(PIN_IR_LED);

int irAcBrandCount() { return kAcBrandCount; }

const char* irAcBrandName(int idx) {
  if (idx < 0 || idx >= kAcBrandCount) return "?";
  return kAcBrands[idx].name;
}

// 品牌列表只显示「本体」条目，型号变体挂在所属品牌下面
int irAcTopBrandCount() {
  int n = 0;
  for (int i = 0; i < kAcBrandCount; i++) {
    if (kAcBrands[i].parent < 0) n++;
  }
  return n;
}

const char* irAcTopBrandName(int n) {
  int i = irAcTopBrandIndex(n);
  return i < 0 ? "" : kAcBrands[i].name;
}

int irAcTopBrandIndex(int n) {
  int k = 0;
  for (int i = 0; i < kAcBrandCount; i++) {
    if (kAcBrands[i].parent >= 0) continue;
    if (k == n) return i;
    k++;
  }
  return -1;
}

// 该品牌可选的型号数（含本体自身，至少 1 个）
int irAcVariantCount(int brand) {
  if (brand < 0 || brand >= kAcBrandCount) return 0;
  int n = 1;
  for (int i = 0; i < kAcBrandCount; i++) {
    if (kAcBrands[i].parent == brand) n++;
  }
  return n;
}

// 第 n 个型号在 kAcBrands 里的索引：0 是品牌本体，后面是变体
int irAcVariantIndex(int brand, int n) {
  if (brand < 0 || brand >= kAcBrandCount || n < 0) return -1;
  if (n == 0) return brand;
  int k = 1;
  for (int i = 0; i < kAcBrandCount; i++) {
    if (kAcBrands[i].parent != brand) continue;
    if (k == n) return i;
    k++;
  }
  return -1;
}

void irAcStateDefault(IrAcState* s) {
  if (s == nullptr) return;
  s->power = 0;
  s->mode = 1;   // 制冷
  s->temp = 26;
  s->fan = 0;    // 自动
}

const char* irAcModeName(uint8_t mode) {
  if (mode >= sizeof(kModeNames) / sizeof(kModeNames[0])) return "?";
  return kModeNames[mode];
}

const char* irAcFanName(uint8_t fan) {
  if (fan >= sizeof(kFanNames) / sizeof(kFanNames[0])) return "?";
  return kFanNames[fan];
}

uint8_t irAcNextMode(uint8_t mode) { return (uint8_t)((mode + 1) % 5); }
uint8_t irAcNextFan(uint8_t fan) { return (uint8_t)((fan + 1) % 4); }

void irAcBegin() { ESP_LOGI(TAG, "空调内置品牌 %d 个（整帧生成）", kAcBrandCount); }

static stdAc::opmode_t modeEnum(uint8_t mode) {
  switch (mode) {
    case 0: return stdAc::opmode_t::kAuto;
    case 2: return stdAc::opmode_t::kHeat;
    case 3: return stdAc::opmode_t::kDry;
    case 4: return stdAc::opmode_t::kFan;
    default: return stdAc::opmode_t::kCool;
  }
}

static stdAc::fanspeed_t fanEnum(uint8_t fan) {
  switch (fan) {
    case 1: return stdAc::fanspeed_t::kLow;
    case 2: return stdAc::fanspeed_t::kMedium;
    case 3: return stdAc::fanspeed_t::kHigh;
    default: return stdAc::fanspeed_t::kAuto;
  }
}

bool irAcSend(int brand, const IrAcState& st) {
  if (brand < 0 || brand >= kAcBrandCount) return false;

  uint8_t temp = st.temp < 16 ? 16 : (st.temp > 30 ? 30 : st.temp);

  stdAc::state_t des;
  des.protocol = kAcBrands[brand].proto;
  des.model = kAcBrands[brand].model;
  des.power = st.power != 0;
  des.mode = des.power ? modeEnum(st.mode) : stdAc::opmode_t::kOff;
  des.degrees = temp;
  des.fanspeed = fanEnum(st.fan);
  des.celsius = true;

  bool ok = s_rac.sendAc(des);
  if (!ok) {
    ESP_LOGW(TAG, "发码失败：%s（协议 %d）", kAcBrands[brand].name, (int)des.protocol);
  }
  return ok;
}
