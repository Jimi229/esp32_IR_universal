#include <Arduino.h>
#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <esp_log.h>
#include <ir_Gree.h>

#include "config.h"
#include "ir_codes.h"
#include "led.h"

static const char* TAG = "IrSend";

// 通用协议用 IRsend，格力空调整帧用 IRGreeAC（它不继承 IRsend，内部各持一个发射器）；
// 两个对象都绑在同一个发射脚上，各自占用一个 RMT 通道，交替发送互不影响。
static IRsend s_ir(PIN_IR_LED);
static IRGreeAC s_ac(PIN_IR_LED, gree_ac_remote_model_t::YAW1F);

struct ProtoDef {
  const char* name;
  decode_type_t type;
  uint16_t bits;  // 该协议的常用位数，仅作默认值
};

static const ProtoDef kProtos[] = {
    {"NEC",        NEC,        32},
    {"SAMSUNG",    SAMSUNG,    32},
    {"SONY",       SONY,       12},
    {"RC5",        RC5,         13},
    {"RC6",        RC6,         20},
    {"LG",         LG,          28},
    {"JVC",        JVC,         16},
    {"PANASONIC",  PANASONIC,   48},
    {"MITSUBISHI", MITSUBISHI,  16},
    {"SHARP",      SHARP,       15},
    {"DENON",      DENON,       15},
    {"DISH",       DISH,        16},
    {"SANYO",      SANYO_LC7461, 42},
    {"RCMM",       RCMM,        24},
    {"WHYNTER",    WHYNTER,     28},
    {"COOLIX",     COOLIX,      24},
    {"MIDEA",      MIDEA,       48},
    {"GREE",       GREE,        64},
    {"SHERWOOD",   SHERWOOD,    16},
    {"NIKAI",      NIKAI,       24},
    {"AIRWELL",    AIRWELL,     28},
    {"TECO",       TECO,        32},
};
static const int kProtoCount = sizeof(kProtos) / sizeof(kProtos[0]);

void irSendBegin() {
  s_ir.begin();
  s_ac.begin();
  s_ac.setModel(gree_ac_remote_model_t::YAW1F);
  ESP_LOGI(TAG, "红外发射初始化完成：GPIO%d，内置协议 %d 种", PIN_IR_LED, kProtoCount);
}

int irProtoCount() { return kProtoCount; }

const char* irProtoName(int idx) {
  if (idx < 0 || idx >= kProtoCount) return "?";
  return kProtos[idx].name;
}

uint16_t irProtoDefaultBits(int idx) {
  if (idx < 0 || idx >= kProtoCount) return 0;
  return kProtos[idx].bits;
}

int irProtoIndexByType(uint16_t decodeType) {
  for (int i = 0; i < kProtoCount; i++) {
    if ((uint16_t)kProtos[i].type == decodeType) return i;
  }
  return -1;
}

bool irSendProto(int idx, uint64_t code, uint16_t bits) {
  if (idx < 0 || idx >= kProtoCount) return false;
  if (bits == 0 || bits > 64) bits = kProtos[idx].bits;

  switch (idx) {
    case 0:  s_ir.sendNEC(code, bits, 1); break;
    case 1:  s_ir.sendSAMSUNG(code, bits, 1); break;
    case 2:  s_ir.sendSony(code, bits, 2); break;   // 索尼遥控器惯例连发 2 次
    case 3:  s_ir.sendRC5(code, bits, 1); break;
    case 4:  s_ir.sendRC6(code, bits, 1); break;
    case 5:  s_ir.sendLG(code, bits, 1); break;
    case 6:  s_ir.sendJVC(code, bits, 1); break;
    case 7:  s_ir.sendPanasonic64(code, bits, 1); break;
    case 8:  s_ir.sendMitsubishi(code, bits, 1); break;
    case 9:  s_ir.sendSharpRaw(code, bits, 1); break;
    case 10: s_ir.sendDenon(code, bits, 1); break;
    case 11: s_ir.sendDISH(code, bits, 1); break;
    case 12: s_ir.sendSanyoLC7461(code, bits, 1); break;
    case 13: s_ir.sendRCMM(code, bits, 1); break;
    case 14: s_ir.sendWhynter(code, bits, 1); break;
    case 15: s_ir.sendCOOLIX(code, bits, 1); break;
    case 16: s_ir.sendMidea(code, bits, 1); break;
    case 17: s_ir.sendGree(code, bits, 1); break;
    case 18: s_ir.sendSherwood(code, bits, 1); break;
    case 19: s_ir.sendNikai(code, bits, 1); break;
    case 20: s_ir.sendAirwell(code, bits, 1); break;
    case 21: s_ir.sendTeco(code, bits, 1); break;
    default: return false;
  }

  ledIrFlash();
  ESP_LOGI(TAG, "已发送 %s：0x%llX / %d bit", kProtos[idx].name,
           (unsigned long long)code, bits);
  return true;
}

bool irSendRawFrame(const uint16_t* data, uint16_t len, uint16_t freqKhz) {
  if (data == nullptr || len == 0) return false;
  if (freqKhz < 20 || freqKhz > 60) freqKhz = IR_LEARN_FREQ_KHZ;
  s_ir.sendRaw(data, len, freqKhz);
  ledIrFlash();
  ESP_LOGI(TAG, "已发送原始时序：%d 点 / %dkHz", len, freqKhz);
  return true;
}

bool irSendGreeAc(bool powerOn, uint8_t tempC) {
  // ModelA 位由型号决定，必须在 setPower 之前设好
  s_ac.setModel(gree_ac_remote_model_t::YAW1F);
  s_ac.setLight(true);
  s_ac.setSwingVertical(true, kGreeSwingAuto);

  s_ac.setPower(powerOn);
  s_ac.setMode(kGreeCool);
  s_ac.setTemp(tempC);
  s_ac.setFan(kGreeFanAuto);

  // 红外单向无回执，连发两次提高成功率
  for (int i = 0; i < 2; i++) {
    s_ac.send();
    delay(200);
  }

  ledIrFlash();
  ESP_LOGI(TAG, "已发送格力空调：%s 制冷 %d℃ 自动风（连发 2 次）",
           powerOn ? "开机" : "关机", tempC);
  return true;
}
