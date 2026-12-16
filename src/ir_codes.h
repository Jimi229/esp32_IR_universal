#pragma once

#include <stdint.h>

// 内置协议码库的索引会写进 NVS，只能在末尾追加，不能调整已有顺序
int irProtoCount();
const char* irProtoName(int idx);
uint16_t irProtoDefaultBits(int idx);
// 按库内协议枚举值（decode_type_t）反查索引，未收录返回 -1
int irProtoIndexByType(uint16_t decodeType);

// 初始化红外发射（GPIO PIN_IR_LED）
void irSendBegin();

// 用内置协议发码；bits 传 0 表示用协议默认位数
bool irSendProto(int idx, uint64_t code, uint16_t bits);

// 重放学到的原始时序，data 单位为微秒，freqKhz 一般为 38
bool irSendRawFrame(const uint16_t* data, uint16_t len, uint16_t freqKhz);

// 格力空调预设：制冷定频开关机（红外无回执，内部连发 2 帧）
bool irSendGreeAc(bool powerOn, uint8_t tempC);
