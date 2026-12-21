#pragma once
#include "Arduino.h"
class Preferences {
public:
    bool begin(const char *, bool); bool clear(); void end() {}
    size_t getString(const char *, char *, size_t); size_t putString(const char *, const char *);
    uint8_t getUChar(const char *, uint8_t); size_t putUChar(const char *, uint8_t);
    uint16_t getUShort(const char *, uint16_t); size_t putUShort(const char *, uint16_t);
    int32_t getInt(const char *, int32_t); size_t putInt(const char *, int32_t);
};
