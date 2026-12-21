// Host-side implementations of the stub APIs (test ke liye).
#include "Arduino.h"
#include "Preferences.h"
#include "BluetoothSerial.h"
#include "esp_system.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <map>
#include <string>

unsigned long g_ms = 100000;
unsigned long millis() { return g_ms; }
void delay(unsigned long d) { g_ms += d; }
void delayMicroseconds(unsigned int) {}
void pinMode(int, int) {}
void digitalWrite(int, int) {}
SerialClass Serial;
void SerialClass::begin(int) {}
void SerialClass::println(const char *) {}
EspClass ESP;
uint64_t EspClass::getEfuseMac() { return 0x112233445566ULL; }

static std::map<std::string, std::string> g_nvs;
bool Preferences::begin(const char *, bool) { return true; }
bool Preferences::clear() { g_nvs.clear(); return true; }
size_t Preferences::getString(const char *k, char *v, size_t n) { auto it = g_nvs.find(k); if (it == g_nvs.end()) return 0; strncpy(v, it->second.c_str(), n - 1); v[n - 1] = 0; return it->second.size(); }
size_t Preferences::putString(const char *k, const char *v) { g_nvs[k] = v; return strlen(v); }
uint8_t Preferences::getUChar(const char *k, uint8_t d) { auto it = g_nvs.find(k); return it == g_nvs.end() ? d : (uint8_t)atoi(it->second.c_str()); }
size_t Preferences::putUChar(const char *k, uint8_t v) { g_nvs[k] = std::to_string(v); return 1; }
uint16_t Preferences::getUShort(const char *k, uint16_t d) { auto it = g_nvs.find(k); return it == g_nvs.end() ? d : (uint16_t)atoi(it->second.c_str()); }
size_t Preferences::putUShort(const char *k, uint16_t v) { g_nvs[k] = std::to_string(v); return 2; }
int32_t Preferences::getInt(const char *k, int32_t d) { auto it = g_nvs.find(k); return it == g_nvs.end() ? d : atoi(it->second.c_str()); }
size_t Preferences::putInt(const char *k, int32_t v) { g_nvs[k] = std::to_string(v); return 4; }

bool BluetoothSerial::begin(const char *) { return true; }
bool BluetoothSerial::setPin(const char *) { return true; }
bool BluetoothSerial::hasClient() { return false; }
int BluetoothSerial::available() { return 0; }
int BluetoothSerial::read() { return -1; }
size_t BluetoothSerial::print(const char *s) { return strlen(s); }

esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
void esp_restart() {}
uint32_t esp_random() { static uint32_t x = 0x12345678; x = x * 1664525u + 1013904223u; return x; }

int mbedtls_base64_decode(unsigned char *dst, size_t dlen, size_t *olen, const unsigned char *src, size_t slen)
{
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0; uint32_t acc = 0; int bits = 0;
    for (size_t i = 0; i < slen; i++) {
        if (src[i] == '=') break;
        const char *p = strchr(T, src[i]);
        if (!p || !src[i]) return -0x2C; // invalid character
        acc = (acc << 6) | (uint32_t)(p - T); bits += 6;
        if (bits >= 8) { bits -= 8; if (o >= dlen) return -0x2A; dst[o++] = (acc >> bits) & 0xFF; }
    }
    *olen = o; return 0;
}

SemaphoreHandle_t xSemaphoreCreateMutex() { return (void *)1; }
int xSemaphoreTake(SemaphoreHandle_t, uint32_t) { return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }
void vTaskDelay(uint32_t) {}
