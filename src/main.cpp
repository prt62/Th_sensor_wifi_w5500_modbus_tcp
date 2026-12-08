// ============================================================================
//  TH Sensor - Modbus TCP firmware (ESP32 + W5500 + AM2301B)
//  Modules: Settings, SharedState, Sensor, NetManager(+Transport, ModbusServer, WebConfig),
//           BtCli, Led, Watchdog, Log.   Details: README.md
//
//  Tasks:   loop()   (Core1) : sensor, LED, watchdog feed, live log, restart handling
//           netTask  (Core1) : Wi-Fi/LAN, failover, Modbus TCP server, web config  [network ka akela owner]
//           btTask   (Core0) : Bluetooth command line
// ============================================================================
#include <Arduino.h>
#include "config.h"
#include "Log.h"
#include "SharedState.h"
#include "Settings.h"
#include "Sensor.h"
#include "Led.h"
#include "Watchdog.h"
#include "NetManager.h"
#include "BtCli.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "Validate.h"
#include "esp_system.h"
#if __has_include("esp_mac.h")
#include "esp_mac.h"
#endif

static void printResetReason()
{
    esp_reset_reason_t rr = esp_reset_reason();
    const char *r = "UNKNOWN";
    switch (rr)
    {
    case ESP_RST_POWERON:  r = "POWERON (normal boot)"; break;
    case ESP_RST_EXT:      r = "EXT_PIN"; break;
    case ESP_RST_SW:       r = "SW (esp_restart)"; break;
    case ESP_RST_PANIC:    r = "PANIC (crash)"; break;
    case ESP_RST_INT_WDT:  r = "INT_WDT"; break;
    case ESP_RST_TASK_WDT: r = "TASK_WDT"; break;
    case ESP_RST_WDT:      r = "WDT"; break;
    case ESP_RST_DEEPSLEEP:r = "DEEPSLEEP wake"; break;
    case ESP_RST_BROWNOUT: r = "BROWNOUT (power dip!)"; break;
    default: break;
    }
    logf("*** RESET REASON: %d - %s ***", (int)rr, r);
}

void setup()
{
    logInit();
    Serial.begin(115200);
    delay(500);
    sharedInit();
    printResetReason();
    logf("--- %s T&H Sensor %s (Modbus TCP) ---", DEVICE_BRAND, FW_VERSION);

    ledInit();
    wdtInit();
    settingsInit();

    uint64_t chipid = ESP.getEfuseMac();
    uint8_t *mac = (uint8_t *)&chipid;
    snprintf(g_macStr, sizeof(g_macStr), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    copyStr(g_macTail, sizeof(g_macTail), g_macStr + 8);
    esp_read_mac(g_ethMac, ESP_MAC_ETH);

    sensorInit();

    char btName[40];
    snprintf(btName, sizeof(btName), "%s_TH_%s", DEVICE_BRAND, g_macTail);
    btBegin(btName);

    netInit(); // W5500 + interface bring-up (g_macTail/g_ethMac ke baad)

    xTaskCreatePinnedToCore(netTask, "netTask", 10240, NULL, 1, NULL, 1);
    xTaskCreatePinnedToCore(btTask, "btTask", 6144, NULL, 1, NULL, 0);
    logLine("[SYS] Boot complete.");
}

static void liveLogTick()
{
    static bool wasActive = false;
    static uint32_t since = 0, lastPrint = 0;
    if (!g_logLive.load())
    {
        wasActive = false;
        return;
    }
    if (!wasActive)
    {
        wasActive = true;
        since = millis();
    }
    if ((uint32_t)(millis() - since) > LIVE_LOG_MAX_MS)
    {
        g_logLive.store(false);
        wasActive = false;
        logLine("[SYS_WARN] Live Log Auto-Stopped to prevent BT Crash.");
        return;
    }
    if ((uint32_t)(millis() - lastPrint) < 1000)
        return;
    lastPrint = millis();

    RegSnapshot r = sharedReadRegs();
    NetStatus ns = sharedGetNetStatus();
    IPAddress ia(ns.ip);
    if (!ns.ipUp)
        logf("[LOG] %s down - waiting for network...", ns.activeIface == 2 ? "Wi-Fi" : "LAN");
    else if (r.valid)
        logf("\r\n=========================\r\nTemperature : %.2f C\r\nHumidity    : %.1f %%\r\nMode        : %s\r\nIP          : %u.%u.%u.%u\r\nModbus clients: %u\r\n=========================",
             r.temp / 100.0, r.hum / 10.0, ns.activeIface == 2 ? "Wi-Fi" : "LAN",
             (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3], (unsigned)ns.mbClients);
    else
        logLine("[LOG] SENSOR FAULT - Modbus returns invalid markers.");
}

void loop()
{
    sensorService();
    ledService();
    wdtService();
    liveLogTick();

    if (restartDue())
    {
        logLine("[SYS] Restarting...");
        delay(200);
        esp_restart();
    }
#if DAILY_RESTART_ENABLED
    if (millis() > DAILY_RESTART_MS)
    {
        logLine("[SYS] 24-Hour Uptime Reached. Auto-Restarting...");
        delay(500);
        esp_restart();
    }
#endif
    vTaskDelay(pdMS_TO_TICKS(5));
}
