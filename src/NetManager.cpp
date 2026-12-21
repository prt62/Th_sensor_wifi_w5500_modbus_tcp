#include "NetManager.h"
#include "config.h"
#include "Settings.h"
#include "SharedState.h"
#include "Log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "NetPolicy.h"
#include "Validate.h"
#include "Transport.h"
#include "ModbusServer.h"
#include "WebConfig.h"
#include <WiFi.h>
#include <SPI.h>
#include <Ethernet.h>

namespace
{
    // ---- net-task-only state (koi aur task isko nahi chhoota) -------------------
    Settings S;
    uint32_t sVer = 0;
    uint8_t active = 2;
    bool serversRunning = false;
    bool rescue = false;
    uint32_t rescueStartMs = 0;
    char rescuePass[16] = "";
    bool ethHwOk = false;
    uint32_t lastWifiOkMs = 0;
    uint32_t lastFailoverChk = 0;
    bool lanWasUp = false;
    uint32_t lanUpSince = 0;
    uint32_t lastWifiForce = 0;
    uint32_t lastEthMaint = 0;
    uint32_t lastLanRetry = 0;
    uint32_t lastStatusPub = 0;
    uint16_t bootMbPort = 0;
    bool webWifiOn = false, webEthOn = false;
    bool netReady = false;
    bool ethDhcpActive = false; // DHCP se IP mila ho tabhi Ethernet.maintain() chalao
    uint32_t lastReadyChk = 0;
    uint32_t lastDhcpRetry = 0;
    uint32_t lastEthProbe = 0;
    IPAddress boundIp; // jis IP par servers start hue (IP badle to servers restart)

    Listener *lstWifiMb = nullptr, *lstEthMb = nullptr;
    Listener *lstWifiHttp = nullptr, *lstEthHttp = nullptr;
    ModbusServer mb;
    WebConfig web;
    char apName[32];

    bool netFieldsChanged(const Settings &a, const Settings &b)
    {
        return a.commMode != b.commMode || strcmp(a.wifiSsid, b.wifiSsid) != 0 || strcmp(a.wifiPass, b.wifiPass) != 0 ||
               a.useDhcp != b.useDhcp || strcmp(a.ip, b.ip) != 0 || strcmp(a.sn, b.sn) != 0 ||
               strcmp(a.gw, b.gw) != 0 || strcmp(a.dns, b.dns) != 0;
    }

    bool lanLinkUp()
    {
        return ethHwOk && Ethernet.linkStatus() == LinkON;
    }

    bool lanHasIp()
    {
        return lanLinkUp() && Ethernet.localIP() != IPAddress(0, 0, 0, 0);
    }

    // Ethernet 2.0.2: hardwareStatus() tab tak EthernetNoHardware deta hai jab tak W5100.init() na chala ho, aur init()
    // sirf Ethernet.begin() ya Ethernet.linkStatus() se chalta hai. Isliye pehle linkStatus() se chip ko init karo.
    bool ethProbe()
    {
        (void)Ethernet.linkStatus();
        ethHwOk = (Ethernet.hardwareStatus() != EthernetNoHardware);
        return ethHwOk;
    }

    IPAddress curIfaceIp()
    {
        return (active == 2) ? WiFi.localIP() : Ethernet.localIP();
    }

    // Wi-Fi radio mode = (STA chahiye?) + (rescue AP chahiye?)
    void applyWifiMode()
    {
        bool staNeeded = (active == 2 || S.commMode == 2) && S.wifiSsid[0] != '\0';
        wifi_mode_t m = WIFI_OFF;
        if (staNeeded)
            m = WIFI_STA;
        if (rescue)
            m = (m == WIFI_STA) ? WIFI_AP_STA : WIFI_AP;
        if (WiFi.getMode() != m)
            WiFi.mode(m);
    }

