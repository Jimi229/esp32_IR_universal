#pragma once

#include <stdint.h>

// 空调品牌：用 IRremoteESP8266 自带的整帧协议按状态生成，不用逐个学码。
// 索引会写进 NVS（设备的 acBrand 字段），只能在末尾追加。
int irAcBrandCount();
const char* irAcBrandName(int idx);

// 品牌列表用：只列品牌本体，型号变体（如格力的 YBOFB / YX1FSF / Kelvinator）挂在品牌下
int irAcTopBrandCount();
const char* irAcTopBrandName(int n);
// 第 n 个品牌本体在品牌表里的索引，越界返回 -1
int irAcTopBrandIndex(int n);
// 该品牌可选型号数（含本体），以及第 n 个型号对应的 kAcBrands 索引
int irAcVariantCount(int brand);
int irAcVariantIndex(int brand, int n);

// 空调工作状态，存在设备记录里：点面板按钮只改这里，然后整帧重发
struct IrAcState {
  uint8_t power;  // 0 关，1 开
  uint8_t mode;   // 0 自动 1 制冷 2 制热 3 除湿 4 送风
  uint8_t temp;   // 16-30 ℃
  uint8_t fan;    // 0 自动 1 低 2 中 3 高
};

void irAcStateDefault(IrAcState* s);
const char* irAcModeName(uint8_t mode);
const char* irAcFanName(uint8_t fan);
// 模式 / 风速在 4、5 个取值间循环，面板上只有一个按钮
uint8_t irAcNextMode(uint8_t mode);
uint8_t irAcNextFan(uint8_t fan);

void irAcBegin();
// 按品牌 + 状态生成并发送整帧
bool irAcSend(int brand, const IrAcState& st);
