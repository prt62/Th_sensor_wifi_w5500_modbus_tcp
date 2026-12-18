#pragma once
// Pure C++ helpers (Arduino pe depend nahi) - isliye PC par unit-test ho jaate hain.
#include <stddef.h>
#include <stdint.h>

bool   parseIPv4(const char *s, uint8_t out[4]);
bool   isValidIPv4(const char *s);
bool   isValidNetmask(const char *s);          // contiguous mask, not 0.0.0.0
bool   isUsableHostIP(const char *s);          // not 0.x, 127.x, >=224
bool   sameSubnet(const char *a, const char *mask, const char *b);
int    maskPrefixLen(const char *mask);                    // 0..32, -1 = invalid mask
bool   ipIsNetworkOrBroadcast(const char *ip, const char *mask); // host bits all-0 ya all-1
bool   isLinkLocal(const char *ip);                        // 169.254.0.0/16
bool   isUsableDnsIP(const char *s);                       // valid, not 0.0.0.0 / 255.255.255.255 / multicast
bool   constTimeEquals(const char *a, const char *b, size_t maxLen);
void   copyStr(char *dst, size_t dstSize, const char *src);
size_t urlDecode(const char *src, size_t n, char *dst, size_t cap);
bool   formGet(const char *body, size_t bodyLen, const char *key, char *out, size_t cap);
bool   isPrintableAscii(const char *s, bool allowSpace);
const char *htmlEscChar(char c);               // replacement string ya nullptr
