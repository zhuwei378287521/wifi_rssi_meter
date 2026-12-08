#include "status_led.h"

#include "config.h"

static inline void writeLed(int pin, bool on) {
  bool level = STATUS_LED_ACTIVE_LOW ? !on : on;
  digitalWrite(pin, level ? HIGH : LOW);
}

void statusLedBegin() {
  pinMode(STATUS_LED1_PIN, OUTPUT);
  pinMode(STATUS_LED2_PIN, OUTPUT);
  writeLed(STATUS_LED1_PIN, false);
  writeLed(STATUS_LED2_PIN, false);
}

void statusLedTick(uint32_t now, bool busy, bool hasData, bool bleConnected) {
  bool led1;
  if (busy) {
    led1 = (now / 120) % 2;     // 扫描 / 连接中：快闪
  } else if (hasData) {
    led1 = (now % 1000) < 60;   // 有读数：每秒心跳一下
  } else {
    led1 = (now % 2000) < 250;  // 没数据：慢闪
  }

  writeLed(STATUS_LED1_PIN, led1);
  writeLed(STATUS_LED2_PIN, bleConnected); // 蓝牙已连接常亮
}
