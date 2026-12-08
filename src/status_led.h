#pragma once

#include <Arduino.h>

// 两颗状态指示灯：IO4 测量状态，IO2 蓝牙连接
void statusLedBegin();
void statusLedTick(uint32_t now, bool busy, bool hasData, bool bleConnected);
