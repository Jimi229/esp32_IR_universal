#include <Arduino.h>
#include <WiFi.h>

#include "config.h"
#include "led.h"

static unsigned long s_irFlashUntil = 0;  // 红外快闪结束时刻，0 表示无

static void ledWrite(bool on) {
#if LED_ACTIVE_HIGH
  digitalWrite(PIN_LED, on ? HIGH : LOW);
#else
  digitalWrite(PIN_LED, on ? LOW : HIGH);
#endif
}

void ledBegin() {
  pinMode(PIN_LED, OUTPUT);
  ledWrite(false);
}

void ledIrFlash() {
  s_irFlashUntil = millis() + LED_IR_FLASH_MS;
}

void ledTask() {
  unsigned long now = millis();

  // 红外快闪最优先，优先级最高但只持续 LED_IR_FLASH_MS
  if (s_irFlashUntil != 0 && (long)(now - s_irFlashUntil) < 0) {
    ledWrite(((now / LED_FAST_MS) & 1) == 0);
    return;
  }
  s_irFlashUntil = 0;

  // WiFi 未连接慢闪，已连接熄灭
  if (WiFi.status() == WL_CONNECTED) {
    ledWrite(false);
  } else {
    ledWrite(((now / LED_SLOW_MS) & 1) == 0);
  }
}
