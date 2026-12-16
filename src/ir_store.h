#pragma once

#include <stdint.h>

#include "config.h"

// 键位 id 长度上限（见 ir_dev.h 的布局表）
#define IR_SLOT_LEN 12

// kind：0 = 内置协议编码，1 = 学到的原始时序
struct IrButton {
  char name[IR_BTN_NAME_MAX + 1];
  char slot[IR_SLOT_LEN];     // 绑定的键位 id，空串表示未绑定（渲染到「其他按键」）
  uint8_t kind;
  uint8_t dev;                // 所属设备索引
  uint8_t proto;              // kind=0：ir_codes.h 的协议索引
  uint64_t code;              // kind=0
  uint16_t bits;              // kind=0
  uint16_t freq;              // kind=1：载波 kHz
  uint16_t rawLen;            // kind=1
  uint16_t raw[IR_RAW_MAX];   // kind=1：微秒
};

void irStoreBegin();
int irStoreCount();

// 只读元信息（不读原始时序），用于列表展示
bool irStoreLoadMeta(int i, IrButton* out);
// 读完整按键（含原始时序）
bool irStoreLoad(int i, IrButton* out);
// 追加一个按键，已满返回 false
bool irStoreAdd(const IrButton* b);
// 删除第 i 个，后续项前移
bool irStoreRemove(int i);

// 统计某个设备下的按键数
int irStoreCountDev(uint8_t dev);
// 按 设备 + 键位 id 查找已绑定的按键索引，未找到返回 -1
int irStoreFindSlot(uint8_t dev, const char* slot);
// 删除某个设备下的全部按键
void irStoreRemoveDev(uint8_t dev);
// 设备被删除后，把其后设备的按键索引前移一位
void irStoreShiftDev(uint8_t removed);
