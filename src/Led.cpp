#include "Led.h"
#include "config.h"
#include "SharedState.h"

void ledInit()
{
    pinMode(LED_D3, OUTPUT);
    pinMode(LED_D4, OUTPUT);
    digitalWrite(LED_D3, LOW);
    digitalWrite(LED_D4, LOW);
}

void ledService()
{
    static int8_t lastD3 = -1, lastD4 = -1;
    NetStatus ns = sharedGetNetStatus();
    uint32_t now = millis();
    int d3 = LOW, d4 = LOW;

    bool wifiOk = (ns.activeIface == 2) && ns.ipUp;
    bool lanOk  = (ns.activeIface == 1) && ns.ipUp;

    if (ns.rescueAp)            // Rescue/config AP: D3 aur D4 baari-baari
    {
        bool b = (now % 1000) < 500;
        d3 = b ? HIGH : LOW;
        d4 = b ? LOW : HIGH;
    }
    else if (wifiOk)            // Wi-Fi: D3 steady, D4 blink
    {
        d3 = HIGH;
        d4 = ((now % 1000) < 500) ? HIGH : LOW;
    }
    else if (lanOk)             // LAN: D4 steady, D3 blink
    {
        d4 = HIGH;
        d3 = ((now % 1000) < 500) ? HIGH : LOW;
    }
    else                        // no network: dono tez blink
    {
        bool b = (now % 400) < 200;
        d3 = d4 = b ? HIGH : LOW;
    }

    if (d3 != lastD3) { digitalWrite(LED_D3, d3); lastD3 = (int8_t)d3; }
    if (d4 != lastD4) { digitalWrite(LED_D4, d4); lastD4 = (int8_t)d4; }
}
