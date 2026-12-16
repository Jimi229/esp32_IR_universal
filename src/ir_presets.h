#pragma once

#include <stdint.h>

// 「码库」：一套完整的遥控器按键码，创建设备时整组套用，不用逐个学码。
// 数据由 tools/gen_presets.py 从公开码库生成到 ir_presets_data.h：
//   - irdb（public domain）
//   - Flipper-IRDB（社区码库，国产品牌覆盖更好）
// 只收录能映射到固件内置协议的码组：NEC 系、SAMSUNG、SONY（SIRC）。
struct IrPresetKey {
  const char* name;    // 按键名（来自码库，通常是英文）
  const char* slot;    // 绑定的键位 id（见 ir_dev.h 布局表），空串表示只作额外按键
  uint16_t protoType;  // decode_type_t（NEC / SAMSUNG / SONY …），运行时查成内置协议索引
  uint8_t bits;
  uint32_t code;
};

struct IrPresetSet {
  const char* brand;   // 品牌
  const char* label;   // 码组序号，如「第1组」
  uint16_t count;
  const IrPresetKey* keys;
  // 所属设备类型（IR_DEV_TYPE_*）。旧的生成数据没有这个字段，默认 0 = 电视
  uint8_t type;
};

int irPresetCount();
const IrPresetSet* irPresetGet(int idx);

// 品牌视角：同一品牌可能有多个候选码组，第 1 组不行再试第 2 组。
// 按设备类型分别成组，同一品牌在电视和机顶盒下各算一组。
int irPresetBrandCount(uint8_t type);
const char* irPresetBrandName(uint8_t type, int brandIdx);
int irPresetBrandSetCount(uint8_t type, int brandIdx);
// 该类型该品牌下第 n 个码组在总表里的索引，越界返回 -1
int irPresetBrandSet(uint8_t type, int brandIdx, int n);

// 找码组里绑定到该键位的按键索引，没有返回 -1
int irPresetFindSlot(const IrPresetSet* set, const char* slot);
// 按索引发码，失败返回 false
bool irPresetSend(const IrPresetSet* set, int keyIdx);
