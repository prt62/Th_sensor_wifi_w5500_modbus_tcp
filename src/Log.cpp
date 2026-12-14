#include "Log.h"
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

void logInit()
{
    s_mtx = xSemaphoreCreateMutex();
}

void logLine(const char *msg)
{
    if (msg == NULL)
        return;
    LogLock l;
    Serial.println(msg);
    if (s_btAuthed.load() && s_bt.hasClient())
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
    if (s_bt.hasClient())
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
    LogLock l;
    s_bt.begin(name);
}

bool btHasClient()
{
    LogLock l;
    return s_bt.hasClient();
}

int btAvailable()
{
    LogLock l;
    return s_bt.available();
}

int btRead()
{
    LogLock l;
    return s_bt.read();
}
