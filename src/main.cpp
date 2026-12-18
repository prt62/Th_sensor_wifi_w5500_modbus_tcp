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

static TaskHandle_t g_hNet = NULL, g_hBt = NULL;

void setup()
{
    bool logMutexOk = logInit(); // false: logging bina lock chalegi (sirf lines mix ho sakti hain)
    Serial.begin(115200);
    delay(500);
    sharedInit();
    printResetReason();
    logf("--- %s T&H Sensor %s (Modbus TCP) ---", DEVICE_BRAND, FW_VERSION);

    ledInit();
    wdtInit();
    wdtFeedNow();
    if (!settingsInit())
    {
        // Settings mutex ke bina saved config load/update safe nahi (galat Slave ID/port ke saath chalna bhi theek nahi).
        // Heap kami hi wajah hogi: saaf error de kar reboot (TPL5010 + restart dono recovery dete hain).
        logf("[SYS_ERR] Settings init failed (mutex). Free heap=%u. Rebooting.", (unsigned)ESP.getFreeHeap());
        delay(1000);
        esp_restart();
    }
    wdtFeedNow();
    if (!logMutexOk)
        logLine("[SYS_WARN] Log mutex missing: log lines may interleave.");

    uint64_t chipid = ESP.getEfuseMac();
    uint8_t *mac = (uint8_t *)&chipid;
    snprintf(g_macStr, sizeof(g_macStr), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    copyStr(g_macTail, sizeof(g_macTail), g_macStr + 8);
    esp_read_mac(g_ethMac, ESP_MAC_ETH);

    sensorInit();
    wdtFeedNow();

    char btName[40];
    snprintf(btName, sizeof(btName), "%s_TH_%s", DEVICE_BRAND, g_macTail);
    btBegin(btName);
    wdtFeedNow();

    netInit(); // W5500 + interface bring-up (g_macTail/g_ethMac ke baad)
    wdtFeedNow();

    BaseType_t okNet = xTaskCreatePinnedToCore(netTask, "netTask", 10240, NULL, 1, &g_hNet, 1);
    BaseType_t okBt = xTaskCreatePinnedToCore(btTask, "btTask", 6144, NULL, 1, &g_hBt, 0);
    if (okNet != pdPASS || okBt != pdPASS)
    {
        // Bina network task ke device "zinda" dikhta par kaam ka nahi - saaf error de kar reboot.
        logf("[SYS_ERR] Task creation failed (net=%d bt=%d, free heap=%u). Rebooting.",
             (int)okNet, (int)okBt, (unsigned)ESP.getFreeHeap());
        delay(1000);
        esp_restart();
    }
    logLine("[SYS] Boot complete.");
}

// Heap / stack diagnostics: har 10 min ek line (field me slow leak / stack kami dikhane ke liye)
static void healthLogTick()
{
    static uint32_t last = 0;
    if ((uint32_t)(millis() - last) < 600000UL)
        return;
    last = millis();
    logf("[HEALTH] up=%lus heap free=%u min=%u maxblk=%u | stack hwm(words) net=%u bt=%u",
         (unsigned long)(millis() / 1000UL), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
         (unsigned)ESP.getMaxAllocHeap(),
         g_hNet ? (unsigned)uxTaskGetStackHighWaterMark(g_hNet) : 0u,
         g_hBt ? (unsigned)uxTaskGetStackHighWaterMark(g_hBt) : 0u);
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
    healthLogTick();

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
