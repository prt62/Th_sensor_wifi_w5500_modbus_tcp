#pragma once
#include "Client.h"
enum EthernetLinkStatus { Unknown, LinkON, LinkOFF };
enum EthernetHardwareStatus { EthernetNoHardware, EthernetW5100, EthernetW5500 };
class EthernetClient : public Client {
public:
    int available() override { return 0; }
    int read(uint8_t *, size_t) override { return 0; }
    size_t write(const uint8_t *, size_t n) override { return n; }
    void stop() override {}
    uint8_t connected() override { return 0; }
    operator bool() override { return false; }
    uint8_t getSocketNumber() const { return 0; }
    IPAddress remoteIP() { return IPAddress(); }
};
// Real ESP32 core: Server::begin(uint16_t) pure virtual; Ethernet lib: sirf begin() -> abstract
class Server { public: virtual ~Server() {} virtual void begin(uint16_t port = 0) = 0; };
class EthernetServer : public Server {
public:
    explicit EthernetServer(uint16_t) {}
    virtual void begin();
    EthernetClient available() { return EthernetClient(); }
};
struct EthernetClass {
    void init(uint8_t); int begin(uint8_t *, unsigned long = 60000, unsigned long = 4000);
    void begin(uint8_t *, IPAddress, IPAddress, IPAddress, IPAddress);
    EthernetLinkStatus linkStatus(); EthernetHardwareStatus hardwareStatus(); IPAddress localIP(); int maintain();
};
extern EthernetClass Ethernet;
