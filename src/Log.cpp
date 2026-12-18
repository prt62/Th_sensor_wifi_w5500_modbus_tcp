#include "Log.h"
#include "config.h"
#include "Settings.h"
#include "BluetoothSerial.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdarg.h>

#include <atomic>
static BluetoothSerial  s_bt;
static std::atomic<bool> s_btAuthed{false};
static SemaphoreHandle_t s_mtx = NULL;

// LOCK ORDER: logMutex ek "leaf" lock hai - iske andar koi aur lock kabhi nahi liya jaata.
struct LogLock
{
    bool held;
    LogLock() : held(false)
    {
        if (s_mtx != NULL)
            held = (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE);
    }
    ~LogLock()
    {
        if (held)
            xSemaphoreGive(s_mtx);
    }
};

// ---- Bluetooth peer policy ------------------------------------------------------------------------------------
// arduino-esp32 2.0.17 SPP server ko ESP_SPP_SEC_NONE se start karta hai (BluetoothSerial.cpp:271) -> bina pairing ke
// koi bhi connect kar leta. Isliye: (1) fixed pairing PIN (setup code), (2) SPP open par peer ka address bonded list se
// match; na mile to esp_spp_disconnect() (non-blocking; BluetoothSerial::disconnect() 10 s tak ruk sakta hai).
#if BT_REQUIRE_BONDING
static std::atomic<bool>     s_peerPending{false};
static std::atomic<bool>     s_peerOk{false};
static std::atomic<uint32_t> s_peerHandle{0};
static uint8_t               s_peerBda[6];

// BT stack task ke context me chalta hai: sirf flags/copy, koi blocking call nahi.
static void sppEvent(esp_spp_cb_event_t ev, esp_spp_cb_param_t *p)
{
    if (ev == ESP_SPP_SRV_OPEN_EVT && p->srv_open.status == ESP_SPP_SUCCESS)
    {
        if (s_peerHandle.load() != 0)
            return; // doosra connection: library khud use disconnect karti hai; pehle (legit) session ko mat chhedo
        memcpy(s_peerBda, p->srv_open.rem_bda, 6);
        s_peerHandle.store(p->srv_open.handle);
        s_peerOk.store(false);
        s_peerPending.store(true);
    }
    else if (ev == ESP_SPP_CLOSE_EVT && p->close.handle == s_peerHandle.load())
    {
        s_peerHandle.store(0);
        s_peerOk.store(false);
        s_peerPending.store(false);
    }
}

static bool bondedContains(const uint8_t bda[6])
{
    static esp_bd_addr_t list[BT_MAX_BONDED]; // static: heap nahi
    int n = BT_MAX_BONDED;
    if (esp_bt_gap_get_bond_device_list(&n, list) != ESP_OK)
        return false; // fail closed
    for (int i = 0; i < n && i < BT_MAX_BONDED; i++)
        if (memcmp(list[i], bda, 6) == 0)
            return true;
    return false;
}
#endif

static bool peerAllowed()
{
#if BT_REQUIRE_BONDING
    return s_bt.hasClient() && s_peerOk.load();
#else
    return s_bt.hasClient();
#endif
}

bool logInit()
{
    s_mtx = xSemaphoreCreateMutex();
    if (s_mtx == NULL)
    {
        Serial.begin(115200);
        Serial.println("[SYS_ERR] Log mutex creation failed: logging runs unlocked.");
        return false;
    }
    return true;
}

void logLine(const char *msg)
{
    if (msg == NULL)
        return;
    LogLock l;
    Serial.println(msg);
    if (s_btAuthed.load() && peerAllowed())
    {
        s_bt.print(msg);
        s_bt.print("\r\n");
    }
}

void btSetAuthed(bool authed) { s_btAuthed.store(authed); }

void btReply(const char *msg)
{
    if (msg == NULL)
        return;
    LogLock l;
    Serial.println(msg);
    if (peerAllowed())
    {
        s_bt.print(msg);
        s_bt.print("\r\n");
    }
}

void btReplyPrivate(const char *msg)
{
    if (msg == NULL)
        return;
    LogLock l;
    if (peerAllowed()) // Serial par echo NAHI
    {
        s_bt.print(msg);
        s_bt.print("\r\n");
    }
}

void btReplyf(const char *fmt, ...)
{
    char buf[640];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    btReply(buf);
}

void btReplyfPrivate(const char *fmt, ...)
{
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    btReplyPrivate(buf);
    memset(buf, 0, sizeof(buf));
}

void logf(const char *fmt, ...)
{
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logLine(buf);
}

void btBegin(const char *name)
{
    char pin[PROV_CODE_MAX + 1];
    bool havePin = settingsGetPairingPin(pin, sizeof(pin)); // setup code <= 15 chars (setPin buffer 16 bytes, no bounds check)
    LogLock l;
    if (havePin)
        s_bt.setPin(pin); // begin() se PEHLE (isReady() BT start na ho to turant false: setup() block nahi hota)
    memset(pin, 0, sizeof(pin));
#if BT_REQUIRE_BONDING
    s_bt.register_callback(sppEvent);
#endif
    s_bt.begin(name);
}

void btService()
{
#if BT_REQUIRE_BONDING
    if (s_peerHandle.load() != 0 && !s_bt.hasClient())
    {
        // Library kahta hai koi client nahi, par humne handle yaad rakha hai (CLOSE event miss hua): stale state saaf karo,
        // warna agla connection "doosra attempt" samajh kar ignore ho jaata aur BT reboot tak atak jaata.
        s_peerHandle.store(0);
        s_peerOk.store(false);
        s_peerPending.store(false);
        return;
    }
    if (!s_peerPending.load())
        return;
    uint8_t bda[6];
    memcpy(bda, s_peerBda, 6);
    uint32_t h = s_peerHandle.load();
    bool ok = bondedContains(bda);
    s_peerPending.store(false);
    if (ok)
    {
        s_peerOk.store(true);
        return;
    }
    esp_spp_disconnect(h); // non-blocking
    {
        LogLock l;
        while (s_bt.available() > 0) // is dauraan aaya data phenk do
            s_bt.read();
    }
    logLine("[BT_SEC] Unpaired Bluetooth peer rejected (pair first; PIN = setup code on label).");
#endif
}

bool btHasClient()
{
    LogLock l;
    return peerAllowed();
}

int btAvailable()
{
    LogLock l;
    return peerAllowed() ? s_bt.available() : 0;
}

int btRead()
{
    LogLock l;
    return peerAllowed() ? s_bt.read() : -1;
}
