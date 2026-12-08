#pragma once

#include <Arduino.h>

#include "meter.h"

// 24 颗 WS2812 环的渲染
void ringBegin();
void ringBootAnimation();
void ringRender(uint32_t now, const MeterView &view);
