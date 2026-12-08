#pragma once
#include "Arduino.h"
struct TwoWire { void begin(int,int); void setTimeOut(int); void beginTransmission(int); int write(int); int endTransmission(); int requestFrom(uint8_t,uint8_t); int available(); int read(); }; extern TwoWire Wire;
