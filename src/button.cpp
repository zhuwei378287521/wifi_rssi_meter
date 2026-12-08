#include "button.h"

#include "config.h"
#include "meter.h"

void buttonBegin() {
  pinMode(BUTTON_PIN, BUTTON_ACTIVE_LOW ? INPUT_PULLUP : INPUT);
}

void buttonTick(uint32_t now) {
  static bool prev = HIGH;
  static uint32_t tChange = 0;
  static uint32_t tDown = 0;

  bool v = digitalRead(BUTTON_PIN);
  if (v == prev || now - tChange < 25) return;
  tChange = now;
  prev = v;

  bool pressed = BUTTON_ACTIVE_LOW ? (v == LOW) : (v == HIGH);
  if (pressed) {
    tDown = now;
    return;
  }

  if (now - tDown >= 800) {
    Serial.println("[长按] 重新测量");
    meterRescan();
  } else {
    MeterMode next = (meterView().mode == MODE_SCAN) ? MODE_STA : MODE_SCAN;
    meterSetMode(next);
    Serial.printf("[按键] 模式 -> %s\n", next == MODE_SCAN ? "扫描" : "连接");
  }
}
