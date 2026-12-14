#include "Watchdog.h"
#include "config.h"
#include "SharedState.h"

void wdtInit()
{
    pinMode(WDT_DONE_PIN, OUTPUT);
    digitalWrite(WDT_DONE_PIN, LOW);
}

void wdtFeedNow()
{
    digitalWrite(WDT_DONE_PIN, HIGH);
    delayMicroseconds(50);
    digitalWrite(WDT_DONE_PIN, LOW);
}

void wdtService()
{
    static uint32_t lastFeed = 0; // sirf loop task - single owner, lock ki zaroorat nahi
    if (hbNetAgeMs() > TASK_STALL_LIMIT_MS || hbBtAgeMs() > TASK_STALL_LIMIT_MS)
        return;
    if (millis() - lastFeed > 1000)
    {
        lastFeed = millis();
        wdtFeedNow();
    }
}