    void startWifi(bool force)
    {
        if (S.wifiSsid[0] == '\0')
        {
            logLine("[WIFI_ERR] No SSID configured.");
            applyWifiMode();
            return;
        }
        if (!force && WiFi.status() == WL_CONNECTED)
        {
            // Wi-Fi pehle se jura hua hai (failback ke time) - tod kar dobara jodne se extra outage hota tha
            applyWifiMode();
            return;
        }
        WiFi.persistent(false);
        WiFi.setAutoReconnect(true);
        char host[40];
        snprintf(host, sizeof(host), "%s-TH-%s", DEVICE_BRAND, g_macTail);
        WiFi.setHostname(host);
        applyWifiMode();
        bool staticOk = validateStaticSet(S.ip, S.sn, S.gw, S.dns, NULL, 0);
        if (!S.useDhcp && !staticOk)
            logLine("[WIFI_ERR] Saved static IP set is invalid. Using DHCP instead.");
        if (!S.useDhcp && staticOk)
        {
            IPAddress ip, sn, gw, dns;
            ip.fromString(S.ip);
            sn.fromString(S.sn);
            gw.fromString(S.gw);
            dns.fromString(S.dns);
            WiFi.config(ip, gw, sn, dns);
        }
        else
            WiFi.config(IPAddress(0, 0, 0, 0), IPAddress(0, 0, 0, 0), IPAddress(0, 0, 0, 0)); // DHCP wapas
        logf("[WIFI] Connecting to SSID: %s", S.wifiSsid);
        WiFi.disconnect();
        WiFi.begin(S.wifiSsid, S.wifiPass);
    }

    void startEthernet()
    {
        if (!ethProbe())
        {
            logLine("[ETH_ERR] W5500 not detected.");
            return;
        }
        if (Ethernet.linkStatus() != LinkON)
        {
            logLine("[ETH_ERR] Cable not connected or link down.");
            return;
        }
        lanWasUp = true; // link up dekh liya: netTask ise "naya link-up" samajh kar dobara init na kare
        ethDhcpActive = false;
        IPAddress sIp, sSn, sGw, sDns;
        sIp.fromString(S.ip);
        sSn.fromString(S.sn);
        sGw.fromString(S.gw);
        sDns.fromString(S.dns);
        // Saved IP set (static ya DHCP-fail fallback) apply karne se pehle dobara validate: kharab set kabhi lagu nahi hota.
        bool staticOk = validateStaticSet(S.ip, S.sn, S.gw, S.dns, NULL, 0);
        if (!S.useDhcp && !staticOk)
            logLine("[ETH_ERR] Saved static IP set is invalid. Using DHCP instead.");
        if (S.useDhcp || !staticOk)
        {
            logLine("[ETH] Trying to get IP via DHCP...");
            if (Ethernet.begin(g_ethMac, 2000, 1000) == 1)
                ethDhcpActive = true;
            else if (staticOk)
            {
                // Camera jaisa fallback: DHCP server nahi mila -> saved (default 192.168.1.100) static IP
                logf("[ETH] DHCP failed. Fallback to saved IP %s", S.ip);
                Ethernet.begin(g_ethMac, sIp, sDns, sGw, sSn);
            }
            else
                logLine("[ETH_ERR] DHCP failed and the saved fallback IP is invalid: NOT applied. Retrying DHCP later.");
        }
        else
        {
            logLine("[ETH] Applying static IP...");
            Ethernet.begin(g_ethMac, sIp, sDns, sGw, sSn);
        }
        if (lanHasIp())
        {
            IPAddress a = Ethernet.localIP();
            logf("[ETH] Connected! LAN IP: %u.%u.%u.%u", (unsigned)a[0], (unsigned)a[1], (unsigned)a[2], (unsigned)a[3]);
        }
    }

    void stopServers()
    {
        mb.detach();
        if (lstWifiMb)
            lstWifiMb->stop();
        if (lstEthMb)
            lstEthMb->stop();
        serversRunning = false;
    }

    void webOff()
    {
        if (webWifiOn)
        {
            web.setListener(0, nullptr);
            lstWifiHttp->stop();
            webWifiOn = false;
        }
        if (webEthOn)
        {
            web.setListener(1, nullptr);
            lstEthHttp->stop();
            webEthOn = false;
        }
        web.releaseAll();
    }

    bool ifaceIpReady();

