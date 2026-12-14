#include "Settings.h"
#include "config.h"
#include "Validate.h"
#include "Log.h"
#include <Preferences.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <atomic>

static const char DEFAULT_PASS[] = "123456";

static SemaphoreHandle_t s_mtx = NULL;
static Preferences       s_prefs;
static bool              s_nvsReady = false;
static Settings          s_cur;
static std::atomic<uint32_t> s_ver{1};
static bool              s_lastPersistOk = true;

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
    copyStr(s.adminPass, sizeof(s.adminPass), DEFAULT_PASS);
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

bool validateStaticSet(const char *ip, const char *sn, const char *gw, const char *dns, char *err, size_t errLen)
{
    bool ok = true;
    if (!isUsableHostIP(ip))   { appendErr(err, errLen, "Device IP invalid."); ok = false; }
    if (!isValidNetmask(sn))   { appendErr(err, errLen, "Subnet mask invalid."); ok = false; }
    if (!isUsableHostIP(gw))   { appendErr(err, errLen, "Gateway invalid."); ok = false; }
    if (!isValidIPv4(dns))     { appendErr(err, errLen, "DNS invalid."); ok = false; }
    if (ok && !sameSubnet(ip, sn, gw))
    {
        appendErr(err, errLen, "Gateway must be inside the device subnet.");
        ok = false;
    }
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
    if (!s.useDhcp)
        ok = validateStaticSet(s.ip, s.sn, s.gw, s.dns, err, errLen) && ok;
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
static bool persist(const Settings &n)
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
    ok &= nvsPutStr("bt_pass", n.adminPass);
    ok &= nvsPutU8("mb_unit", n.unitId);
    ok &= nvsPutU16("mb_port", n.mbPort);
    ok &= nvsPutStr("mb_allow", n.allowIp);
    ok &= nvsPutU8("web_en", n.webEnabled ? 1 : 0);
    return ok;
}

static void loadAndSanitize(Settings &s)
{
    settingsDefaults(s);
    if (!s_nvsReady)
        return;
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

    buf[0] = 0; s_prefs.getString("bt_pass", buf, sizeof(buf));
    if (strlen(buf) >= 1 && strlen(buf) <= 31 && isPrintableAscii(buf, false) && !strchr(buf, '#'))
        copyStr(s.adminPass, sizeof(s.adminPass), buf);

    uint8_t u = s_prefs.getUChar("mb_unit", MB_DEFAULT_UNIT);
    if (u >= 1 && u <= 247) s.unitId = u;
    uint16_t p = s_prefs.getUShort("mb_port", MB_DEFAULT_PORT);
    if (p >= 1 && p != WEB_PORT) s.mbPort = p;
    buf[0] = 0; s_prefs.getString("mb_allow", buf, sizeof(buf));
    if (buf[0] == '\0' || isUsableHostIP(buf)) copyStr(s.allowIp, sizeof(s.allowIp), buf);
    s.webEnabled = (s_prefs.getUChar("web_en", 1) != 0);
    s.failover = (s_prefs.getUChar("failover", 1) != 0);

    // cross-field: static config bigada hua ho to DHCP par girao (device unreachable na ho)
    if (!s.useDhcp && !validateStaticSet(s.ip, s.sn, s.gw, s.dns, NULL, 0))
        s.useDhcp = true;
}

void settingsInit()
{
    s_mtx = xSemaphoreCreateMutex();
    s_nvsReady = s_prefs.begin(NVS_NAMESPACE, false);
    s_lastPersistOk = s_nvsReady;
    if (!s_nvsReady)
        logLine("[SYS_WARN] NVS init failed. Settings will not persist.");
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    loadAndSanitize(s_cur);
    xSemaphoreGive(s_mtx);
}

void settingsGet(Settings &out)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    out = s_cur;
    xSemaphoreGive(s_mtx);
}

uint32_t settingsVersion()
{
    return s_ver.load();
}

bool settingsIsDefaultPassword()
{
    bool r;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    r = constTimeEquals(s_cur.adminPass, DEFAULT_PASS, 32);
    xSemaphoreGive(s_mtx);
    return r;
}

void settingsTxnBegin(Settings &work)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY); // commit/abort par release
    work = s_cur;
}

bool settingsTxnCommit(const Settings &work, char *err, size_t errLen)
{
    bool ok = settingsValidate(work, err, errLen);
    // Password policy: purana (legacy, 1..31) password load par tolerate hota hai, par BADALNE par hamesha
    // passwordAcceptable() (6..31, no space, no '#') lagta hai - web, BT aur koi bhi naya caller same rule.
    if (ok && strcmp(work.adminPass, s_cur.adminPass) != 0 && !passwordAcceptable(work.adminPass))
    {
        appendErr(err, errLen, "Password must be 6-31 printable chars, no spaces, no '#'.");
        ok = false;
    }
    if (ok)
    {
        s_lastPersistOk = persist(work);
        if (!s_lastPersistOk)
            logLine("[SYS_ERR] Settings applied in RAM but NOT stored in flash (NVS unavailable/write failed).");
        s_cur = work;
        s_ver.fetch_add(1);
    }
    xSemaphoreGive(s_mtx);
    return ok;
}

void settingsTxnAbort()
{
    xSemaphoreGive(s_mtx);
}

bool settingsLastWritePersisted() { return s_lastPersistOk; }
bool settingsNvsReady() { return s_nvsReady; }

bool settingsFactoryReset()
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_nvsReady)
        s_prefs.clear();
    s_lastPersistOk = s_nvsReady;
    settingsDefaults(s_cur);
    s_ver.fetch_add(1);
    xSemaphoreGive(s_mtx);
    return true;
}
