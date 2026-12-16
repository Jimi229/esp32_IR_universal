#pragma once

#include <stdint.h>

#include "config.h"

// 一次学习的结果。raw 是从接收头抓到的完整时序，单位微秒，
// 解码失败（decoded=false）时仍可用它原样重放。
struct IrLearnResult {
  bool valid;
  bool decoded;               // 是否是库内能识别的协议
  uint16_t proto;             // decode_type_t 枚举值，decoded 时有效
  uint64_t code;
  uint16_t bits;
  uint16_t freq;              // 载波 kHz
  uint16_t rawLen;
  uint16_t raw[IR_RAW_MAX];
};

void irLearnBegin();
// 开始等待按键，上一次结果被清空
void irLearnStart();
void irLearnCancel();
// 是否正在等待按键（含还没超时）
bool irLearnActive();
// 是否已收到一帧
bool irLearnDone();
const IrLearnResult& irLearnResult();
// 需在主循环中持续调用
void irLearnPoll();
