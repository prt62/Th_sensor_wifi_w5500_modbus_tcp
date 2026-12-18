#pragma once
// ============================================================================
//  SharedState - cores/tasks ke beech data ka SAARA aana-jaana yahin se hota hai.
//
//  Race-free design ke rules:
//   * Sensor data     : single writer (loop task), readers net task. Chhoti struct,
//                       portMUX spinlock ke andar copy -> reader ko hamesha consistent
//                       (temp, hum, valid) trio milta hai.
//   * Net status      : single writer (net task), readers LED + BT. Same spinlock method.
//   * Requests        : BT/Web -> net task / loop, std::atomic bitmask se (koi lock nahi).
//   * Heartbeats      : std::atomic<uint32_t>.
//  Network objects (WiFi/Ethernet/clients) sirf net task chhoota hai.
// ============================================================================
#include <Arduino.h>
#include <atomic>

struct RegSnapshot
{
    int16_t  temp;   // degC x 100
    uint16_t hum;    // %RH x 10
    bool     valid;
};

struct NetStatus
{
    uint8_t  activeIface; // 1 = LAN, 2 = Wi-Fi
    bool     linkUp;      // LAN link ya Wi-Fi associated
    bool     ipUp;        // IP mil chuka hai
    uint32_t ip;          // IPAddress ki uint32 form
    bool     rescueAp;    // CONFIG# wala AP chal raha hai
    uint8_t  mbClients;   // connected Modbus clients
    uint32_t mask;        // active interface ka subnet mask (IPAddress uint32); 0 = maloom nahi
};

enum : uint32_t
{
    REQ_NET_APPLY    = 1u << 0, // settings badli -> net task naye snapshot ko apply kare
    REQ_RESCUE_START = 1u << 1,
    REQ_RESCUE_STOP  = 1u << 2
};

// Boot-time identity: setup() me ek baar likhi jaati hai, tasks start hone ke baad sirf padhi jaati hai.
extern char    g_macStr[13];
extern char    g_macTail[5];
extern uint8_t g_ethMac[6];

extern std::atomic<bool> g_logLive; // BT "LOG#" toggle

void        sharedInit();

void        sharedPublishSensor(bool valid, float tempC, float humPct);
RegSnapshot sharedReadRegs();

void        sharedSetNetStatus(const NetStatus &s);
NetStatus   sharedGetNetStatus();

void        reqPost(uint32_t bits);
uint32_t    reqTake(uint32_t mask); // atomically bits clear karke purani value (masked) deta hai

void        requestRestart(uint32_t delayMs);
bool        restartDue();

void        hbNetBeat();
void        hbBtBeat();
uint32_t    hbNetAgeMs();
uint32_t    hbBtAgeMs();

// Rescue AP lifecycle (net task likhta hai, BT/web padhte hain). BT "CONFIG#" tabhi password dikhata hai jab state == ON.
enum RescueState : uint8_t { RESCUE_IDLE = 0, RESCUE_STARTING = 1, RESCUE_ON = 2, RESCUE_FAILED = 3 };
void        rescueSetState(RescueState s);
RescueState rescueGetState();

void        rescueSetPass(const char *pass);
void        rescueGetPass(char *out, size_t n);
