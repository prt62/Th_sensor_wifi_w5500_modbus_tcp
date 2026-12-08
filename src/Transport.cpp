#include "Transport.h"
#include <WiFi.h>
#include <Ethernet.h>

namespace
{
class WifiListener : public Listener
{
public:
    explicit WifiListener(uint16_t port) : srv_(port), running_(false) {}
    void begin() override
    {
        if (running_)
            return;
        srv_.begin();
        srv_.setNoDelay(true);
        running_ = true;
    }
    void stop() override
    {
        if (!running_)
            return;
        srv_.stop();
        running_ = false;
    }
    bool accept(Conn &out) override
    {
        if (!running_)
            return false;
        WiFiClient cl = srv_.available();
        if (!cl)
            return false;
        cl.setNoDelay(true);
        out.c = new WiFiClient(cl);
        out.remote = cl.remoteIP();
        out.local = cl.localIP();
        out.sock = -1;
        return true;
    }
    void release(Conn &c) override
    {
        if (c.c)
        {
            c.c->stop();
            delete c.c;
            c.c = nullptr;
        }
    }

private:
    WiFiServer srv_;
    bool       running_;
};

// ESP32 core ka Server::begin(uint16_t) pure virtual hai, jabki Ethernet library ka EthernetServer
// sirf begin() deta hai -> EthernetServer abstract reh jaata hai. Ye chhota shim isko pura karta hai.
class EthServerShim : public EthernetServer
{
public:
    explicit EthServerShim(uint16_t port) : EthernetServer(port) {}
    void begin(uint16_t = 0) override { EthernetServer::begin(); }
};

class EthListener : public Listener
{
public:
    explicit EthListener(uint16_t port) : srv_(port), running_(false)
    {
        for (int i = 0; i < 8; i++)
            tracked_[i] = false;
    }
    void begin() override
    {
        srv_.begin(); // Ethernet.begin() ke baad dobara bulana safe hai
        running_ = true;
    }
    void stop() override
    {
        running_ = false; // Ethernet lib me server close API nahi; accept() band kar dete hain
    }
    bool accept(Conn &out) override
    {
        if (!running_)
            return false;
        EthernetClient cl = srv_.available();
        if (!cl)
            return false;
        int s = (int)cl.getSocketNumber();
        if (s < 0 || s >= 8 || tracked_[s])
            return false; // ye socket hum pehle se sambhal rahe hain
        tracked_[s] = true;
        out.c = new EthernetClient(cl);
        out.remote = cl.remoteIP();
        out.sock = s;
        return true;
    }
    void release(Conn &c) override
    {
        if (c.c)
        {
            c.c->stop();
            delete c.c;
            c.c = nullptr;
        }
        if (c.sock >= 0 && c.sock < 8)
            tracked_[c.sock] = false;
        c.sock = -1;
    }

private:
    EthServerShim srv_;
    bool          running_;
    bool          tracked_[8];
};
} // namespace

Listener *makeWifiListener(uint16_t port) { return new WifiListener(port); }
Listener *makeEthListener(uint16_t port)  { return new EthListener(port); }
