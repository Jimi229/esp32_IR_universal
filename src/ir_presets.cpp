#include <Arduino.h>
#include <IRremoteESP8266.h>
#include <esp_log.h>

#include "ir_codes.h"
#include "ir_presets.h"
#include "ir_presets_data.h"

static const char* TAG = "IrPreset";

// 码表里存的是 decode_type_t，发码前查成 ir_codes 里的协议索引；
// 同一个协议连续发时不用重复查，缓存上一次的结果。
static uint16_t s_cachedType = 0xFFFF;
static int s_cachedIdx = -1;

static int protoIdxOf(uint16_t protoType) {
  if (protoType != s_cachedType) {
    s_cachedIdx = irProtoIndexByType(protoType);
    s_cachedType = protoType;
  }
  return s_cachedIdx;
}

int irPresetCount() { return (int)(sizeof(kPresetSets) / sizeof(kPresetSets[0])); }

const IrPresetSet* irPresetGet(int idx) {
  if (idx < 0 || idx >= irPresetCount()) return nullptr;
  return &kPresetSets[idx];
}

// 码表按「类型 + 品牌」连续存放，brandStart 返回该类型下第 brandIdx 个品牌在总表里的起始索引
static int brandStart(uint8_t type, int brandIdx) {
  if (brandIdx < 0) return -1;
  int n = 0;
  for (int i = 0; i < irPresetCount(); i++) {
    const IrPresetSet& s = kPresetSets[i];
    if (s.type != type) continue;
    // 该类型下第一次出现这个品牌才算一个新品牌
    bool first = true;
    for (int j = 0; j < i; j++) {
      if (kPresetSets[j].type == type && strcmp(kPresetSets[j].brand, s.brand) == 0) {
        first = false;
        break;
      }
    }
    if (first && n++ == brandIdx) return i;
  }
  return -1;
}

int irPresetBrandCount(uint8_t type) {
  int n = 0;
  for (int i = 0; i < irPresetCount(); i++) {
    const IrPresetSet& s = kPresetSets[i];
    if (s.type != type) continue;
    bool first = true;
    for (int j = 0; j < i; j++) {
      if (kPresetSets[j].type == type && strcmp(kPresetSets[j].brand, s.brand) == 0) {
        first = false;
        break;
      }
    }
    if (first) n++;
  }
  return n;
}

const char* irPresetBrandName(uint8_t type, int brandIdx) {
  int start = brandStart(type, brandIdx);
  return start < 0 ? "" : kPresetSets[start].brand;
}

int irPresetBrandSetCount(uint8_t type, int brandIdx) {
  int start = brandStart(type, brandIdx);
  if (start < 0) return 0;
  int n = 0;
  while (start + n < irPresetCount() && kPresetSets[start + n].type == type &&
         strcmp(kPresetSets[start + n].brand, kPresetSets[start].brand) == 0) {
    n++;
  }
  return n;
}

int irPresetBrandSet(uint8_t type, int brandIdx, int n) {
  int start = brandStart(type, brandIdx);
  if (start < 0 || n < 0) return -1;
  int idx = start + n;
  if (idx >= irPresetCount()) return -1;
  if (kPresetSets[idx].type != type) return -1;
  if (strcmp(kPresetSets[idx].brand, kPresetSets[start].brand) != 0) return -1;
  return idx;
}

int irPresetFindSlot(const IrPresetSet* set, const char* slot) {
  if (set == nullptr || slot == nullptr || slot[0] == '\0') return -1;
  for (int i = 0; i < set->count; i++) {
    if (strcmp(set->keys[i].slot, slot) == 0) return i;
  }
  return -1;
}

bool irPresetSend(const IrPresetSet* set, int keyIdx) {
  if (set == nullptr || keyIdx < 0 || keyIdx >= set->count) return false;
  const IrPresetKey& k = set->keys[keyIdx];
  int idx = protoIdxOf(k.protoType);
  if (idx < 0) {
    ESP_LOGW(TAG, "协议 %u 不在内置协议表里，无法发码（按键 %s）", k.protoType, k.name);
    return false;
  }
  return irSendProto(idx, k.code, k.bits);
}
