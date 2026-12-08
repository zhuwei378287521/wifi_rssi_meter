#include "status_led.h"

#include <math.h>

#include "config.h"

// 呼吸灯：用 PWM 让 LED 渐亮渐暗，不同状态用不同呼吸速度区分。
// IO4 测量状态（快呼吸=忙碌 / 慢呼吸=有读数 / 中速=无数据），IO2 蓝牙连接常亮。

static void writeLed(int pin, uint8_t duty) {
  if (STATUS_LED_ACTIVE_LOW) duty = 255 - duty;
  analogWrite(pin, duty);
}

// 正弦呼吸波形，返回 0..255
static uint8_t breathe(uint32_t now, uint32_t period) {
  float ph = (float)(now % period) / (float)period;
  float v = (sinf(ph * 2.0f * 3.14159265f) + 1.0f) * 0.5f; // 0..1
  return (uint8_t)(v * 255.0f);
}

void statusLedBegin() {
  pinMode(STATUS_LED1_PIN, OUTPUT);
  pinMode(STATUS_LED2_PIN, OUTPUT);
  analogWriteResolution(STATUS_LED1_PIN, 8);
  analogWriteResolution(STATUS_LED2_PIN, 8);
  writeLed(STATUS_LED1_PIN, 0);
  writeLed(STATUS_LED2_PIN, 0);
}

void statusLedTick(uint32_t now, bool busy, bool hasData, bool bleConnected) {
  uint32_t period;
  if (busy)         period = 360;   // 忙碌：快速呼吸
  else if (hasData) period = 2200;  // 有读数：慢呼吸（心跳感）
  else              period = 1000;  // 无数据：中速呼吸

  writeLed(STATUS_LED1_PIN, breathe(now, period));
  writeLed(STATUS_LED2_PIN, bleConnected ? 255 : 0);
}
