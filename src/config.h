#pragma once
// ============================================================================
//  config.h - saari compile-time settings ek jagah
// ============================================================================
#include <Arduino.h>

#define FW_VERSION      "V18.1-MBTCP"
#define DEVICE_BRAND    "Ajeevi"            // BT name / AP name / web page title me use hota hai
#define DEVICE_MODEL    "AJV-IOT-TEM-001"
#define NVS_NAMESPACE   "sensor_app"        // purane firmware wala hi namespace (settings compatible)

// ---- Pins -----------------------------------------------------------------
#define SENSOR_SDA      21
#define SENSOR_SCL      22
#define AM2301B_ADDR    0x38

#define W5500_MOSI      23
#define W5500_MISO      19
#define W5500_SCLK      18
#define W5500_CS        5
#define W5500_RST       25

#define LED_D3          14
#define LED_D4          12
#define WDT_DONE_PIN    33                  // TPL5010 DONE

// ---- Sensor ---------------------------------------------------------------
#define AVG_SAMPLES         5               // 5 samples * 2 sec = 10 sec average
#define SENSOR_PERIOD_MS    2000UL
#define SENSOR_CONV_MS      80UL
#define SENSOR_INIT_WAIT_MS 20UL

// ---- Modbus TCP -----------------------------------------------------------
// Input register map (address = register number - 30001):
//   30001 (addr 0) : Temperature, int16 signed, value = degC x 100
//   30002 (addr 1) : Humidity,    uint16,       value = %RH x 10
// FC 03 aur FC 04 dono isi table ko padhte hain.
#define MB_REG_COUNT        2
#define MB_DEFAULT_PORT     502
#define MB_DEFAULT_UNIT     1
#define MB_MAX_CLIENTS      4
#define MB_RX_BUF           260             // MBAP(7) + max PDU(253)
#define MB_IDLE_TIMEOUT_MS  60000UL
#define MB_TEMP_INVALID     0x7FFF          // sensor fault par temperature register ki value
#define MB_HUM_INVALID      0xFFFF          // sensor fault par humidity register ki value
#define MB_FRAME_TIMEOUT_MS 5000UL          // adhoora frame itni der me poora na ho to connection band (slow-drip DoS)
#define MB_EVICT_IDLE_MS    10000UL         // slots full ho aur koi client itni der se chup ho to naye client ke liye evict
#define MB_DATA_MAX_AGE_MS  15000UL         // itni der naya reading na aaye to "invalid"

// ---- Web config -----------------------------------------------------------
#define WEB_PORT            80
#define WEB_USER            "admin"
#define HTTP_REQ_MAX        3072
#define HTTP_BODY_MAX       1280
#define HTTP_TIMEOUT_MS     5000UL
#define WEB_AUTH_MAX_FAILS  5
#define WEB_LOCK_BASE_MS    30000UL
#define WEB_LOCK_MAX_MS     300000UL
#define CSRF_TTL_MS         600000UL

// ---- Bluetooth ------------------------------------------------------------
#define AUTH_SESSION_MS     300000UL
#define AUTH_MAX_FAILS      5
#define BT_RX_MAX           128

// ---- Admin password ---------------------------------------------------------------------------------------
// Factory default password (web login user "admin" + Bluetooth AUTH). Web page ya BT "PASS,new#" se badal sakte ho.
// Naya password flash (NVS) me save hota hai; FACTORY# reset karne par wapas yahi default lag jaata hai.
#define DEFAULT_ADMIN_PASS  "12345"
#define PASS_MIN_LEN        5
#define PASS_MAX_LEN        31

// ---- Credential provisioning (optional) -------------------------------------------------------------------
#define NVS_PROV_NAMESPACE  "provision"     // factory-written, factory reset isko NAHI chhoota
#define PROV_CODE_MIN       8               // optional per-device code: sirf Bluetooth pairing PIN (password nahi)
#define PROV_CODE_MAX       15              // BluetoothSerial::setPin() 16-byte buffer me bounds-check nahi karta -> 15 se zyada kabhi nahi
#ifndef DEV_PRINT_SETUP_CODE
#define DEV_PRINT_SETUP_CODE 0              // 1 = SIRF bench builds: unprovisioned device par code generate karke USB serial par ek baar print
#endif

// ---- Bluetooth link policy -------------------------------------------------------------------------------
// BluetoothSerial (arduino-esp32 2.0.17) SPP server ko ESP_SPP_SEC_NONE se start karta hai. 1 = sirf BONDED (paired) peers allow,
// baaki turant disconnect. Phone ko pehle device se pair karo (PIN maange to 1234, ya factory setup code agar diya ho).
#ifndef BT_REQUIRE_BONDING
#define BT_REQUIRE_BONDING  1
#endif
#define BT_MAX_BONDED       16

#define RESCUE_START_TRIES  3               // WiFi.softAP() fail ho to itni baar try
#define RESCUE_WAIT_MS      6000UL          // BT "CONFIG#" itni der tak AP ke asli natije ka intezar karta hai
#define BT_PARTIAL_TIMEOUT_MS 3000UL        // '#' na aaye to adhoora command itni der baad discard (command ab '#' par execute hota hai)

// ---- Network --------------------------------------------------------------
#define WIFI_FAILOVER_MS      10000UL       // Wi-Fi primary: itni der Wi-Fi down ho + LAN up ho to LAN par
#define WIFI_FORCE_RECONNECT_MS 60000UL     // Wi-Fi itni der down ho to dobara connect try
#define LAN_STABLE_MS         3000UL        // LAN wapas tabhi jab link itni der stable ho (cable flap se bachne ke liye)
#define ETH_DHCP_RETRY_MS     30000UL       // LAN fallback static IP par ho to itne gap se DHCP dobara try (jab koi Modbus client na ho)
#define ETH_PROBE_MS          5000UL        // W5500 detect na hua ho to itne gap se dobara probe
#define NET_CHECK_MS          500UL         // link/failover check interval
#define RESCUE_AP_TIMEOUT_MS  600000UL      // CONFIG# ke baad AP itni der chalega
#define RESCUE_AP_CHANNEL     1

// ---- Health / housekeeping ------------------------------------------------
#define TASK_STALL_LIMIT_MS   60000UL       // net/bt task itni der chup to WDT feed band
#define DAILY_RESTART_ENABLED 1
#define DAILY_RESTART_MS      86400000UL
#define LIVE_LOG_MAX_MS       300000UL
