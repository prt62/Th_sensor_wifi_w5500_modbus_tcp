#pragma once
// Interface failover ka decision - pure function (PC par test hota hai).
#include <stdint.h>

// commMode: 1 = LAN preferred, 2 = Wi-Fi preferred.  active: 1 = LAN, 2 = Wi-Fi.
static inline uint8_t netSelectInterface(uint8_t commMode, uint8_t active,
                                         bool lanLink, bool wifiConfigured, bool wifiConnected,
                                         uint32_t msSinceWifiOk, uint32_t wifiFailoverMs)
{
    if (commMode == 1)
    {
        if (active == 1 && !lanLink && wifiConfigured)
            return 2; // LAN cable cut -> Wi-Fi backup
        if (active == 2 && lanLink)
            return 1; // LAN wapas aa gaya
        return active;
    }
    // commMode == 2 (Wi-Fi primary)
    if (active == 2)
    {
        if (!wifiConfigured && lanLink)
            return 1; // Wi-Fi ka SSID hi set nahi -> LAN cable lagi hai to turant LAN (camera jaisa)
        if (msSinceWifiOk > wifiFailoverMs && lanLink)
            return 1;
        return 2;
    }
    if (wifiConnected)
        return 2; // Wi-Fi wapas
    if (!lanLink)
        return 2; // LAN backup bhi gaya
    return 1;
}
