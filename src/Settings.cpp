#include "Settings.h"
#include "config.h"
#include "Validate.h"
#include "Log.h"
#include <Preferences.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <atomic>
#include <strings.h>
#include <esp_system.h>
#if __has_include("esp_random.h")
#include "esp_random.h"
#endif

// Sirf PURANE firmware ke "default password" ko pehchanne ke liye: flash me ye mile to use credential NAHI maana jaata.
static const char LEGACY_DEFAULT_PASS[] = "123456";
static const char CODE_ALPHA[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // 32 symbols, 0/O/1/I nahi

static SemaphoreHandle_t s_mtx = NULL;
static Preferences       s_prefs;
static bool              s_nvsReady = false;
static Settings          s_cur;
static std::atomic<uint32_t> s_ver{1};
static std::atomic<bool>     s_lastPersistOk{true};
static std::atomic<uint8_t>  s_cred{CRED_LOCKED};
static char              s_setupCode[PROV_CODE_MAX + 1] = "";
static bool              s_haveSetupCode = false;

static bool lockS()
{
    return s_mtx != NULL && xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE;
}
static void unlockS()
{
    xSemaphoreGive(s_mtx);
}

static void appendErr(char *err, size_t n, const char *msg)
{
    if (err == NULL || n == 0)
        return;
    size_t l = strlen(err);
    size_t m = strlen(msg);
    if (l + m + 2 >= n)
        return;
    memcpy(err + l, msg, m);
    err[l + m] = ' ';
    err[l + m + 1] = '\0';
}

void settingsDefaults(Settings &s)
{
    memset(&s, 0, sizeof(s));
    s.commMode = 2;
    s.failover = true;
    s.useDhcp = true;
    copyStr(s.ip, sizeof(s.ip), "192.168.1.100");
    copyStr(s.sn, sizeof(s.sn), "255.255.255.0");
    copyStr(s.gw, sizeof(s.gw), "192.168.1.1");
    copyStr(s.dns, sizeof(s.dns), "8.8.8.8");
    s.unitId = MB_DEFAULT_UNIT;
    s.mbPort = MB_DEFAULT_PORT;
    s.allowIp[0] = '\0';
    s.webEnabled = true;
    s.adminPass[0] = '\0'; // koi universal default nahi: credential settingsInit()/factory reset lagata hai
}

bool passwordAcceptable(const char *p)
{
    if (p == NULL)
        return false;
    size_t l = strlen(p);
    if (l < 6 || l > 31)
        return false;
    if (!isPrintableAscii(p, false))
        return false;
    return strchr(p, '#') == NULL; // '#' BT command terminator hai
}

bool passwordStrongEnough(const char *p)
{
    if (p == NULL)
        return false;
    static const char *const WEAK[] = {"123456", "1234567", "12345678", "123456789", "654321", "000000", "111111",
                                       "password", "passw0rd", "admin", "admin123", "qwerty", "letmein", "abcdef"};
    for (size_t i = 0; i < sizeof(WEAK) / sizeof(WEAK[0]); i++)
        if (strcasecmp(p, WEAK[i]) == 0)
            return false;
    if (s_haveSetupCode && strcmp(p, s_setupCode) == 0) // setup code ko hi password rakhna = kuch badla hi nahi
        return false;
    bool allSame = true;
    for (const char *q = p + 1; *q; q++)
        if (*q != p[0])
            allSame = false;
    return !allSame;
}

// Static/fallback IP set: DHCP ON ho tab bhi lagu (DHCP fail par yahi IP lagta hai).
bool validateStaticSet(const char *ip, const char *sn, const char *gw, const char *dns, char *err, size_t errLen)
{
    bool ok = true;
    if (!isUsableHostIP(ip) || isLinkLocal(ip))   { appendErr(err, errLen, "Device IP invalid."); ok = false; }
    int pl = maskPrefixLen(sn);
    if (pl < 8 || pl > 30)                        { appendErr(err, errLen, "Subnet mask invalid (must be /8 to /30)."); ok = false; }
    if (!isUsableHostIP(gw) || isLinkLocal(gw))   { appendErr(err, errLen, "Gateway invalid."); ok = false; }
    if (!isUsableDnsIP(dns))                      { appendErr(err, errLen, "DNS invalid."); ok = false; }
    if (!ok)
        return false;
    if (strcmp(ip, gw) == 0)                      { appendErr(err, errLen, "Gateway cannot be the device IP."); ok = false; }
    if (!sameSubnet(ip, sn, gw))                  { appendErr(err, errLen, "Gateway must be inside the device subnet."); ok = false; }
    if (ipIsNetworkOrBroadcast(ip, sn))           { appendErr(err, errLen, "Device IP cannot be the network or broadcast address."); ok = false; }
    if (ipIsNetworkOrBroadcast(gw, sn))           { appendErr(err, errLen, "Gateway cannot be the network or broadcast address."); ok = false; }
    return ok;
}

bool settingsValidate(const Settings &s, char *err, size_t errLen)
{
    if (err && errLen)
        err[0] = '\0';
    bool ok = true;
    if (s.commMode != 1 && s.commMode != 2)
    {
        appendErr(err, errLen, "Network mode must be LAN or Wi-Fi.");
        ok = false;
    }
    size_t sl = strnlen(s.wifiSsid, sizeof(s.wifiSsid));
    if (sl > 32 || !isPrintableAscii(s.wifiSsid, true))
    {
        appendErr(err, errLen, "Wi-Fi SSID invalid (max 32 printable chars).");
        ok = false;
    }
    size_t pl = strnlen(s.wifiPass, sizeof(s.wifiPass));
    if (pl > 63 || !isPrintableAscii(s.wifiPass, true) || (pl > 0 && pl < 8))
    {
        appendErr(err, errLen, "Wi-Fi password must be 8-63 chars (empty = open network).");
        ok = false;
    }
    ok = validateStaticSet(s.ip, s.sn, s.gw, s.dns, err, errLen) && ok; // DHCP me bhi: ye fallback IP hai
    if (s.unitId < 1 || s.unitId > 247)
    {
        appendErr(err, errLen, "Slave ID must be 1-247.");
        ok = false;
    }
    if (s.mbPort < 1 || s.mbPort == WEB_PORT)
    {
        appendErr(err, errLen, "Modbus port must be 1-65535 and not 80.");
        ok = false;
    }
    if (s.allowIp[0] != '\0' && !isUsableHostIP(s.allowIp))
    {
        appendErr(err, errLen, "Allowed client IP invalid.");
        ok = false;
    }
    size_t al = strnlen(s.adminPass, sizeof(s.adminPass));
    if (al < 1 || al > 31 || !isPrintableAscii(s.adminPass, false) || strchr(s.adminPass, '#'))
    {
        appendErr(err, errLen, "Password invalid.");
        ok = false;
    }
    return ok;
}

// ---- NVS helpers (sirf mutex ke andar) --------------------------------------
// Har helper: sirf badli hui value likhta hai, phir READ-BACK se verify karta hai (Preferences::putString("")
// success par bhi 0 return karta hai, isliye return value par bharosa nahi). false = flash me nahi gaya.
static bool nvsPutStr(const char *key, const char *val)
{
    char old[72];
    old[0] = '\0';
    size_t r = s_prefs.getString(key, old, sizeof(old));
    if (r != 0 && strcmp(old, val) == 0)
        return true;
    s_prefs.putString(key, val);
    char chk[72];
    chk[0] = '\0';
    size_t r2 = s_prefs.getString(key, chk, sizeof(chk));
    return strcmp(chk, val) == 0 && (val[0] == '\0' || r2 != 0);
}
static bool nvsPutU8(const char *key, uint8_t v)
{
    if (s_prefs.getUChar(key, 0xFE) == v && s_prefs.getUChar(key, 0xFF) == v)
        return true;
    s_prefs.putUChar(key, v);
    return s_prefs.getUChar(key, 0xFE) == v && s_prefs.getUChar(key, 0xFF) == v;
}
static bool nvsPutInt(const char *key, int v)
{
    if (s_prefs.getInt(key, -1000) == v && s_prefs.getInt(key, -1001) == v)
        return true;
    s_prefs.putInt(key, v);
    return s_prefs.getInt(key, -1000) == v && s_prefs.getInt(key, -1001) == v;
}
static bool nvsPutU16(const char *key, uint16_t v)
{
    if (s_prefs.getUShort(key, 0) == v && s_prefs.getUShort(key, 1) == v)
        return true;
    s_prefs.putUShort(key, v);
    return s_prefs.getUShort(key, 0) == v && s_prefs.getUShort(key, 1) == v;
}

// true = sab kuch flash me verify ho gaya. false = NVS available nahi ya koi write fail.
// writePass = false: adminPass flash me NAHI likhna (CRED_SETUP/LOCKED ka RAM-only placeholder).
static bool persist(const Settings &n, bool writePass)
{
    if (!s_nvsReady)
        return false;
    bool ok = true;
    // Key names purane firmware jaise rakhe hain -> field devices ki settings compatible rehti hain.
    ok &= nvsPutU8("failover", n.failover ? 1 : 0);
    ok &= nvsPutInt("c_mode", n.commMode);        // purane firmware ne Int type me save kiya tha
    ok &= nvsPutStr("w_ssid", n.wifiSsid);
    ok &= nvsPutStr("w_pass", n.wifiPass);
    ok &= nvsPutInt("l_dhcp", n.useDhcp ? 1 : 0);
    ok &= nvsPutStr("l_ip", n.ip);
    ok &= nvsPutStr("l_sn", n.sn);
    ok &= nvsPutStr("l_gw", n.gw);
    ok &= nvsPutStr("l_dns", n.dns);
    if (writePass)
        ok &= nvsPutStr("bt_pass", n.adminPass);
    ok &= nvsPutU8("mb_unit", n.unitId);
    ok &= nvsPutU16("mb_port", n.mbPort);
    ok &= nvsPutStr("mb_allow", n.allowIp);
    ok &= nvsPutU8("web_en", n.webEnabled ? 1 : 0);
    return ok;
}

// ---- credential provisioning ------------------------------------------------
static bool validSetupCode(const char *c)
{
    size_t l = strlen(c);
    return l >= PROV_CODE_MIN && l <= PROV_CODE_MAX && isPrintableAscii(c, false) && strchr(c, '#') == NULL;
}

#if DEV_PRINT_SETUP_CODE
// SIRF bench builds. Production me nahi: code factory NVS image se aata hai aur kabhi print nahi hota.
static void devProvision()
{
    Preferences p;
    if (!p.begin(NVS_PROV_NAMESPACE, false))
        return;
    char code[13];
    for (int i = 0; i < 12; i++)
        code[i] = CODE_ALPHA[esp_random() & 31u];
    code[12] = '\0';
    p.putString("setup_code", code);
    p.end();
    char line[64];
    snprintf(line, sizeof(line), "[DEV] Generated setup code (bench build only): %s", code);
    Serial.println(line); // sirf USB serial: logLine()/BT/web par kabhi nahi
}
#endif

static bool readSetupCode(char *out, size_t n)
{
    out[0] = '\0';
    Preferences p;
    if (!p.begin(NVS_PROV_NAMESPACE, true)) // namespace hi nahi = unprovisioned
        return false;
    char buf[40];
    buf[0] = '\0';
    p.getString("setup_code", buf, sizeof(buf));
    p.end();
    if (!validSetupCode(buf))
        return false;
    copyStr(out, n, buf);
    return true;
}

static void placeUnknownPassword(Settings &s) // CRED_LOCKED: koi nahi jaanta, auth kabhi match nahi
{
    for (int i = 0; i < 24; i++)
        s.adminPass[i] = CODE_ALPHA[esp_random() & 31u];
    s.adminPass[24] = '\0';
}

static void placeSetupCredential(Settings &s)
{
    if (s_haveSetupCode)
    {
        copyStr(s.adminPass, sizeof(s.adminPass), s_setupCode);
        s_cred.store(CRED_SETUP);
    }
    else
    {
        placeUnknownPassword(s);
        s_cred.store(CRED_LOCKED);
    }
}

static void loadCredentials(Settings &s)
{
    s_haveSetupCode = false;
    s_setupCode[0] = '\0';
    if (s_nvsReady)
    {
        s_haveSetupCode = readSetupCode(s_setupCode, sizeof(s_setupCode));
#if DEV_PRINT_SETUP_CODE
        if (!s_haveSetupCode)
        {
            devProvision();
            s_haveSetupCode = readSetupCode(s_setupCode, sizeof(s_setupCode));
        }
#endif
    }
    char buf[72];
    buf[0] = '\0';
    if (s_nvsReady)
        s_prefs.getString("bt_pass", buf, sizeof(buf));
    bool stored = strlen(buf) >= 1 && strlen(buf) <= 31 && isPrintableAscii(buf, false) && !strchr(buf, '#');
    if (stored && !constTimeEquals(buf, LEGACY_DEFAULT_PASS, 32))
    {
        copyStr(s.adminPass, sizeof(s.adminPass), buf); // legacy kam-length passwords load par tolerate; badalne par policy lagti hai
        s_cred.store(CRED_NORMAL);
        return;
    }
    placeSetupCredential(s); // flash me "123456" ho ya kuch na ho: use credential nahi maana jaata
}

static void loadAndSanitize(Settings &s)
{
    settingsDefaults(s);
    if (!s_nvsReady)
    {
        loadCredentials(s);
        return;
    }
    char buf[72];

    uint8_t cm = (uint8_t)s_prefs.getInt("c_mode", 2); // purana firmware int me save karta tha
    if (cm == 1 || cm == 2)
        s.commMode = cm;

    buf[0] = 0; s_prefs.getString("w_ssid", buf, sizeof(buf));
    if (strlen(buf) <= 32 && isPrintableAscii(buf, true)) copyStr(s.wifiSsid, sizeof(s.wifiSsid), buf);
    buf[0] = 0; s_prefs.getString("w_pass", buf, sizeof(buf));
    if (strlen(buf) <= 63 && isPrintableAscii(buf, true)) copyStr(s.wifiPass, sizeof(s.wifiPass), buf);

    s.useDhcp = (s_prefs.getInt("l_dhcp", 1) == 1);

    buf[0] = 0; s_prefs.getString("l_ip", buf, sizeof(buf));  if (isValidIPv4(buf)) copyStr(s.ip, sizeof(s.ip), buf);
    buf[0] = 0; s_prefs.getString("l_sn", buf, sizeof(buf));  if (isValidNetmask(buf)) copyStr(s.sn, sizeof(s.sn), buf);
    buf[0] = 0; s_prefs.getString("l_gw", buf, sizeof(buf));  if (isValidIPv4(buf)) copyStr(s.gw, sizeof(s.gw), buf);
    buf[0] = 0; s_prefs.getString("l_dns", buf, sizeof(buf)); if (isValidIPv4(buf)) copyStr(s.dns, sizeof(s.dns), buf);

    uint8_t u = s_prefs.getUChar("mb_unit", MB_DEFAULT_UNIT);
    if (u >= 1 && u <= 247) s.unitId = u;
    uint16_t p = s_prefs.getUShort("mb_port", MB_DEFAULT_PORT);
    if (p >= 1 && p != WEB_PORT) s.mbPort = p;
    buf[0] = 0; s_prefs.getString("mb_allow", buf, sizeof(buf));
    if (buf[0] == '\0' || isUsableHostIP(buf)) copyStr(s.allowIp, sizeof(s.allowIp), buf);
    s.webEnabled = (s_prefs.getUChar("web_en", 1) != 0);
    s.failover = (s_prefs.getUChar("failover", 1) != 0);

    // IP set poora validate (DHCP ON ho tab bhi - DHCP fail par yahi fallback lagta hai). Kharab ho to default set;
    // static mode me tha to DHCP par girao taaki device unreachable na ho.
    if (!validateStaticSet(s.ip, s.sn, s.gw, s.dns, NULL, 0))
    {
        Settings d;
        settingsDefaults(d);
        copyStr(s.ip, sizeof(s.ip), d.ip);
        copyStr(s.sn, sizeof(s.sn), d.sn);
        copyStr(s.gw, sizeof(s.gw), d.gw);
        copyStr(s.dns, sizeof(s.dns), d.dns);
        s.useDhcp = true;
    }
    loadCredentials(s);
}

bool settingsInit()
{
    s_mtx = xSemaphoreCreateMutex();
    if (s_mtx == NULL)
    {
        // Mutex ke bina settings access unsafe hai. Credential LOCKED rakho (fail closed) aur caller ko batao (reboot).
        s_cred.store(CRED_LOCKED);
        settingsDefaults(s_cur);
        placeUnknownPassword(s_cur);
        s_lastPersistOk.store(false);
        logLine("[SYS_ERR] Settings mutex creation failed.");
        return false;
    }
    s_nvsReady = s_prefs.begin(NVS_NAMESPACE, false);
    s_lastPersistOk.store(s_nvsReady);
    if (!s_nvsReady)
        logLine("[SYS_WARN] NVS init failed. Settings will not persist; remote admin locked.");
    lockS();
    loadAndSanitize(s_cur);
    unlockS();
    return true;
}

void settingsGet(Settings &out)
{
    if (!lockS())
    {
        out = s_cur; // sirf mutex-failure path (settingsInit false -> device reboot hoga)
        return;
    }
    out = s_cur;
    unlockS();
}

uint32_t settingsVersion()
{
    return s_ver.load();
}

CredState settingsCredState() { return (CredState)s_cred.load(); }
bool settingsMustChangePassword() { return s_cred.load() != CRED_NORMAL; }

bool settingsGetPairingPin(char *out, size_t n)
{
    if (out == NULL || n == 0)
        return false;
    out[0] = '\0';
    if (!lockS())
        return false;
    bool have = s_haveSetupCode;
    if (have)
        copyStr(out, n, s_setupCode);
    unlockS();
    return have;
}

bool settingsTxnBegin(Settings &work)
{
    if (!lockS()) // commit/abort par release
    {
        work = s_cur;
        return false;
    }
    work = s_cur;
    return true;
}

bool settingsTxnCommit(const Settings &work, char *err, size_t errLen, bool *persisted)
{
    if (persisted)
        *persisted = false;
    bool ok = settingsValidate(work, err, errLen);
    bool pwChanged = strcmp(work.adminPass, s_cur.adminPass) != 0;
    CredState st = (CredState)s_cred.load();
    if (ok && pwChanged && (!passwordAcceptable(work.adminPass) || !passwordStrongEnough(work.adminPass)))
    {
        appendErr(err, errLen, "Password must be 6-31 printable chars (no spaces, no '#') and not a common/default password.");
        ok = false;
    }
    if (ok && st == CRED_LOCKED)
    {
        appendErr(err, errLen, "Device is not provisioned: remote configuration is disabled (provision a setup code over USB).");
        ok = false;
    }
    if (ok && st != CRED_NORMAL && !pwChanged)
    {
        appendErr(err, errLen, "Setup mode: set a new device password first.");
        ok = false;
    }
    bool stored = false;
    if (ok)
    {
        bool portChanged = (work.mbPort != s_cur.mbPort);
        stored = persist(work, st == CRED_NORMAL || pwChanged);
        if (!stored && portChanged)
        {
            // Port sirf restart par lagta hai: flash me na jaye to restart par purana port wapas aayega. Change reject karo
            // aur flash me jo aadha likha gaya use best-effort wapas karo.
            persist(s_cur, st == CRED_NORMAL);
            appendErr(err, errLen, "Modbus port could not be saved to flash; change rejected.");
            ok = false;
        }
    }
    if (ok)
    {
        s_cur = work;
        if (pwChanged)
            s_cred.store(CRED_NORMAL);
        s_lastPersistOk.store(stored);
        s_ver.fetch_add(1);
    }
    unlockS();
    // LOCK ORDER: logging mutex chhodne ke BAAD
    if (ok && !stored)
        logLine("[SYS_ERR] Settings applied in RAM but NOT stored in flash (NVS unavailable/write failed).");
    if (persisted)
        *persisted = ok && stored;
    return ok;
}

void settingsTxnAbort()
{
    unlockS();
}

bool settingsNvsReady() { return s_nvsReady; }
bool settingsLastWritePersisted() { return s_lastPersistOk.load(); }

bool settingsFactoryReset(char *err, size_t errLen)
{
    if (err && errLen)
        err[0] = '\0';
    if (!lockS())
    {
        appendErr(err, errLen, "Settings subsystem unavailable.");
        return false;
    }
    bool ok = true;
    if (!s_nvsReady)
    {
        appendErr(err, errLen, "NVS unavailable: factory reset not possible.");
        ok = false;
    }
    else if (!s_haveSetupCode)
    {
        appendErr(err, errLen, "No setup code provisioned: reset would lock out remote access. Provision the device first.");
        ok = false;
    }
    else
    {
        bool cleared = s_prefs.clear();
        // Verify: clear() ki return value par bharosa nahi - kuch critical keys ab bhi hain to fail.
        char tmp[8];
        tmp[0] = '\0';
        bool gone = (s_prefs.getString("bt_pass", tmp, sizeof(tmp)) == 0) &&
                    (s_prefs.getString("l_ip", tmp, sizeof(tmp)) == 0) &&
                    (s_prefs.getString("w_ssid", tmp, sizeof(tmp)) == 0) &&
                    (s_prefs.getUChar("mb_unit", 0xFE) == 0xFE) &&
                    (s_prefs.getUShort("mb_port", 0) == 0) &&
                    (s_prefs.getInt("c_mode", -77) == -77);
        if (!cleared || !gone)
        {
            appendErr(err, errLen, cleared ? "Factory reset verification failed (settings still present in flash)."
                                           : "Factory reset failed (NVS clear error).");
            ok = false;
        }
    }
    if (ok)
    {
        settingsDefaults(s_cur);
        placeSetupCredential(s_cur); // universal default nahi: per-device setup code, aur sirf password badalne tak
        s_lastPersistOk.store(true);
        s_ver.fetch_add(1);
    }
    unlockS();
    if (!ok)
        logLine("[SYS_ERR] Factory reset FAILED. No settings were changed in RAM.");
    return ok;
}
