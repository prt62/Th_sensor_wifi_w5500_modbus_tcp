#include "SharedState.h"
#include "config.h"
#include "Validate.h"
#include <math.h>
#include "freertos/FreeRTOS.h"

char    g_macStr[13] = "000000000000";
char    g_macTail[5] = "0000";
uint8_t g_ethMac[6]  = {0};

std::atomic<bool> g_logLive{false};

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static RegSnapshot  s_regs = {(int16_t)MB_TEMP_INVALID, (uint16_t)MB_HUM_INVALID, false};
static uint32_t     s_regsMs = 0;
static bool         s_regsEver = false;
static NetStatus    s_net = {2, false, false, 0, false, 0, 0};
static std::atomic<uint8_t> s_rescueState{RESCUE_IDLE};
static char         s_rescuePass[16] = "";

static std::atomic<uint32_t> s_req{0};
static std::atomic<uint32_t> s_hbNet{0};
static std::atomic<uint32_t> s_hbBt{0};
static std::atomic<uint32_t> s_restartAt{0};
static std::atomic<bool>     s_restartPending{false};

void sharedInit()
{
    uint32_t now = millis();
    s_hbNet.store(now);
    s_hbBt.store(now);
}

void sharedPublishSensor(bool valid, float t, float h)
{
    int16_t  it = (int16_t)MB_TEMP_INVALID;
    uint16_t ih = (uint16_t)MB_HUM_INVALID;
    if (valid)
    {
        long a = lroundf(t * 100.0f);
        if (a < -4000) a = -4000;
        if (a > 8000)  a = 8000;
        long b = lroundf(h * 10.0f);
        if (b < 0)    b = 0;
        if (b > 1000) b = 1000;
        it = (int16_t)a;
        ih = (uint16_t)b;
    }
    portENTER_CRITICAL(&s_mux);
    s_regs.valid = valid;
    s_regs.temp = it;
    s_regs.hum = ih;
    s_regsMs = millis();
    s_regsEver = true;
    portEXIT_CRITICAL(&s_mux);
}

RegSnapshot sharedReadRegs()
{
    RegSnapshot r;
    uint32_t ms;
    bool ever;
    portENTER_CRITICAL(&s_mux);
    r = s_regs;
    ms = s_regsMs;
    ever = s_regsEver;
    portEXIT_CRITICAL(&s_mux);
    // loop task hang ho gaya / reading aani band -> purani value "valid" ban ke na jaye
    if (!ever || (uint32_t)(millis() - ms) > MB_DATA_MAX_AGE_MS)
    {
        r.valid = false;
        r.temp = (int16_t)MB_TEMP_INVALID;
        r.hum = (uint16_t)MB_HUM_INVALID;
    }
    return r;
}

void sharedSetNetStatus(const NetStatus &s)
{
    portENTER_CRITICAL(&s_mux);
    s_net = s;
    portEXIT_CRITICAL(&s_mux);
}

NetStatus sharedGetNetStatus()
{
    NetStatus s;
    portENTER_CRITICAL(&s_mux);
    s = s_net;
    portEXIT_CRITICAL(&s_mux);
    return s;
}

void reqPost(uint32_t bits)
{
    s_req.fetch_or(bits);
}

uint32_t reqTake(uint32_t mask)
{
    uint32_t cur = s_req.load();
    while (!s_req.compare_exchange_weak(cur, cur & ~mask))
    {
    }
    return cur & mask;
}

void requestRestart(uint32_t delayMs)
{
    s_restartAt.store(millis() + delayMs);
    s_restartPending.store(true);
}

bool restartDue()
{
    if (!s_restartPending.load())
        return false;
    return (int32_t)(millis() - s_restartAt.load()) >= 0;
}

void hbNetBeat() { s_hbNet.store(millis()); }
void hbBtBeat()  { s_hbBt.store(millis()); }
uint32_t hbNetAgeMs() { return (uint32_t)(millis() - s_hbNet.load()); }
uint32_t hbBtAgeMs()  { return (uint32_t)(millis() - s_hbBt.load()); }

void rescueSetState(RescueState s) { s_rescueState.store((uint8_t)s); }
RescueState rescueGetState() { return (RescueState)s_rescueState.load(); }

void rescueSetPass(const char *pass)
{
    portENTER_CRITICAL(&s_mux);
    copyStr(s_rescuePass, sizeof(s_rescuePass), pass);
    portEXIT_CRITICAL(&s_mux);
}

void rescueGetPass(char *out, size_t n)
{
    portENTER_CRITICAL(&s_mux);
    copyStr(out, n, s_rescuePass);
    portEXIT_CRITICAL(&s_mux);
}
