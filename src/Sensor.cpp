#include "Sensor.h"
#include "config.h"
#include "SharedState.h"
#include "Log.h"
#include <Wire.h>

enum SensorPhase { SENSOR_IDLE, SENSOR_WAIT_INIT, SENSOR_WAIT_CONV };

static SensorPhase   s_phase = SENSOR_IDLE;
static uint32_t      s_phaseStart = 0;
static uint32_t      s_lastRead = 0;
static float         s_t[AVG_SAMPLES];
static float         s_h[AVG_SAMPLES];
static int           s_idx = 0;
static bool          s_full = false;
static uint8_t       s_failCount = 0;
static uint8_t       s_goodCount = 0;
static bool          s_publishedValid = false;

static uint8_t crc8Aht(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0xFF;
    for (uint8_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

static void resetAveraging()
{
    s_idx = 0;
    s_full = false;
    for (int i = 0; i < AVG_SAMPLES; i++)
    {
        s_t[i] = 0.0f;
        s_h[i] = 0.0f;
    }
}

static void triggerMeasurement()
{
    Wire.beginTransmission(AM2301B_ADDR);
    Wire.write(0xAC);
    Wire.write(0x33);
    Wire.write(0x00);
    Wire.endTransmission();
    s_phase = SENSOR_WAIT_CONV;
    s_phaseStart = millis();
}

static void markFailure()
{
    s_goodCount = 0;
    if (s_failCount < 3)
        s_failCount++;
    if (s_failCount >= 3)
    {
        if (s_publishedValid)
            resetAveraging(); // purani readings naye average me mix na ho
        s_publishedValid = false;
        sharedPublishSensor(false, 0.0f, 0.0f);
    }
}

static void collectResult()
{
    float t = NAN, h = NAN;
    uint8_t got = Wire.requestFrom((uint8_t)AM2301B_ADDR, (uint8_t)7);
    if (got == 7 && Wire.available() >= 7)
    {
        uint8_t d[7];
        for (int i = 0; i < 7; i++)
            d[i] = (uint8_t)Wire.read();
        if (crc8Aht(d, 6) == d[6] && (d[0] & 0x80) == 0)
        {
            uint32_t hr = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (uint32_t)(d[3] >> 4);
            uint32_t tr = (((uint32_t)(d[3] & 0x0F)) << 16) | ((uint32_t)d[4] << 8) | (uint32_t)d[5];
            h = ((float)hr * 100.0f) / 1048576.0f;
            t = ((float)tr * 200.0f) / 1048576.0f - 50.0f;
        }
    }
    while (Wire.available())
        (void)Wire.read();

    if (!isnan(t) && !isnan(h) && t >= -40.0f && t <= 80.0f && h >= 0.0f && h <= 100.0f)
    {
        s_failCount = 0;
        s_t[s_idx] = t;
        s_h[s_idx] = h;
        if (++s_idx >= AVG_SAMPLES)
        {
            s_idx = 0;
            s_full = true;
        }
        if (s_goodCount < 3)
            s_goodCount++;

        if (s_goodCount >= 3) // sensor stable hone ke baad hi ~10 sec ka average publish
        {
            int count = s_full ? AVG_SAMPLES : s_idx;
            if (count > 0)
            {
                float st = 0, sh = 0;
                for (int i = 0; i < count; i++)
                {
                    st += s_t[i];
                    sh += s_h[i];
                }
                sharedPublishSensor(true, st / count, sh / count);
                s_publishedValid = true;
            }
        }
    }
    else
        markFailure();
}

void sensorInit()
{
    Wire.begin(SENSOR_SDA, SENSOR_SCL);
    Wire.setTimeOut(50); // I2C line atak jaye to loop block na ho
    resetAveraging();
    s_lastRead = millis();
}

void sensorService()
{
    switch (s_phase)
    {
    case SENSOR_IDLE:
    {
        if (millis() - s_lastRead < SENSOR_PERIOD_MS)
            return;
        s_lastRead = millis();

        uint8_t status = 0;
        bool ok = false;
        Wire.beginTransmission(AM2301B_ADDR);
        Wire.write(0x71);
        if (Wire.endTransmission() == 0 &&
            Wire.requestFrom((uint8_t)AM2301B_ADDR, (uint8_t)1) == 1 && Wire.available())
        {
            status = (uint8_t)Wire.read();
            ok = true;
        }
        if (!ok)
        {
            markFailure();
            return;
        }
        if ((status & 0x08) == 0) // calibration bit set nahi -> init command
        {
            logLine("[SENSOR] Not calibrated. Sending init command...");
            Wire.beginTransmission(AM2301B_ADDR);
            Wire.write(0xBE);
            Wire.write(0x08);
            Wire.write(0x00);
            Wire.endTransmission();
            s_phase = SENSOR_WAIT_INIT;
            s_phaseStart = millis();
            return;
        }
        triggerMeasurement();
        return;
    }
    case SENSOR_WAIT_INIT:
        if (millis() - s_phaseStart >= SENSOR_INIT_WAIT_MS)
            triggerMeasurement();
        return;
    case SENSOR_WAIT_CONV:
        if (millis() - s_phaseStart < SENSOR_CONV_MS)
            return;
        collectResult();
        s_phase = SENSOR_IDLE;
        return;
    }
}
