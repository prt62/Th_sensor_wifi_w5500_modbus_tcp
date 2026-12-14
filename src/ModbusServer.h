#pragma once
#include "Transport.h"
#include "Settings.h"
#include "config.h"

// Modbus TCP server: max MB_MAX_CLIENTS clients, per-client stream framing, idle timeout,
// optional allowed-client-IP. Sirf net task chalata hai.
class ModbusServer
{
public:
    void    attach(Listener *l);   // purane connections release karke naya listener
    void    detach();
    void    setBindIp(const IPAddress &ip) { bind_ = ip; } // sirf is device-IP par aaye connections accept
    void    service(const Settings &s, bool settingsChanged);
    uint8_t clients() const;

private:
    void     drop(int i);
    Listener *lst_ = nullptr;
    IPAddress bind_;
    Conn      c_[MB_MAX_CLIENTS];
    uint8_t   rx_[MB_MAX_CLIENTS][MB_RX_BUF];
    uint16_t  rxLen_[MB_MAX_CLIENTS] = {0};
    uint32_t  last_[MB_MAX_CLIENTS] = {0};
    uint32_t  frameStart_[MB_MAX_CLIENTS] = {0}; // buffer me adhoore frame ka pehla byte kab aaya
};