    // Web listeners ka desired state: rescue AP hamesha (Wi-Fi), normal web sirf active interface par.
    void applyWeb()
    {
        bool wantWifi = rescue || (active == 2 && S.webEnabled && netReady);
        bool wantEth = (active == 1 && S.webEnabled && netReady);
        if (wantWifi != webWifiOn)
        {
            if (wantWifi)
            {
                lstWifiHttp->begin();
                web.setListener(0, lstWifiHttp);
            }
            else
            {
                web.setListener(0, nullptr);
                lstWifiHttp->stop();
            }
            webWifiOn = wantWifi;
        }
        if (wantEth != webEthOn)
        {
            if (wantEth)
            {
                lstEthHttp->begin();
                web.setListener(1, lstEthHttp);
            }
            else
            {
                web.setListener(1, nullptr);
                lstEthHttp->stop();
            }
            webEthOn = wantEth;
        }
    }

    void startServers()
    {
        Listener *mbL = (active == 2) ? lstWifiMb : lstEthMb;
        IPAddress me = curIfaceIp();
        boundIp = me;
        mb.setBindIp(me); // Modbus listener device ke apne IP par
        mbL->begin();
        mb.attach(mbL);
        serversRunning = true;
        logf("[SYS] Modbus TCP listening on %u.%u.%u.%u:%u (Slave ID %u)",
             (unsigned)me[0], (unsigned)me[1], (unsigned)me[2], (unsigned)me[3], (unsigned)S.mbPort, (unsigned)S.unitId);
        if (S.webEnabled)
            logf("[SYS] Config page: http://%u.%u.%u.%u", (unsigned)me[0], (unsigned)me[1], (unsigned)me[2], (unsigned)me[3]);
    }

    void activateInterface(uint8_t iface, bool force)
    {
        stopServers();
        webOff();
        netReady = false;
        active = iface;
        if (active == 2)
        {
            logLine("[SYS] Interface Active: Wi-Fi");
            startWifi(force);
        }
        else
        {
            logLine("[SYS] Interface Active: LAN");
            applyWifiMode();
            startEthernet();
        }
    }

    void startRescue()
    {
        rescueGetPass(rescuePass, sizeof(rescuePass));
        if (rescuePass[0] == '\0')
        {
            rescueSetState(RESCUE_FAILED);
            return;
        }
        rescue = true; // applyWifiMode() AP mode ke liye ye chahiye
        applyWifiMode();
        bool up = false;
        for (int i = 0; i < RESCUE_START_TRIES && !up; i++)
        {
            up = WiFi.softAP(apName, rescuePass, RESCUE_AP_CHANNEL, 0, 1); // natija check: pehle ignore hota tha
            if (!up)
            {
                logf("[SYS_ERR] Rescue AP start failed (attempt %d/%d).", i + 1, RESCUE_START_TRIES);
                delay(150);
            }
        }
        if (!up)
        {
            // AP nahi chala: "ON" mat bolo, state saaf karo, Wi-Fi mode wapas
            rescue = false;
            WiFi.softAPdisconnect(true);
            applyWifiMode();
            memset(rescuePass, 0, sizeof(rescuePass));
            rescueSetPass("");
            rescueSetState(RESCUE_FAILED);
            logLine("[SYS_ERR] Rescue AP could not be started. Giving up.");
            return;
        }
        rescueStartMs = millis(); // 10-min timeout asli start se
        rescueSetState(RESCUE_ON);
        logf("[SYS] Rescue AP ON: %s (10 min). Open http://192.168.4.1", apName);
    }

    void stopRescue()
    {
        if (!rescue)
        {
            rescueSetState(RESCUE_IDLE);
            return;
        }
        rescue = false;
        if (!WiFi.softAPdisconnect(true))
            logLine("[SYS_WARN] softAPdisconnect() reported failure; forcing Wi-Fi mode update.");
        applyWifiMode(); // rescue=false -> AP radio mode se bhi hata dete hain (softAPdisconnect fail ho tab bhi)
        memset(rescuePass, 0, sizeof(rescuePass));
        rescueSetPass("");
        rescueSetState(RESCUE_IDLE);
        logLine("[SYS] Rescue AP OFF.");
    }

