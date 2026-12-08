#pragma once
#include "Client.h"
typedef enum { WIFI_OFF, WIFI_STA, WIFI_AP, WIFI_AP_STA } wifi_mode_t;
#define WL_CONNECTED 3
class WiFiClient : public Client {
public:
    int available() override { return 0; }
    int read(uint8_t *, size_t) override { return 0; }
    size_t write(const uint8_t *, size_t n) override { return n; }
    void stop() override {}
    uint8_t connected() override { return 0; }
    operator bool() override { return false; }
    void setNoDelay(bool) {}
    IPAddress remoteIP() { return IPAddress(); }
};
class WiFiServer {
public:
    explicit WiFiServer(uint16_t = 80, uint8_t = 4) {}
    void begin() {}
    void stop() {}
    void setNoDelay(bool) {}
    WiFiClient available() { return WiFiClient(); }
};
struct WiFiClass {
    void mode(wifi_mode_t); wifi_mode_t getMode(); int status(); IPAddress localIP();
    bool softAP(const char *, const char *, int, int, int); bool softAPdisconnect(bool);
    void persistent(bool); void setAutoReconnect(bool); bool setHostname(const char *);
    bool config(IPAddress, IPAddress, IPAddress, IPAddress = IPAddress()); bool disconnect(bool = false);
    int begin(const char *, const char *);
};
extern WiFiClass WiFi;
