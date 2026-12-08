// ESP32 + 24 x WS2812 环形 WiFi 信号强度检测器
//
// 模块划分：
//   meter     测量引擎（模式、扫描、RSSI、AP 列表）
//   ring      灯环渲染
//   status_led 两颗状态指示灯
//   ble_service 蓝牙 GATT 服务
//   console   串口命令与状态上报
//   button    按键

#include <Arduino.h>

#include "ble_service.h"
#include "button.h"
#include "console.h"
#include "meter.h"
#include "ring.h"
#include "status_led.h"

void setup() {
  Serial.begin(115200);
  delay(200);

  statusLedBegin();
  ringBegin();
  meterBegin();
  bleBegin();
  consoleBegin();
  buttonBegin();

  ringBootAnimation();

  Serial.printf("模式: %s\n", meterView().mode == MODE_SCAN ? "扫描" : "连接");
}

void loop() {
  uint32_t now = millis();

  consoleTick(now);
  buttonTick(now);
  bleTick(now);
  meterTick(now);

  MeterView view = meterView();
  ringRender(now, view);
  statusLedTick(now, view.scanning || view.connecting, view.valid, bleIsConnected());

  delay(15);
}
