#pragma once
#include "Arduino.h"
class Client {
public:
    virtual ~Client() {}
    virtual int available() = 0;
    virtual int read(uint8_t *buf, size_t size) = 0;
    virtual size_t write(const uint8_t *buf, size_t size) = 0;
    virtual void stop() = 0;
    virtual uint8_t connected() = 0;
    virtual operator bool() = 0;
};
