#pragma once
// Host stub: sirf syntax-check / pure-logic test ke liye (asli Arduino core nahi).
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <stdarg.h>
#define HIGH 1
#define LOW 0
#define OUTPUT 1
unsigned long millis();
void delay(unsigned long);
void delayMicroseconds(unsigned int);
void pinMode(int, int);
void digitalWrite(int, int);
struct SerialClass { void begin(int); void println(const char *); };
extern SerialClass Serial;
struct EspClass { uint64_t getEfuseMac(); };
extern EspClass ESP;
class IPAddress {
public:
    IPAddress() : v_(0) {}
    IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : v_(a | (b << 8) | (c << 16) | ((uint32_t)d << 24)) {}
    IPAddress(uint32_t a) : v_(a) {}
    operator uint32_t() const { return v_; }
    uint8_t operator[](int i) const { return (v_ >> (8 * i)) & 0xFF; }
    bool fromString(const char *s) { unsigned a, b, c, d; if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false; v_ = a | (b << 8) | (c << 16) | ((uint32_t)d << 24); return true; }
    bool operator==(const IPAddress &o) const { return v_ == o.v_; }
    bool operator!=(const IPAddress &o) const { return v_ != o.v_; }
private:
    uint32_t v_;
};
