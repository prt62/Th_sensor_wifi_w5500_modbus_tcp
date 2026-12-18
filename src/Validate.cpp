#include "Validate.h"
#include <string.h>

bool parseIPv4(const char *s, uint8_t out[4])
{
    if (s == nullptr || *s == '\0')
        return false;
    const char *p = s;
    for (int i = 0; i < 4; i++)
    {
        if (*p < '0' || *p > '9')
            return false;
        uint32_t v = 0;
        int d = 0;
        while (*p >= '0' && *p <= '9')
        {
            v = v * 10u + (uint32_t)(*p - '0');
            if (++d > 3 || v > 255u)
                return false;
            p++;
        }
        out[i] = (uint8_t)v;
        if (i < 3)
        {
            if (*p != '.')
                return false;
            p++;
        }
    }
    return *p == '\0';
}

bool isValidIPv4(const char *s)
{
    uint8_t t[4];
    return parseIPv4(s, t);
}

static uint32_t toU32(const uint8_t b[4])
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

bool isValidNetmask(const char *s)
{
    uint8_t b[4];
    if (!parseIPv4(s, b))
        return false;
    uint32_t m = toU32(b);
    if (m == 0)
        return false;
    uint32_t inv = ~m;
    return (inv & (inv + 1u)) == 0; // 1111..1000..0 pattern
}

bool isUsableHostIP(const char *s)
{
    uint8_t b[4];
    if (!parseIPv4(s, b))
        return false;
    if (b[0] == 0 || b[0] == 127 || b[0] >= 224)
        return false;
    return true;
}

bool sameSubnet(const char *a, const char *mask, const char *b)
{
    uint8_t x[4], m[4], y[4];
    if (!parseIPv4(a, x) || !parseIPv4(mask, m) || !parseIPv4(b, y))
        return false;
    uint32_t mm = toU32(m);
    return (toU32(x) & mm) == (toU32(y) & mm);
}

// Constant-time compare: response-time se prefix leak nahi hota.
bool constTimeEquals(const char *a, const char *b, size_t maxLen)
{
    if (a == nullptr || b == nullptr)
        return false;
    size_t la = strnlen(a, maxLen);
    size_t lb = strnlen(b, maxLen);
    uint8_t diff = (uint8_t)((la ^ lb) & 0xFF);
    diff |= (uint8_t)(((la ^ lb) >> 8) & 0xFF);
    for (size_t i = 0; i < maxLen; i++)
    {
        uint8_t ca = (i < la) ? (uint8_t)a[i] : 0;
        uint8_t cb = (i < lb) ? (uint8_t)b[i] : 0;
        diff |= (uint8_t)(ca ^ cb);
    }
    return diff == 0;
}

void copyStr(char *dst, size_t dstSize, const char *src)
{
    if (dst == nullptr || dstSize == 0)
        return;
    if (src == nullptr)
    {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// application/x-www-form-urlencoded decode. NUL byte (%00) drop kar di jaati hai
// taaki string truncation trick na chale.
size_t urlDecode(const char *src, size_t n, char *dst, size_t cap)
{
    if (dst == nullptr || cap == 0)
        return 0;
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < cap; i++)
    {
        char c = src[i];
        if (c == '+')
            c = ' ';
        else if (c == '%' && i + 2 < n)
        {
            int h = hexv(src[i + 1]);
            int l = hexv(src[i + 2]);
            if (h >= 0 && l >= 0)
            {
                c = (char)((h << 4) | l);
                i += 2;
            }
        }
        if (c == '\0')
            continue;
        dst[o++] = c;
    }
    dst[o] = '\0';
    return o;
}

bool formGet(const char *body, size_t n, const char *key, char *out, size_t cap)
{
    if (out != nullptr && cap > 0)
        out[0] = '\0';
    if (body == nullptr || key == nullptr || out == nullptr || cap == 0)
        return false;
    size_t kl = strlen(key);
    size_t i = 0;
    while (i < n)
    {
        size_t j = i;
        while (j < n && body[j] != '&')
            j++;
        size_t eq = i;
        while (eq < j && body[eq] != '=')
            eq++;
        if (eq < j && (eq - i) == kl && memcmp(body + i, key, kl) == 0)
        {
            urlDecode(body + eq + 1, j - eq - 1, out, cap);
            return true;
        }
        i = j + 1;
    }
    return false;
}

bool isPrintableAscii(const char *s, bool allowSpace)
{
    if (s == nullptr)
        return false;
    for (; *s; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c == ' ')
        {
            if (!allowSpace)
                return false;
        }
        else if (c < 0x21 || c > 0x7E)
            return false;
    }
    return true;
}

const char *htmlEscChar(char c)
{
    switch (c)
    {
    case '&':  return "&amp;";
    case '<':  return "&lt;";
    case '>':  return "&gt;";
    case '"':  return "&quot;";
    case '\'': return "&#39;";
    default:   return nullptr;
    }
}

int maskPrefixLen(const char *mask)
{
    uint8_t b[4];
    if (!parseIPv4(mask, b))
        return -1;
    uint32_t m = toU32(b);
    if (m == 0)
        return -1;
    uint32_t inv = ~m;
    if ((inv & (inv + 1u)) != 0)
        return -1;
    int n = 0;
    while (m & 0x80000000u)
    {
        n++;
        m <<= 1;
    }
    return n;
}

bool ipIsNetworkOrBroadcast(const char *ip, const char *mask)
{
    uint8_t a[4], m[4];
    if (!parseIPv4(ip, a) || !parseIPv4(mask, m))
        return false;
    uint32_t host = toU32(a) & ~toU32(m);
    return host == 0 || host == ~toU32(m);
}

bool isLinkLocal(const char *ip)
{
    uint8_t a[4];
    return parseIPv4(ip, a) && a[0] == 169 && a[1] == 254;
}

bool isUsableDnsIP(const char *s)
{
    uint8_t b[4];
    if (!parseIPv4(s, b))
        return false;
    if (b[0] == 0 || b[0] == 127 || b[0] >= 224) // 0.x, loopback, multicast/broadcast
        return false;
    return true;
}
