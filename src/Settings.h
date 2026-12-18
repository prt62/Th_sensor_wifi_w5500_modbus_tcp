#pragma once
// ============================================================================
//  Settings - persistent config (NVS) + thread-safe access.
//  * settingsGet()      : consistent snapshot copy (mutex ke andar).
//  * settingsUpdate()   : read-modify-write ek hi transaction me (lost-update race nahi).
//  * Validation + NVS write transaction ke andar hoti hai; fail hone par kuch commit nahi hota.
//  LOCK ORDER: settingsMutex ke andar logging ya network call KABHI nahi. (Log/BT/network calls mutex chhodne ke BAAD.)
//
//  Persistence: har commit ka natija us call ko hi wapas milta hai (bool *persisted). "Applied in RAM" aur
//  "stored in flash" alag cheezein hain - kisi ko bhi "saved" tabhi bolo jab persisted == true.
//
//  Credentials (docs/PROVISIONING.md): koi universal default password nahi.
//   CRED_NORMAL : user ka set kiya hua password flash me hai.
//   CRED_SETUP  : password abhi set nahi hua; per-device setup code (label) se login, sirf password badalne ki ijazat.
//   CRED_LOCKED : na password na setup code (unprovisioned) -> remote admin band (fail closed). USB se provision karo.
// ============================================================================
#include <Arduino.h>

struct Settings
{
    uint8_t  commMode;     // 1 = LAN preferred, 2 = Wi-Fi preferred
    bool     failover;     // true = preferred interface girne par doosre par switch + wapas aane par revert
    char     wifiSsid[33];
    char     wifiPass[64];
    bool     useDhcp;      // active interface (LAN ya Wi-Fi) ke liye
    char     ip[16];       // static IP ya DHCP-fail fallback IP (dono case me validate hota hai)
    char     sn[16];
    char     gw[16];
    char     dns[16];
    uint8_t  unitId;       // Modbus slave ID 1..247
    uint16_t mbPort;       // Modbus TCP port
    char     allowIp[16];  // "" = koi bhi client; warna sirf ye IP
    bool     webEnabled;   // device-IP wala config page
    char     adminPass[32];// web (user "admin") + Bluetooth AUTH password (CRED_SETUP me = setup code, RAM-only)
};

enum CredState : uint8_t { CRED_NORMAL = 0, CRED_SETUP = 1, CRED_LOCKED = 2 };

bool      settingsInit();                       // false = mutex ban nahi paya (fatal: caller reboot kare)
void      settingsDefaults(Settings &s);        // adminPass KHALI - credential settingsInit/FactoryReset lagate hain
void      settingsGet(Settings &out);
uint32_t  settingsVersion();

bool      settingsValidate(const Settings &s, char *err, size_t errLen);
bool      validateStaticSet(const char *ip, const char *sn, const char *gw, const char *dns, char *err, size_t errLen);
bool      passwordAcceptable(const char *p);    // format: 6..31 printable, no space, no '#'
bool      passwordStrongEnough(const char *p);  // "123456"/setup code/common weak/all-same-char reject
CredState settingsCredState();
bool      settingsMustChangePassword();         // state != CRED_NORMAL
bool      settingsGetPairingPin(char *out, size_t n); // setup code (BT legacy PIN). Kabhi log/reply me mat daalo.

// transaction API (settingsUpdate() ke liye)
bool      settingsTxnBegin(Settings &work);     // false = mutex nahi (kuch lock nahi hua, Abort/Commit mat bulao)
bool      settingsTxnCommit(const Settings &work, char *err, size_t errLen, bool *persisted = nullptr);
void      settingsTxnAbort();

// Verified factory reset: NVS namespace clear + read-back verify. false = kuch nahi badla (err me wajah).
bool      settingsFactoryReset(char *err, size_t errLen);
bool      settingsNvsReady();
bool      settingsLastWritePersisted();         // sirf diagnostics (atomic). Apne update ka natija `persisted` out-param se lo.

template <typename F>
bool settingsUpdate(F mutate, char *err, size_t errLen, bool *persisted = nullptr)
{
    if (persisted)
        *persisted = false;
    Settings w;
    if (!settingsTxnBegin(w))
    {
        if (err && errLen)
            strncpy(err, "Settings subsystem unavailable.", errLen - 1), err[errLen - 1] = '\0';
        return false;
    }
    if (!mutate(w))
    {
        settingsTxnAbort();
        return false;
    }
    return settingsTxnCommit(w, err, errLen, persisted);
}
