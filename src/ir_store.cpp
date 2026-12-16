#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_log.h>

#include "config.h"
#include "ir_store.h"

static const char* TAG = "IrStore";
static const char* NS = "irbtn";

// 元信息存 "m<i>"（JSON 字符串），原始时序存 "r<i>"（二进制），
// 分开存是为了让单个 NVS 键保持短小。
static Preferences s_prefs;
static int s_count = 0;
// 删除时搬运用，避免在栈上放一份 1.2KB 的 IrButton
static IrButton s_scratch;

static void keyOf(char* out, size_t n, char prefix, int i) {
  snprintf(out, n, "%c%d", prefix, i);
}

void irStoreBegin() {
  if (!s_prefs.begin(NS, false)) {
    ESP_LOGE(TAG, "NVS 命名空间 %s 打开失败，按键无法保存", NS);
    s_count = 0;
    return;
  }
  int c = s_prefs.getInt("cnt", 0);
  if (c < 0 || c > IR_BTN_MAX) {
    ESP_LOGW(TAG, "NVS 中按键数量异常（%d），按 0 处理", c);
    c = 0;
  }
  s_count = c;
  ESP_LOGI(TAG, "已加载 %d 个按键（上限 %d）", s_count, IR_BTN_MAX);
}

int irStoreCount() { return s_count; }

bool irStoreLoadMeta(int i, IrButton* out) {
  if (i < 0 || i >= s_count || out == nullptr) return false;

  char k[8];
  keyOf(k, sizeof(k), 'm', i);
  String s = s_prefs.getString(k, "");
  if (s.isEmpty()) {
    ESP_LOGW(TAG, "按键 %d 元信息缺失", i);
    return false;
  }

  JsonDocument doc;
  if (deserializeJson(doc, s) != DeserializationError::Ok) {
    ESP_LOGW(TAG, "按键 %d 元信息解析失败", i);
    return false;
  }

  strlcpy(out->name, doc["n"] | "", sizeof(out->name));
  strlcpy(out->slot, doc["s"] | "", sizeof(out->slot));
  out->kind = doc["k"] | 0;
  out->dev = doc["d"] | 0;
  out->proto = doc["p"] | 0;
  out->code = doc["c"] | (uint64_t)0;
  out->bits = doc["b"] | 0;
  out->freq = doc["f"] | IR_LEARN_FREQ_KHZ;
  out->rawLen = doc["l"] | 0;
  return true;
}

bool irStoreLoad(int i, IrButton* out) {
  if (!irStoreLoadMeta(i, out)) return false;
  if (out->kind != 1) return true;

  char k[8];
  keyOf(k, sizeof(k), 'r', i);
  size_t got = s_prefs.getBytesLength(k);
  if (got == 0) {
    ESP_LOGW(TAG, "按键 %d 的原始时序缺失", i);
    out->rawLen = 0;
    return false;
  }

  // 实际长度以 NVS 为准，避免元信息与数据不一致
  size_t want = (size_t)out->rawLen * sizeof(uint16_t);
  size_t n = got < want ? got : want;
  if (n > sizeof(out->raw)) n = sizeof(out->raw);
  size_t r = s_prefs.getBytes(k, out->raw, n);
  out->rawLen = r / sizeof(uint16_t);
  return r > 0;
}

static bool saveAt(int i, const IrButton* b) {
  if (i < 0 || i >= IR_BTN_MAX || b == nullptr) return false;

  char k[8];
  JsonDocument doc;
  doc["n"] = b->name;
  doc["s"] = b->slot;
  doc["k"] = b->kind;
  doc["d"] = b->dev;
  doc["p"] = b->proto;
  doc["c"] = b->code;
  doc["b"] = b->bits;
  doc["f"] = b->freq;
  doc["l"] = b->kind == 1 ? b->rawLen : 0;

  String s;
  serializeJson(doc, s);
  keyOf(k, sizeof(k), 'm', i);
  if (s_prefs.putString(k, s) == 0) {
    ESP_LOGE(TAG, "按键 %d 元信息写入 NVS 失败", i);
    return false;
  }

  keyOf(k, sizeof(k), 'r', i);
  if (b->kind == 1 && b->rawLen > 0) {
    if (s_prefs.putBytes(k, b->raw, (size_t)b->rawLen * sizeof(uint16_t)) == 0) {
      ESP_LOGE(TAG, "按键 %d 原始时序写入 NVS 失败（%d 点）", i, b->rawLen);
      return false;
    }
  } else {
    s_prefs.remove(k);
  }
  return true;
}

bool irStoreAdd(const IrButton* b) {
  if (s_count >= IR_BTN_MAX) {
    ESP_LOGW(TAG, "按键已达上限 %d，无法再新增", IR_BTN_MAX);
    return false;
  }
  if (!saveAt(s_count, b)) return false;
  s_count++;
  s_prefs.putInt("cnt", s_count);
  ESP_LOGI(TAG, "已保存按键 %d：%s", s_count - 1, b->name);
  return true;
}

bool irStoreRemove(int i) {
  if (i < 0 || i >= s_count) return false;

  char k[8];
  for (int j = i; j < s_count - 1; j++) {
    if (!irStoreLoad(j + 1, &s_scratch)) {
      ESP_LOGW(TAG, "搬迁按键 %d → %d 时读取失败", j + 1, j);
    }
    saveAt(j, &s_scratch);
  }

  keyOf(k, sizeof(k), 'm', s_count - 1);
  s_prefs.remove(k);
  keyOf(k, sizeof(k), 'r', s_count - 1);
  s_prefs.remove(k);
  s_count--;
  s_prefs.putInt("cnt", s_count);
  ESP_LOGI(TAG, "已删除按键 %d，剩余 %d 个", i, s_count);
  return true;
}

int irStoreCountDev(uint8_t dev) {
  int n = 0;
  for (int i = 0; i < s_count; i++) {
    if (!irStoreLoadMeta(i, &s_scratch)) continue;
    if (s_scratch.dev == dev) n++;
  }
  return n;
}

int irStoreFindSlot(uint8_t dev, const char* slot) {
  if (slot == nullptr || slot[0] == '\0') return -1;
  for (int i = 0; i < s_count; i++) {
    if (!irStoreLoadMeta(i, &s_scratch)) continue;
    if (s_scratch.dev == dev && strcmp(s_scratch.slot, slot) == 0) return i;
  }
  return -1;
}

void irStoreRemoveDev(uint8_t dev) {
  // 从尾部往前删，前面项的下标不受影响
  for (int i = s_count - 1; i >= 0; i--) {
    if (!irStoreLoadMeta(i, &s_scratch)) continue;
    if (s_scratch.dev == dev) irStoreRemove(i);
  }
}

void irStoreShiftDev(uint8_t removed) {
  for (int i = 0; i < s_count; i++) {
    // 必须读全（含原始时序）：saveAt 会把 raw 一起重写，只读元信息会写回垃圾数据
    if (!irStoreLoad(i, &s_scratch)) continue;
    if (s_scratch.dev > removed) {
      s_scratch.dev--;
      saveAt(i, &s_scratch);
    }
  }
}
