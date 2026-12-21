#pragma once
#include "Arduino.h"
class BluetoothSerial { public: bool begin(const char *); bool setPin(const char *); bool hasClient(); int available(); int read(); size_t print(const char *); };
