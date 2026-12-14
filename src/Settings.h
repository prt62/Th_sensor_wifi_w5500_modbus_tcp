#pragma once
// ============================================================================
//  Settings - persistent config (NVS) + thread-safe access.
//  * settingsGet()      : consistent snapshot copy (mutex ke andar).
//  * settingsUpdate()   : read-modify-write ek hi transaction me (lost-update race nahi).
//  * Validation + NVS write transaction ke andar hoti hai; fail hone par kuch commit nahi hota.
//  LOCK ORDER: settingsMutex ke andar logging ya network call KABHI nahi.
// ============================================================================
#include <Arduino.h>

struct Settings
{
    uint8_t  commMode;     // 1 = LAN preferred, 2 = Wi-Fi preferred
    bool     failover;     // true = preferred interface girne par doosre par switch + wapas aane par revert
    char     wifiSsid[33];
    char     wifiPass[64];
    bool     useDhcp;      // active interface (LAN ya Wi-Fi) ke liye
    char     ip[16];
    char     sn[16];
    char     gw[16];
    char     dns[16];
    uint8_t  unitId;       // Modbus slave ID 1..247
    uint16_t mbPort;       // Modbus TCP port
    char     allowIp[16];  // "" = koi bhi client; warna sirf ye IP
    bool     webEnabled;   // device-IP wala config page
    char     adminPass[32];// web (user "admin") + Bluetooth AUTH password
};

void     settingsInit();
void     settingsDefaults(Settings &s);
void     settingsGet(Settings &out);
uint32_t settingsVersion();

bool     settingsValidate(const Settings &s, char *err, size_t errLen);
bool     validateStaticSet(const char *ip, const char *sn, const char *gw, const char *dns, char *err, size_t errLen);
bool     passwordAcceptable(const char *p);          // 6..31 printable, no space, no '#'
bool     settingsIsDefaultPassword();

// transaction API (settingsUpdate() ke liye)
void     settingsTxnBegin(Settings &work);
bool     settingsTxnCommit(const Settings &work, char *err, size_t errLen);
void     settingsTxnAbort();

bool     settingsFactoryReset();
bool     settingsLastWritePersisted();               // true = pichla commit flash (NVS) me verify ho gaya
bool     settingsNvsReady();

template <typename F>
bool settingsUpdate(F mutate, char *err, size_t errLen)
{
    Settings w;
    settingsTxnBegin(w);
    if (!mutate(w))
    {
        settingsTxnAbort();
        return false;
    }
    return settingsTxnCommit(w, err, errLen);
}
