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

// W5500 notes (Ethernet 2.0.2 source se verify kiya):
//  * EthernetServer::begin() HAR BAAR ek naya hardware socket LISTEN me kholta hai (port ka dedupe nahi) ->
//    begin() ko operator bool() se guard karte hain, warna har failover/link-flap par 1 socket leak hota hai (total 8).
//  * EthernetServer::available() sirf wahi client deta hai jisne DATA bheja ho -> chup-chaap connect karke baithe
//    clients kabhi dikhte hi nahi (na timeout, na release) aur 8 sockets bhar sakte hain. accept() data ke bina bhi
//    connected client (ek baar) deta hai - isliye accept() use karte hain.
//  * Library me listening socket band karne ki API nahi: stop() me LISTEN socket rakhte hain (port par max 1) aur
//    stopped state me aaye connections idle() se turant band karte hain.
class EthListener : public Listener
{
public:
    explicit EthListener(uint16_t port) : srv_(port), running_(false), begun_(false)
    {
        for (int i = 0; i < 8; i++)
            tracked_[i] = false;
    }
    void begin() override
    {
        if (!srv_)         // operator bool(): is port ka LISTEN socket pehle se hai to dobara allocate nahi
            srv_.begin();
        begun_ = true;
        running_ = true;
    }
    void stop() override
    {
        running_ = false;  // LISTEN socket bounded (1/port) rehta hai; idle() naye connections reject karta hai
    }
    bool writable(Conn &c, size_t n) override
    {
        // Ethernet 2.0.2 socketSend() jagah milne tak yield() loop me ghoomta hai (timeout nahi) -> pehle space dekho
        EthernetClient *ec = static_cast<EthernetClient *>(c.c);
        return ec != nullptr && ec->availableForWrite() >= (int)n;
    }
    void idle() override
    {
        if (!begun_ || running_)
            return;
        EthernetClient cl = srv_.accept();   // (accept() khud LISTEN socket dobara banata hai agar zaroorat ho)
        if (cl)
        {
            cl.setConnectionTimeout(100);
            cl.stop();
        }
    }
    bool accept(Conn &out) override
    {
        if (!running_)
            return false;
        EthernetClient cl = srv_.accept();
        if (!cl)
            return false;
        int s = (int)cl.getSocketNumber();
        if (s < 0 || s >= 8 || tracked_[s])
        {
            cl.setConnectionTimeout(100);
            cl.stop();       // sanity: kabhi dikhna nahi chahiye, par socket leak bhi nahi hona chahiye
            return false;
        }
        cl.setConnectionTimeout(200); // stop() me graceful-close wait 1000 ms se 200 ms (net task block kam)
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
    bool          begun_;
    bool          tracked_[8];
};
} // namespace

Listener *makeWifiListener(uint16_t port) { return new WifiListener(port); }
Listener *makeEthListener(uint16_t port)  { return new EthListener(port); }
