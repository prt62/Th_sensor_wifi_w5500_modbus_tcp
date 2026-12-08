#include "BtCli.h"
#include "config.h"
#include "Settings.h"
#include "SharedState.h"
#include "Validate.h"
#include "Log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <esp_system.h>
#if __has_include("esp_random.h")
#include "esp_random.h"
#endif

namespace
{
// ---- auth state: sirf BT task ki (thread-confined) ---------------------------
bool     authed = false;
uint32_t lastAuthMs = 0;
uint8_t  failCount = 0;
uint8_t  lockRounds = 0;
uint32_t lockUntil = 0;

char     rxBuf[BT_RX_MAX + 1];
int      rxIdx = 0;
bool     rxOverflow = false;

void reportUpdate(bool ok, const char *okMsg, const char *err)
{
    if (ok)
    {
        logLine(okMsg);
        reqPost(REQ_NET_APPLY);
    }
    else
        logf("[ERR] %s", (err && err[0]) ? err : "Rejected.");
}

void doGet()
{
    Settings s;
    settingsGet(s);
    NetStatus ns = sharedGetNetStatus();
    RegSnapshot r = sharedReadRegs();
    IPAddress ia(ns.ip);
    char msg[640];
    if (authed)
    {
        lastAuthMs = millis();
        snprintf(msg, sizeof(msg),
                 "=== System Status ===\r\nFW: %s\r\nMAC: %s\r\nACTIVE: %s (Pref: %s)\r\nIP: %u.%u.%u.%u (%s)\r\n"
                 "FAILOVER: %s\r\nLAN MODE: %s\r\nSSID: %s\r\nPASS: %s\r\nMODBUS: port %u, slave ID %u, allow %s\r\nWEB: %s\r\nSENSOR: %s (T:%.2f H:%.1f)\r\n",
                 FW_VERSION, g_macStr, ns.activeIface == 2 ? "Wi-Fi" : "LAN", s.commMode == 2 ? "Wi-Fi" : "LAN",
                 (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3], ns.ipUp ? "up" : "no IP",
                 s.failover ? "on" : "off", s.useDhcp ? "DHCP" : "STATIC", s.wifiSsid, s.wifiPass[0] ? "****" : "(open)",
                 (unsigned)s.mbPort, (unsigned)s.unitId, s.allowIp[0] ? s.allowIp : "any",
                 s.webEnabled ? "enabled" : "disabled",
                 r.valid ? "OK" : "FAULT", r.temp / 100.0, r.hum / 10.0);
    }
    else
    {
        snprintf(msg, sizeof(msg),
                 "=== System Status (Public) ===\r\nAUTH: LOCKED\r\nMAC: %s\r\nACTIVE: %s\r\nSENSOR: %s\r\n",
                 g_macStr, ns.activeIface == 2 ? "Wi-Fi" : "LAN", r.valid ? "OK" : "FAULT");
    }
    logLine(msg);
}

void doHelp()
{
    logLine("AUTH,pass# GET# WIFI# LAN# DHCP# STATIC# IP,ip# NET,ip,sn,gw,dns# WIFI,ssid,pass# "
            "FAILOVER,0|1# ID,1-247# MBPORT,n# ALLOW,ip|ANY# WEB,0|1# PASS,new# CONFIG# LOG# REST# FACTORY#");
}

void doRescue()
{
    NetStatus ns = sharedGetNetStatus();
    IPAddress ia(ns.ip);
    if (ns.ipUp)
        logf("[CONFIG] Config page: http://%u.%u.%u.%u", (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3]);
    char pass[16];
    snprintf(pass, sizeof(pass), "%08lu", (unsigned long)(esp_random() % 100000000UL));
    rescueSetPass(pass);
    reqPost(REQ_RESCUE_START);
    logf("[CONFIG] Rescue Wi-Fi AP: %s_Setup_%s", DEVICE_BRAND, g_macTail);
    logf("[CONFIG] AP password: %s  (valid 10 min)", pass);
    logLine("[CONFIG] Connect, then open http://192.168.4.1  (login: admin / device password)");
}

void processCommand(char *cmd)
{
    if (cmd == NULL)
        return;
    char err[160];
    err[0] = '\0';

    if (strncmp(cmd, "AUTH,", 5) == 0)
    {
        if (failCount >= AUTH_MAX_FAILS)
        {
            if ((int32_t)(millis() - lockUntil) >= 0)
                failCount = 0;
            else
            {
                logLine("[AUTH_ERR] Locked out. Please wait.");
                return;
            }
        }
        Settings s;
        settingsGet(s);
        if (constTimeEquals(cmd + 5, s.adminPass, sizeof(s.adminPass)))
        {
            authed = true;
            failCount = 0;
            lockRounds = 0;
            lastAuthMs = millis();
            logLine("[AUTH] SUCCESS. Device Unlocked for 5 mins.");
        }
        else
        {
            failCount++;
            logLine("[AUTH] FAILED.");
            if (failCount >= AUTH_MAX_FAILS)
            {
                if (lockRounds < 4)
                    lockRounds++;
                uint32_t lockMs = 60000UL << (lockRounds - 1); // 60s, 120s, 240s, 480s
                lockUntil = millis() + lockMs;
                logf("[AUTH_ERR] Too many failures. Locked for %lus.", (unsigned long)(lockMs / 1000UL));
            }
        }
        memset(&s, 0, sizeof(s));
        return;
    }
    if (strcmp(cmd, "GET") == 0)
    {
        doGet();
        return;
    }
    if (!authed)
    {
        logLine("[ERR] Send AUTH,password# first.");
        return;
    }
    lastAuthMs = millis();

    if (strcmp(cmd, "HELP") == 0)
        doHelp();
    else if (strcmp(cmd, "CONFIG") == 0)
        doRescue();
    else if (strcmp(cmd, "WIFI") == 0)
    {
        bool ok = settingsUpdate([](Settings &s) { s.commMode = 2; return true; }, err, sizeof(err));
        reportUpdate(ok, "[CMD] Preferred Mode: Wi-Fi", err);
    }
    else if (strcmp(cmd, "LAN") == 0)
    {
        bool ok = settingsUpdate([](Settings &s) { s.commMode = 1; return true; }, err, sizeof(err));
        reportUpdate(ok, "[CMD] Preferred Mode: LAN", err);
    }
    else if (strcmp(cmd, "DHCP") == 0)
    {
        bool ok = settingsUpdate([](Settings &s) { s.useDhcp = true; return true; }, err, sizeof(err));
        reportUpdate(ok, "[CMD] IP MODE SET TO DHCP", err);
    }
    else if (strcmp(cmd, "STATIC") == 0)
    {
        bool ok = settingsUpdate([](Settings &s) { s.useDhcp = false; return true; }, err, sizeof(err));
        reportUpdate(ok, "[CMD] IP MODE SET TO STATIC", err);
    }
    else if (strcmp(cmd, "LOG") == 0)
    {
        bool now = !g_logLive.load();
        g_logLive.store(now);
        logLine(now ? "[CMD] Log STARTED" : "[CMD] Log STOPPED");
    }
    else if (strcmp(cmd, "FACTORY") == 0)
    {
        logLine("[CMD] FACTORY RESET! Restarting...");
        settingsFactoryReset();
        requestRestart(800);
    }
    else if (strcmp(cmd, "REST") == 0)
    {
        logLine("[CMD] RESTARTING...");
        requestRestart(800);
    }
    else if (strncmp(cmd, "PASS,", 5) == 0)
    {
        const char *np = cmd + 5;
        if (!passwordAcceptable(np))
            logLine("[ERR] Password must be 6-31 printable chars (no spaces, no '#').");
        else
        {
            bool ok = settingsUpdate([np](Settings &s) { copyStr(s.adminPass, sizeof(s.adminPass), np); return true; }, err, sizeof(err));
            if (ok)
            {
                authed = false; // session turant lock
                failCount = 0;
                lockRounds = 0;
                logLine("[CMD] PASSWORD UPDATED (web + Bluetooth). Session locked.");
            }
            else
                reportUpdate(false, "", err);
        }
    }
    else if (strncmp(cmd, "IP,", 3) == 0)
    {
        const char *ip = cmd + 3;
        if (strlen(ip) > 15 || !isUsableHostIP(ip))
            logLine("[ERR] Usage: IP,192.168.1.50#");
        else
        {
            bool ok = settingsUpdate([ip](Settings &s) {
                copyStr(s.ip, sizeof(s.ip), ip);
                s.useDhcp = false;
                return true; }, err, sizeof(err));
            reportUpdate(ok, "[CMD] STATIC IP SET (same IP for Wi-Fi and LAN)", err);
            if (!ok)
                logLine("[HINT] Subnet/gateway different? Use NET,ip,subnet,gateway,dns# then STATIC#");
        }
    }
    else if (strncmp(cmd, "NET,", 4) == 0)
    {
        char *c1 = strchr(cmd, ',');
        char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        char *c3 = c2 ? strchr(c2 + 1, ',') : NULL;
        char *c4 = c3 ? strchr(c3 + 1, ',') : NULL;
        if (c1 && c2 && c3 && c4)
        {
            *c2 = '\0';
            *c3 = '\0';
            *c4 = '\0';
            const char *ip = c1 + 1, *sn = c2 + 1, *gw = c3 + 1, *dns = c4 + 1;
            if (strlen(ip) > 15 || strlen(sn) > 15 || strlen(gw) > 15 || strlen(dns) > 15)
                logLine("[ERR] Invalid IP Configuration");
            else if (!validateStaticSet(ip, sn, gw, dns, err, sizeof(err)))
                logf("[ERR] %s", err);
            else
            {
                bool ok = settingsUpdate([&](Settings &s) {
                    copyStr(s.ip, sizeof(s.ip), ip);
                    copyStr(s.sn, sizeof(s.sn), sn);
                    copyStr(s.gw, sizeof(s.gw), gw);
                    copyStr(s.dns, sizeof(s.dns), dns);
                    return true; }, err, sizeof(err));
                reportUpdate(ok, "[CMD] STATIC NET CONFIG UPDATED", err);
            }
        }
        else
            logLine("[ERR] Usage: NET,ip,subnet,gateway,dns#");
    }
    else if (strncmp(cmd, "WIFI,", 5) == 0)
    {
        char *c1 = strchr(cmd, ',');
        char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (c1 && c2)
        {
            *c2 = '\0';
            const char *ssid = c1 + 1, *pw = c2 + 1;
            if (strlen(ssid) < 1 || strlen(ssid) > 32 || strlen(pw) > 63)
                logLine("[ERR] SSID 1-32 chars, PASS max 63 chars");
            else
            {
                bool ok = settingsUpdate([&](Settings &s) {
                    copyStr(s.wifiSsid, sizeof(s.wifiSsid), ssid);
                    copyStr(s.wifiPass, sizeof(s.wifiPass), pw);
                    return true; }, err, sizeof(err));
                reportUpdate(ok, "[CMD] WIFI UPDATED", err);
            }
        }
        else
            logLine("[ERR] Usage: WIFI,ssid,password#");
    }
    else if (strncmp(cmd, "FAILOVER,", 9) == 0)
    {
        if (strcmp(cmd + 9, "0") != 0 && strcmp(cmd + 9, "1") != 0)
            logLine("[ERR] Usage: FAILOVER,0# or FAILOVER,1#");
        else
        {
            bool en = (cmd[9] == '1');
            bool ok = settingsUpdate([en](Settings &s) { s.failover = en; return true; }, err, sizeof(err));
            reportUpdate(ok, en ? "[CMD] FAILOVER ENABLED" : "[CMD] FAILOVER DISABLED (stays on preferred interface)", err);
        }
    }
    else if (strncmp(cmd, "ID,", 3) == 0)
    {
        char *e;
        long v = strtol(cmd + 3, &e, 10);
        if (e == cmd + 3 || *e != '\0' || v < 1 || v > 247)
            logLine("[ERR] Slave ID must be 1-247");
        else
        {
            bool ok = settingsUpdate([v](Settings &s) { s.unitId = (uint8_t)v; return true; }, err, sizeof(err));
            reportUpdate(ok, "[CMD] MODBUS SLAVE ID UPDATED", err);
        }
    }
    else if (strncmp(cmd, "MBPORT,", 7) == 0)
    {
        char *e;
        long v = strtol(cmd + 7, &e, 10);
        if (e == cmd + 7 || *e != '\0' || v < 1 || v > 65535)
            logLine("[ERR] Port must be 1-65535");
        else
        {
            bool ok = settingsUpdate([v](Settings &s) { s.mbPort = (uint16_t)v; return true; }, err, sizeof(err));
            if (ok)
            {
                logLine("[CMD] MODBUS PORT UPDATED. Restarting to apply...");
                requestRestart(1200);
            }
            else
                reportUpdate(false, "", err);
        }
    }
    else if (strncmp(cmd, "ALLOW,", 6) == 0)
    {
        const char *v = cmd + 6;
        bool any = (strcmp(v, "ANY") == 0 || strcmp(v, "0") == 0 || strcmp(v, "0.0.0.0") == 0);
        if (!any && (strlen(v) > 15 || !isUsableHostIP(v)))
            logLine("[ERR] Usage: ALLOW,ip# or ALLOW,ANY#");
        else
        {
            bool ok = settingsUpdate([v, any](Settings &s) { copyStr(s.allowIp, sizeof(s.allowIp), any ? "" : v); return true; }, err, sizeof(err));
            reportUpdate(ok, any ? "[CMD] MODBUS CLIENT FILTER: any IP" : "[CMD] MODBUS CLIENT FILTER UPDATED", err);
        }
    }
    else if (strncmp(cmd, "WEB,", 4) == 0)
    {
        if (strcmp(cmd + 4, "0") != 0 && strcmp(cmd + 4, "1") != 0)
            logLine("[ERR] Usage: WEB,0# or WEB,1#");
        else
        {
            bool en = (cmd[4] == '1');
            bool ok = settingsUpdate([en](Settings &s) { s.webEnabled = en; return true; }, err, sizeof(err));
            reportUpdate(ok, en ? "[CMD] WEB CONFIG ENABLED" : "[CMD] WEB CONFIG DISABLED", err);
        }
    }
    else if (strncmp(cmd, "SERVER,", 7) == 0 || strncmp(cmd, "DATA,", 5) == 0 ||
             strncmp(cmd, "TEMP,", 5) == 0 || strncmp(cmd, "HUM,", 4) == 0)
        logLine("[INFO] Not used in Modbus TCP firmware (ignored).");
    else
        logLine("[ERR] Unknown command. Send HELP#");
}

void pollBluetooth()
{
    bool conn = btHasClient();
    static bool wasConn = false;
    if (authed && (uint32_t)(millis() - lastAuthMs) > AUTH_SESSION_MS)
    {
        authed = false;
        logLine("[SYS] Auth session timeout. Locked.");
    }
    if (wasConn && !conn)
    {
        authed = false; // naya client purani session inherit na kare
        rxIdx = 0;
        rxOverflow = false;
    }
    wasConn = conn;

    static uint32_t lastCharMs = 0;
    int processed = 0;
    while (btAvailable() > 0 && processed++ < 128)
    {
        int rc = btRead();
        if (rc < 0)
            break;
        char c = (char)rc;
        lastCharMs = millis();
        if (c == '\n' || c == '\r')
            continue;
        if (rxOverflow)
            continue;
        if (rxIdx < BT_RX_MAX)
            rxBuf[rxIdx++] = c;
        else
        {
            rxOverflow = true;
            logLine("[BT_ERR] Cmd too long.");
        }
    }

    if (rxIdx > 0 && (uint32_t)(millis() - lastCharMs) > 50) // 50 ms ka gap = command poora
    {
        if (!rxOverflow)
        {
            rxBuf[rxIdx] = '\0';
            char *lastHash = strrchr(rxBuf, '#');
            if (lastHash != NULL)
            {
                *lastHash = '\0';
                processCommand(rxBuf);
            }
            else
                logLine("[BT_ERR] Command format invalid (Missing # at the end)");
        }
        rxIdx = 0;
        rxOverflow = false;
        memset(rxBuf, 0, sizeof(rxBuf)); // AUTH/PASS/WIFI secrets RAM me na rahein
    }
}
} // namespace

void btTask(void *pv)
{
    (void)pv;
    for (;;)
    {
        hbBtBeat();
        pollBluetooth();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
