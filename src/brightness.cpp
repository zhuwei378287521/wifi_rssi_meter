#include "brightness.h"

#include "config.h"
#include "ring.h"

// ============================================================================
// brightness.cpp —— 亮度调节的具体实现
// ============================================================================

// 当前档位序号（0 = 最暗，BRIGHTNESS_LEVEL_COUNT-1 = 最亮）
static uint8_t sIndex = BRIGHTNESS_DEFAULT_INDEX;

// ----------------------------------------------------------------------------
// 初始化：设好引脚，并把灯带亮度设成默认档
// ----------------------------------------------------------------------------
void brightnessBegin() {
  // 低电平表示按下时用 INPUT_PULLUP（按键一端接 GND，另一端接 GPIO）
  pinMode(BRIGHTNESS_BUTTON_PIN, BRIGHTNESS_BUTTON_ACTIVE_LOW ? INPUT_PULLUP : INPUT);
  ringSetBrightness(BRIGHTNESS_LEVELS[sIndex]); // 应用上电默认档
}

// ----------------------------------------------------------------------------
// 每帧检测按键：短按一次，切到下一档（循环）
// ----------------------------------------------------------------------------
void brightnessTick(uint32_t now) {
  // 用 static 记录上一帧电平、电平变化时刻（跨多次调用保留），做 25ms 消抖
  static bool     prev    = HIGH;
  static uint32_t tChange = 0;

  bool v = digitalRead(BRIGHTNESS_BUTTON_PIN);

  // 消抖：电平没变，或距上次变化不足 25ms，直接忽略（机械按键会有抖动毛刺）
  if (v == prev || now - tChange < 25) return;
  tChange = now;
  prev = v;

  bool pressed = BRIGHTNESS_BUTTON_ACTIVE_LOW ? (v == LOW) : (v == HIGH);

  // 只在「松开沿」触发一次——这就是单击：按住多久都只算一次，松开才换档
  if (pressed) return;

  sIndex = (sIndex + 1) % BRIGHTNESS_LEVEL_COUNT; // 循环：到最亮后回到最暗
  ringSetBrightness(BRIGHTNESS_LEVELS[sIndex]);
  Serial.printf("[亮度] 第 %d/%d 档  %d/255\n",
                (int)sIndex + 1, (int)BRIGHTNESS_LEVEL_COUNT,
                (int)BRIGHTNESS_LEVELS[sIndex]);
}

// ----------------------------------------------------------------------------
// 查询当前亮度值 / 档位
// ----------------------------------------------------------------------------
uint8_t brightnessValue() { return BRIGHTNESS_LEVELS[sIndex]; }
uint8_t brightnessIndex()  { return sIndex; }
