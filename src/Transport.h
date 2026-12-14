#pragma once
// Wi-Fi (lwIP) aur Ethernet (W5500) ko ek jaisa dikhane wali chhoti layer.
// Modbus aur web server dono sirf Client& se kaam karte hain.
// Ye saare objects SIRF net task use karta hai.
#include <Arduino.h>
#include <Client.h>
#include <IPAddress.h>

struct Conn
{
    Client   *c = nullptr;
    IPAddress remote;
    IPAddress local;     // connection kis local IP par aaya (Wi-Fi me pata hota hai; W5500 me 0 = unknown)
    int       sock = -1; // W5500 socket id, lwIP ke liye -1
};

class Listener
{
public:
    virtual ~Listener() {}
    virtual void begin() = 0;                 // listen shuru (interface ka IP aane ke baad)
    virtual void stop() = 0;
    virtual bool accept(Conn &out) = 0;       // naya (untracked) connection de do
    virtual void release(Conn &c) = 0;        // close + free + untrack
    virtual bool writable(Conn &, size_t) { return true; } // false = TX buffer me jagah nahi: write() lib me atak sakta hai
    virtual void idle() {}                    // net task har loop me bulata hai: stopped listener par aaye connections ko turant band karo
};

Listener *makeWifiListener(uint16_t port);
Listener *makeEthListener(uint16_t port);
