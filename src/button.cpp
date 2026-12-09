#include "button.h"

#include "config.h"

// ============================================================================
// button.cpp —— 按键检测的具体实现
// ============================================================================

// 回调函数指针：外部注册，按键事件发生时调用（为空则不处理）
static void (*sShort)(void) = nullptr;
static void (*sLong)(void)  = nullptr;

// ----------------------------------------------------------------------------
// 初始化：把按键引脚设为输入（带内部上拉，因为按键按下是接地）
// ----------------------------------------------------------------------------
void buttonBegin() {
  // 低电平表示按下时用 INPUT_PULLUP（按键一端接 GND，另一端接 GPIO，
  // 松开时被内部上拉电阻拉到高电平，按下时被拉到低电平）
  pinMode(BUTTON_PIN, BUTTON_ACTIVE_LOW ? INPUT_PULLUP : INPUT);
}

void buttonSetShortPress(void (*handler)()) { sShort = handler; }
void buttonSetLongPress(void (*handler)())  { sLong  = handler; }

// ----------------------------------------------------------------------------
// 每帧检测按键
// ----------------------------------------------------------------------------
void buttonTick(uint32_t now) {
  // 用 static 记录上一帧的电平、电平变化时刻、按下时刻（跨多次调用保留）
  static bool     prev    = HIGH;
  static uint32_t tChange = 0;
  static uint32_t tDown   = 0;

  bool v = digitalRead(BUTTON_PIN);

  // 消抖：电平没变，或距上次变化不足 25ms，直接忽略（机械按键会有抖动毛刺）
  if (v == prev || now - tChange < 25) return;
  tChange = now; // 记录本次电平变化时刻
  prev = v;

  bool pressed = BUTTON_ACTIVE_LOW ? (v == LOW) : (v == HIGH);

  if (pressed) {
    // 按下沿：记录按下时刻，等待松开
    tDown = now;
    return;
  }

  // 松开沿：根据按住时长判断是长按还是短按
  if (now - tDown >= 800) {
    if (sLong) sLong();   // 按住 >= 800ms：长按
  } else {
    if (sShort) sShort(); // 快速松开：短按
  }
}
