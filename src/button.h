#pragma once

#include <Arduino.h>

// BOOT 键：短按切模式，长按立即重测
void buttonBegin();
void buttonTick(uint32_t now);