    void publishStatus()
    {
        NetStatus ns;
        ns.activeIface = active;
        ns.rescueAp = rescue;
        ns.mbClients = mb.clients();
        if (active == 2)
        {
            ns.linkUp = (WiFi.status() == WL_CONNECTED);
            ns.ipUp = ns.linkUp;
            ns.ip = ns.ipUp ? (uint32_t)WiFi.localIP() : 0;
            ns.mask = ns.ipUp ? (uint32_t)WiFi.subnetMask() : 0;
        }
        else
        {
            ns.linkUp = lanLinkUp();
            ns.ipUp = lanHasIp();
            ns.ip = ns.ipUp ? (uint32_t)Ethernet.localIP() : 0;
            ns.mask = ns.ipUp ? (uint32_t)Ethernet.subnetMask() : 0;
        }
        sharedSetNetStatus(ns);
    }

    bool ifaceIpReady()
    {
        IPAddress cur;
        if (active == 2)
        {
            if (WiFi.status() != WL_CONNECTED)
                return false;
            cur = WiFi.localIP();
        }
        else
        {
            if (!lanHasIp())
                return false;
            cur = Ethernet.localIP();
        }
        // Static ho (ya LAN par DHCP-fallback static) to listener tabhi chalu jab interface ke paas wahi configured IP ho
        bool mustMatch = !S.useDhcp || (active == 1 && !ethDhcpActive);
        if (mustMatch)
        {
            IPAddress want;
            want.fromString(S.ip);
            return cur == want;
        }
        return true;
    }
} // namespace

void netInit()
{
    // W5500 hardware reset + SPI (sirf yahin, task start hone se pehle)
    pinMode(W5500_RST, OUTPUT);
    digitalWrite(W5500_RST, HIGH); // Q1 ON  -> RST LOW (reset)
    delay(50);
    digitalWrite(W5500_RST, LOW); // Q1 OFF -> RST HIGH (run)
    delay(200);
    SPI.begin(W5500_SCLK, W5500_MISO, W5500_MOSI, W5500_CS);
    Ethernet.init(W5500_CS);
    ethProbe(); // LAN hardware boot par hi detect (Wi-Fi primary me bhi)
    logLine(ethHwOk ? "[ETH] W5500 detected." : "[ETH_ERR] W5500 not detected.");

    settingsGet(S);
    sVer = settingsVersion();
    bootMbPort = S.mbPort;
    snprintf(apName, sizeof(apName), "%s_Setup_%s", DEVICE_BRAND, g_macTail);

    lstWifiMb = makeWifiListener(S.mbPort);
    lstEthMb = makeEthListener(S.mbPort);
    lstWifiHttp = makeWifiListener(WEB_PORT);
    lstEthHttp = makeEthListener(WEB_PORT);

    lastWifiOkMs = millis();
    active = S.commMode;
    activateInterface(S.commMode, true);
}

