#pragma once
// Pure C++ helpers (Arduino pe depend nahi) - isliye PC par unit-test ho jaate hain.
#include <stddef.h>
#include <stdint.h>

bool   parseIPv4(const char *s, uint8_t out[4]);
bool   isValidIPv4(const char *s);
bool   isValidNetmask(const char *s);          // contiguous mask, not 0.0.0.0
bool   isUsableHostIP(const char *s);          // not 0.x, 127.x, >=224
bool   sameSubnet(const char *a, const char *mask, const char *b);
bool   constTimeEquals(const char *a, const char *b, size_t maxLen);
void   copyStr(char *dst, size_t dstSize, const char *src);
size_t urlDecode(const char *src, size_t n, char *dst, size_t cap);
bool   formGet(const char *body, size_t bodyLen, const char *key, char *out, size_t cap);
bool   isPrintableAscii(const char *s, bool allowSpace);
const char *htmlEscChar(char c);               // replacement string ya nullptr
