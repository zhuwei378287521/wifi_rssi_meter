#include "status_led.h"

#include <math.h>

#include "config.h"

// ============================================================================
// status_led.cpp —— 呼吸灯的具体实现
// ============================================================================

// ----------------------------------------------------------------------------
// 向某颗状态灯写入 PWM 占空比（0~255）
// ----------------------------------------------------------------------------
// 内部统一按「高电平点亮」写；如果这颗灯是低电平点亮（共阳接法），
// 这里把占空比取反一次，调用方就不用关心极性了。
static void writeLed(int pin, uint8_t duty) {
  if (STATUS_LED_ACTIVE_LOW) duty = 255 - duty; // 低电平点亮 -> 反转
  analogWrite(pin, duty);
}

// ----------------------------------------------------------------------------
// 呼吸波形：根据当前时间和周期，算出一个 0~255 的亮度值
// ----------------------------------------------------------------------------
// 用正弦波做「渐亮 -> 渐暗 -> 渐亮」的循环。period 越小呼吸越快。
// 取 (sin+1)/2 把 -1~1 的正弦映射到 0~1，再乘 255 得到亮度。
static uint8_t breathe(uint32_t now, uint32_t period) {
  float ph = (float)(now % period) / (float)period; // 0~1 的相位（周期内进度）
  float v = (sinf(ph * 2.0f * 3.14159265f) + 1.0f) * 0.5f; // 0~1 正弦波形
  return (uint8_t)(v * 255.0f);
}

// ----------------------------------------------------------------------------
// 初始化两颗状态灯
// ----------------------------------------------------------------------------
void statusLedBegin() {
  pinMode(STATUS_LED1_PIN, OUTPUT);
  pinMode(STATUS_LED2_PIN, OUTPUT);
  // ESP32 的 analogWrite 默认分辨率较低，这里把这两颗灯都设成 8 位（0~255），
  // 呼吸过渡才细腻。注意 Arduino core 3.x 的签名是 analogWriteResolution(pin, bits)。
  analogWriteResolution(STATUS_LED1_PIN, 8);
  analogWriteResolution(STATUS_LED2_PIN, 8);
  writeLed(STATUS_LED1_PIN, 0); // 初始熄灭
  writeLed(STATUS_LED2_PIN, 0);
}

// ----------------------------------------------------------------------------
// 每帧更新两颗灯
// ----------------------------------------------------------------------------
void statusLedTick(uint32_t now, bool busy, bool hasData, bool connected) {
  // IO4：根据状态选一个呼吸周期（毫秒），越小越快
  uint32_t period;
  if (busy)         period = 360;   // 连接中：快速呼吸，表示「在忙」
  else if (hasData) period = 2200;  // 已连接：慢呼吸，像心跳，表示「稳定工作」
  else              period = 1000;  // 未配置：中速呼吸，表示「等待配置」

  writeLed(STATUS_LED1_PIN, breathe(now, period));
  writeLed(STATUS_LED2_PIN, connected ? 255 : 0); // IO2：已连接常亮
}