// Ek loop iteration (test hook: host test fake Ethernet/WiFi ke saath isko chalata hai).
void netStep()
{
    hbNetBeat();
    uint32_t now = millis();

    // ---- requests from other tasks ----
    uint32_t rq = reqTake(REQ_NET_APPLY | REQ_RESCUE_START | REQ_RESCUE_STOP);
    bool changed = false;
    uint32_t ver = settingsVersion();
    if ((rq & REQ_NET_APPLY) || ver != sVer)
    {
        Settings n;
        settingsGet(n);
        sVer = ver;
        changed = true;
        if (n.mbPort != bootMbPort)
        {
            logLine("[SYS] Modbus port changed. Restart needed.");
            requestRestart(1000);
        }
        bool commChanged = (n.commMode != S.commMode);
        bool netChanged = netFieldsChanged(S, n);
        bool webChanged = (n.webEnabled != S.webEnabled);
        S = n;
        if (commChanged)
            activateInterface(S.commMode, true);
        else if (netChanged)
            activateInterface(active, true); // sirf current interface ko naye config ke saath re-apply
        else if (webChanged)
            webOff(); // applyWeb() neeche naye setting ke hisaab se dobara chalu karega
    }
    if (rq & REQ_RESCUE_START)
        startRescue();
    if (rq & REQ_RESCUE_STOP)
        stopRescue();
    if (rescue && (uint32_t)(now - rescueStartMs) > RESCUE_AP_TIMEOUT_MS)
        stopRescue();

    // ---- failover / keepalive (har NET_CHECK_MS) ----
    if (now - lastFailoverChk >= NET_CHECK_MS)
    {
        lastFailoverChk = now;
        if (!ethHwOk && (uint32_t)(now - lastEthProbe) >= ETH_PROBE_MS)
        {
            lastEthProbe = now;
            ethProbe(); // W5500 boot par na mila ho to bhi dobara try (pehle kabhi recover nahi hota tha)
        }
        bool lanLink = lanLinkUp();
        bool lanJustUp = lanLink && !lanWasUp;
        if (lanJustUp)
            lanUpSince = now;
        lanWasUp = lanLink;
        if (lanJustUp && active == 1)
        {
            // Cable wapas / switch-router restart: purani DHCP lease ya IP bharose nahi - fresh bring-up
            logLine("[ETH] Link restored. Re-initialising LAN...");
            startEthernet();
        }
        bool lanStable = lanLink && (uint32_t)(now - lanUpSince) >= LAN_STABLE_MS;
        bool wifiCfg = (S.wifiSsid[0] != '\0');
        bool wifiConn = (WiFi.status() == WL_CONNECTED);
        if (wifiConn)
            lastWifiOkMs = now;

        uint8_t want = netSelectInterface(S.commMode, active, lanLink, lanStable, wifiCfg, wifiConn,
                                          (uint32_t)(now - lastWifiOkMs), WIFI_FAILOVER_MS, S.failover);
        if (want != active)
        {
            logLine(want == 2 ? "[FAILOVER] LAN down. Switching to Wi-Fi..." : "[FAILOVER] Switching to LAN...");
            activateInterface(want, false);
            if (want == 2)
                lastWifiOkMs = now;
        }
        else if (active == 2 && wifiCfg && !wifiConn &&
                 (uint32_t)(now - lastWifiOkMs) > WIFI_FORCE_RECONNECT_MS && (uint32_t)(now - lastWifiForce) > WIFI_FORCE_RECONNECT_MS)
        {
            lastWifiForce = now;
            logLine("[WIFI_WARN] Disconnected for 60s. Forcing reconnect...");
            WiFi.disconnect();
            WiFi.begin(S.wifiSsid, S.wifiPass);
        }

        // LAN: link aaya par IP nahi -> har 10 sec retry
        if (active == 1 && lanLink && Ethernet.localIP() == IPAddress(0, 0, 0, 0) && (uint32_t)(now - lastLanRetry) > 10000)
        {
            lastLanRetry = now;
            startEthernet();
        }
        // DHCP fail hokar fallback static IP par baithe hain (boot par router/DHCP late) -> periodically DHCP dobara
        if (active == 1 && lanLink && ethHwOk && S.useDhcp && !ethDhcpActive && mb.clients() == 0 &&
            (uint32_t)(now - lastDhcpRetry) > ETH_DHCP_RETRY_MS)
        {
            lastDhcpRetry = now;
            logLine("[ETH] On fallback IP. Retrying DHCP...");
            startEthernet();
        }
    }
    if (active == 1 && S.useDhcp && ethDhcpActive && ethHwOk && (uint32_t)(now - lastEthMaint) > 500)
    {
        lastEthMaint = now;
        Ethernet.maintain();
    }

    // ---- servers: IP milte hi start, IP jaate hi band (200 ms par check) ----
    if ((uint32_t)(now - lastReadyChk) >= 200)
    {
        lastReadyChk = now;
        netReady = ifaceIpReady();
        if (netReady && serversRunning && curIfaceIp() != boundIp)
        {
            logLine("[NET] Interface IP changed. Restarting servers.");
            stopServers();
        }
        if (netReady && !serversRunning)
            startServers();
        else if (!netReady && serversRunning)
            stopServers();
        applyWeb();
    }

    // ---- pump ----
    lstEthMb->idle();
    lstEthHttp->idle();
    mb.service(S, changed);
    web.service(S);

    if ((uint32_t)(now - lastStatusPub) >= 300)
    {
        lastStatusPub = now;
        publishStatus();
    }
}

void netTask(void *pv)
{
    (void)pv;
    for (;;)
    {
        netStep();
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}
