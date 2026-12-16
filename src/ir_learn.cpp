#include <Arduino.h>
#include <IRrecv.h>
#include <IRremoteESP8266.h>
#include <esp_log.h>

#include "config.h"
#include "ir_learn.h"

static const char* TAG = "IrLearn";

// 接收缓冲按点数计，AC 整帧需要 1024；save_buffer 打开后可重复取到同一帧
static IRrecv s_recv(PIN_IR_RECV, IR_RECV_BUF, 15, true);

static bool s_active = false;   // 正在等待按键
static bool s_done = false;     // 已收到一帧
static unsigned long s_startAt = 0;
static IrLearnResult s_res;

void irLearnBegin() {
  s_recv.enableIRIn();
  ESP_LOGI(TAG, "红外接收初始化完成：GPIO%d，缓冲 %d 点", PIN_IR_RECV, IR_RECV_BUF);
}

void irLearnStart() {
  s_res.valid = false;
  s_res.decoded = false;
  s_res.proto = 0;
  s_res.code = 0;
  s_res.bits = 0;
  s_res.freq = IR_LEARN_FREQ_KHZ;
  s_res.rawLen = 0;

  s_done = false;
  s_active = true;
  s_startAt = millis();
  s_recv.resume();
  ESP_LOGI(TAG, "开始学码，等待红外信号（最多 %lu ms）", (unsigned long)IR_LEARN_TIMEOUT_MS);
}

void irLearnCancel() {
  if (s_active) ESP_LOGI(TAG, "学码已取消");
  s_active = false;
  s_done = false;
}

bool irLearnActive() { return s_active && !s_done; }

bool irLearnDone() { return s_done; }

const IrLearnResult& irLearnResult() { return s_res; }

void irLearnPoll() {
  if (!s_active || s_done) return;

  if (millis() - s_startAt > IR_LEARN_TIMEOUT_MS) {
    s_active = false;
    ESP_LOGW(TAG, "学码超时，未收到红外信号");
    return;
  }

  decode_results r;
  if (!s_recv.decode(&r)) return;

  s_res.valid = true;
  s_res.decoded = (r.decode_type != UNKNOWN);
  s_res.proto = (uint16_t)r.decode_type;
  s_res.code = r.value;
  s_res.bits = r.bits;
  s_res.freq = IR_LEARN_FREQ_KHZ;

  // rawbuf[0] 是帧前的空闲间隔，发送时不需要，从下标 1 开始搬。
  // 每个 tick 为 kRawTick 微秒；超长帧按 IR_RAW_MAX 截断。
  uint16_t n = (r.rawlen > 0) ? (uint16_t)(r.rawlen - 1) : 0;
  if (n > IR_RAW_MAX) {
    ESP_LOGW(TAG, "原始时序 %d 点超过上限 %d，已截断", n, IR_RAW_MAX);
    n = IR_RAW_MAX;
  }
  for (uint16_t i = 0; i < n; i++) {
    s_res.raw[i] = (uint16_t)(r.rawbuf[i + 1] * kRawTick);
  }
  s_res.rawLen = n;

  s_done = true;
  s_active = false;
  s_recv.resume();

  ESP_LOGI(TAG, "收到红外信号：%s，%d 点原始时序", s_res.decoded ? "可解码" : "未识别协议",
           s_res.rawLen);
}
