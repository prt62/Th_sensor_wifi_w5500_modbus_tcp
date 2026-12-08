#pragma once
// Interface failover ka decision - pure function (PC par test hota hai).
//   commMode : 1 = LAN preferred, 2 = Wi-Fi preferred
//   active   : abhi chal raha interface (1 = LAN, 2 = Wi-Fi)
//   lanLink  : LAN cable link abhi UP hai
//   lanStable: LAN link kuch second se lagataar UP hai (wapas LAN par jaane ke liye yahi dekha jaata hai)
#include <stdint.h>

static inline uint8_t netSelectInterface(uint8_t commMode, uint8_t active,
                                         bool lanLink, bool lanStable,
                                         bool wifiConfigured, bool wifiConnected,
                                         uint32_t msSinceWifiOk, uint32_t wifiFailoverMs,
                                         bool failoverEnabled)
{
    if (!failoverEnabled)
        return commMode; // fallback band: hamesha preferred interface par

    if (commMode == 1) // LAN primary
    {
        if (active == 1 && !lanLink && wifiConfigured)
            return 2; // LAN toota -> turant Wi-Fi par
        if (active == 2 && lanStable)
            return 1; // LAN wapas aaya (stable) -> wapas LAN
        return active;
    }

    // Wi-Fi primary
    if (active == 2)
    {
        if (lanStable && (!wifiConfigured || msSinceWifiOk > wifiFailoverMs))
            return 1; // Wi-Fi nahi hai / chala gaya aur LAN available
        return 2;
    }
    if (wifiConnected)
        return 2; // Wi-Fi wapas aaya
    if (!lanLink)
        return 2; // LAN backup bhi gaya -> Wi-Fi try
    return 1;
}
