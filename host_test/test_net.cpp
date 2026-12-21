#include <assert.h>
#include <string>
#include <vector>
#include <stdio.h>
#include "Transport.h"
#include "Settings.h"
#include "SharedState.h"
#include "ModbusServer.h"
#include "WebConfig.h"
#include "config.h"

extern unsigned long g_ms;
static int g_pass = 0;
#define CHECK(c) do { if(!(c)){ printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } g_pass++; } while(0)

struct FakeClient : public Client {
    std::string in; size_t pos = 0; std::string out; bool open = true; bool released = false;
    int available() override { return (int)(in.size() - pos); }
    int read(uint8_t *b, size_t n) override { size_t k = std::min(n, in.size() - pos); memcpy(b, in.data() + pos, k); pos += k; return (int)k; }
    size_t write(const uint8_t *b, size_t n) override { out.append((const char *)b, n); return n; }
    void stop() override { open = false; }
    uint8_t connected() override { return open; }
    operator bool() override { return true; }
    void feed(const std::string &s) { in += s; }
};
struct FakeListener : public Listener {
    std::vector<Conn> q; bool started = false;
    void begin() override { started = true; }
    void stop() override { started = false; }
    bool accept(Conn &o) override { if (q.empty()) return false; o = q.front(); q.erase(q.begin()); return true; }
    void release(Conn &c) override { if (c.c) static_cast<FakeClient *>(c.c)->released = true; c.c = nullptr; }
    FakeClient *add(uint8_t a, uint8_t b, uint8_t c2, uint8_t d) { FakeClient *f = new FakeClient(); Conn n; n.c = f; n.remote = IPAddress(a, b, c2, d); q.push_back(n); return f; }
};

static std::string mbReq(uint16_t tid, uint8_t unit, uint8_t fc, uint16_t addr, uint16_t qty)
{
    char b[12] = {(char)(tid >> 8), (char)tid, 0, 0, 0, 6, (char)unit, (char)fc, (char)(addr >> 8), (char)addr, (char)(qty >> 8), (char)qty};
    return std::string(b, 12);
}

static std::string b64(const std::string &s)
{
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; size_t i = 0;
    for (; i + 2 < s.size(); i += 3) { uint32_t v = ((uint8_t)s[i] << 16) | ((uint8_t)s[i + 1] << 8) | (uint8_t)s[i + 2]; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += T[v & 63]; }
    if (i + 1 == s.size()) { uint32_t v = (uint8_t)s[i] << 16; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += "=="; }
    else if (i + 2 == s.size()) { uint32_t v = ((uint8_t)s[i] << 16) | ((uint8_t)s[i + 1] << 8); o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += "="; }
    return o;
}

// HTTP helper: ek request bhejo, response lo (naya fake connection har baar)
static std::string http(WebConfig &w, FakeListener &l, const Settings &s, const std::string &req)
{
    FakeClient *c = l.add(192, 168, 1, 50);
    c->feed(req);
    for (int i = 0; i < 4; i++) w.service(s);
    std::string out = c->out;
    bool rel = c->released; (void)rel;
    delete c;
    return out;
}
static std::string auth(const std::string &user, const std::string &pass) { return "Authorization: Basic " + b64(user + ":" + pass) + "\r\n"; }
static std::string getReq(const std::string &path, const std::string &hdr) { return "GET " + path + " HTTP/1.1\r\nHost: x\r\n" + hdr + "\r\n"; }
static std::string postReq(const std::string &path, const std::string &hdr, const std::string &body)
{
    return "POST " + path + " HTTP/1.1\r\nHost: x\r\n" + hdr + "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}
static std::string csrfOf(const std::string &page)
{
    size_t p = page.find("name='csrf' value='"); if (p == std::string::npos) return "";
    p += 19; return page.substr(p, page.find('\'', p) - p);
}

int main()
{
    settingsInit();
    Settings s; settingsGet(s);
    // device 192.168.1.20/24 par (web page sirf same subnet se khulta hai)
    { NetStatus ns = {2, true, true, (uint32_t)IPAddress(192, 168, 1, 20), false, 0, (uint32_t)IPAddress(255, 255, 255, 0)}; sharedSetNetStatus(ns); }
    // =============== Default password ===============
    CHECK(strcmp(s.adminPass, "12345") == 0 && settingsUsingDefaultPassword() && !settingsMustChangePassword());
    CHECK(passwordAcceptable("12345") && !passwordAcceptable("1234") && !passwordAcceptable("ab#cd") && !passwordAcceptable("ab cd"));
    sharedPublishSensor(true, 25.34f, 55.3f);

    // =============== Modbus server ===============
    {
        ModbusServer mb; FakeListener l; mb.attach(&l);
        FakeClient *c = l.add(10, 0, 0, 5);
        mb.service(s, false);            // accept
        CHECK(mb.clients() == 1);
        std::string r = mbReq(0x0A0B, 1, 4, 0, 2);
        c->feed(r.substr(0, 5)); mb.service(s, false); CHECK(c->out.empty());   // partial
        c->feed(r.substr(5));    mb.service(s, false);
        CHECK(c->out.size() == 13);
        CHECK((uint8_t)c->out[0] == 0x0A && (uint8_t)c->out[1] == 0x0B);
        CHECK((((uint8_t)c->out[9] << 8) | (uint8_t)c->out[10]) == 2534);
        CHECK((((uint8_t)c->out[11] << 8) | (uint8_t)c->out[12]) == 553);

        c->out.clear();
        c->feed(mbReq(1, 1, 4, 0, 1) + mbReq(2, 1, 3, 1, 1));                   // pipelined
        mb.service(s, false);
        CHECK(c->out.size() == 11 + 11);

        c->out.clear();
        c->feed(mbReq(3, 9, 4, 0, 1)); mb.service(s, false); CHECK(c->out.empty() && mb.clients() == 1); // other slave
        c->feed(mbReq(5, 0, 4, 0, 1)); mb.service(s, false); CHECK(c->out.size() == 11);              // unit 0 ko bhi jawab
        c->out.clear();

        std::string bad = mbReq(4, 1, 4, 0, 1); bad[3] = 7;                      // bad protocol id
        c->feed(bad); mb.service(s, false);
        CHECK(c->released && mb.clients() == 0);
        delete c;

        // idle timeout
        FakeClient *c2 = l.add(10, 0, 0, 6); mb.service(s, false); CHECK(mb.clients() == 1);
        g_ms += MB_IDLE_TIMEOUT_MS + 10; mb.service(s, false);
        CHECK(c2->released && mb.clients() == 0); delete c2;

        // max clients
        std::vector<FakeClient *> v;
        for (int i = 0; i < MB_MAX_CLIENTS + 1; i++) v.push_back(l.add(10, 0, 0, 10 + i));
        mb.service(s, false); mb.service(s, false);   // ek pass me max 4 accept
        CHECK(mb.clients() == MB_MAX_CLIENTS && v.back()->released);
        mb.detach();
        for (auto *x : v) delete x;

        // allowed-IP filter
        Settings sa = s; strcpy(sa.allowIp, "10.0.0.9");
        ModbusServer mb2; FakeListener l2; mb2.attach(&l2);
        FakeClient *bad1 = l2.add(10, 0, 0, 5); FakeClient *ok1 = l2.add(10, 0, 0, 9);
        mb2.service(sa, false);
        CHECK(bad1->released && !ok1->released && mb2.clients() == 1);
        delete bad1; delete ok1;
        // stale/invalid sensor -> invalid markers
        sharedPublishSensor(false, 0, 0);
        ModbusServer mb3; FakeListener l3; mb3.attach(&l3);
        FakeClient *c3 = l3.add(10, 0, 0, 5); mb3.service(s, false);
        c3->feed(mbReq(1, 1, 4, 0, 2)); mb3.service(s, false);
        CHECK((uint8_t)c3->out[9] == 0x7F && (uint8_t)c3->out[11] == 0xFF);
        delete c3;
        sharedPublishSensor(true, 25.34f, 55.3f);
        g_ms += MB_DATA_MAX_AGE_MS + 5;   // reading purani ho gayi
        CHECK(!sharedReadRegs().valid);
        sharedPublishSensor(true, 25.34f, 55.3f);
        CHECK(sharedReadRegs().valid);
    }

    // =============== Web config ===============
    {
        WebConfig w; FakeListener l; w.setListener(0, &l);
        settingsGet(s);
        const std::string good = auth("admin", "12345");

        std::string r = http(w, l, s, getReq("/", ""));
        CHECK(r.find("401") != std::string::npos && r.find("WWW-Authenticate") != std::string::npos);

        r = http(w, l, s, getReq("/", good));
        CHECK(r.find("200 OK") != std::string::npos);
        CHECK(r.find("Slave ID") != std::string::npos && r.find("factory default password (12345)") != std::string::npos);
        CHECK(r.find("X-Frame-Options: DENY") != std::string::npos);
        CHECK(r.find("value='12345'") == std::string::npos);                      // password kabhi page me nahi
        std::string tok = csrfOf(r); CHECK(tok.size() == 16);

        r = http(w, l, s, getReq("/status.json", good));
        CHECK(r.find("\"temp\":25.34") != std::string::npos && r.find("\"hum\":55.3") != std::string::npos);
        CHECK(r.find("12345\"") == std::string::npos && r.find("pass") == std::string::npos);

        // valid save
        std::string body = "csrf=" + tok + "&unit=7&mbport=1502&allow=&mode=2&dhcp=1&ip=192.168.1.100&sn=255.255.255.0&gw=192.168.1.1&dns=8.8.8.8&ssid=MyNet&wpass=secret123&web=1";
        r = http(w, l, s, postReq("/save", good, body));
        CHECK(r.find("Settings Saved") != std::string::npos);
        Settings n; settingsGet(n);
        CHECK(n.unitId == 7 && n.mbPort == 1502 && strcmp(n.wifiSsid, "MyNet") == 0 && strcmp(n.wifiPass, "secret123") == 0);
        CHECK(!restartDue()); g_ms += 2100; CHECK(restartDue());

        // csrf token ek hi baar
        r = http(w, l, n, postReq("/save", good, body));
        CHECK(r.find("403") != std::string::npos);
        // wrong csrf
        body = "csrf=deadbeefdeadbeef&unit=8&mbport=502&mode=2&dhcp=1&ssid=&web=1";
        r = http(w, l, n, postReq("/save", good, body));
        CHECK(r.find("403") != std::string::npos);

        // invalid values
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/save", good, "csrf=" + tok + "&unit=0&mbport=502&mode=2&dhcp=1&ssid=&web=1"));
        CHECK(r.find("400") != std::string::npos && r.find("Slave ID") != std::string::npos);
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/save", good, "csrf=" + tok + "&unit=1&mbport=80&mode=2&dhcp=1&ssid=&web=1"));
        CHECK(r.find("400") != std::string::npos);
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/save", good, "csrf=" + tok + "&unit=1&mbport=502&mode=2&dhcp=0&ip=192.168.1.100&sn=255.255.255.0&gw=10.0.0.1&dns=8.8.8.8&ssid=&web=1"));
        CHECK(r.find("400") != std::string::npos && r.find("Gateway") != std::string::npos);

        // static IP save -> success page naye IP par auto-redirect karta hai
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/save", good, "csrf=" + tok + "&unit=1&mbport=502&mode=2&dhcp=0&ip=192.168.1.50&sn=255.255.255.0&gw=192.168.1.1&dns=8.8.8.8&ssid=&web=1"));
        CHECK(r.find("Settings Saved") != std::string::npos && r.find("http-equiv='refresh'") != std::string::npos && r.find("url=http://192.168.1.50/") != std::string::npos);
        settingsGet(n); CHECK(!n.useDhcp && strcmp(n.ip, "192.168.1.50") == 0);
        r = http(w, l, n, getReq("/", good));
        CHECK(r.find("same IP settings are used on Wi-Fi and LAN") != std::string::npos && r.find("value='192.168.1.50'") != std::string::npos);

        // settings save default password ke saath bhi allowed, password wahi rehta hai
        settingsGet(n); CHECK(strcmp(n.adminPass, "12345") == 0 && settingsUsingDefaultPassword());

        // password change (/password): galat current, mismatch, '#', chhota, same -> reject; valid -> accept
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        CHECK(r.find("action='/password'") != std::string::npos);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=wrong&npass=newpass1&npass2=newpass1"));
        CHECK(r.find("400") != std::string::npos && r.find("Current password is wrong") != std::string::npos);
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=newpass1&npass2=other"));
        CHECK(r.find("400") != std::string::npos && r.find("do not match") != std::string::npos);
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=new%23pass&npass2=new%23pass"));
        CHECK(r.find("400") != std::string::npos);                                  // '#' not allowed
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=abcd&npass2=abcd"));
        CHECK(r.find("400") != std::string::npos);                                  // 4 chars = chhota
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=12345&npass2=12345"));
        CHECK(r.find("400") != std::string::npos);                                  // same as current
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=newpass1&npass2=newpass1"));
        CHECK(r.find("403") != std::string::npos);                                  // csrf ek hi baar
        r = http(w, l, n, getReq("/", good)); tok = csrfOf(r);
        r = http(w, l, n, postReq("/password", good, "csrf=" + tok + "&cpass=12345&npass=newpass1&npass2=newpass1"));
        CHECK(r.find("Password Changed") != std::string::npos);
        settingsGet(n); CHECK(strcmp(n.adminPass, "newpass1") == 0 && !settingsUsingDefaultPassword());

        // old password ab kaam nahi karta
        r = http(w, l, n, getReq("/", good)); CHECK(r.find("401") != std::string::npos);
        const std::string good2 = auth("admin", "newpass1");
        r = http(w, l, n, getReq("/", good2)); CHECK(r.find("200 OK") != std::string::npos && r.find("factory default password") == std::string::npos);
        // wrong user
        r = http(w, l, n, getReq("/", auth("root", "newpass1"))); CHECK(r.find("401") != std::string::npos);

        // malformed / abusive requests
        r = http(w, l, n, "BREW /x HTTP/1.1\r\n\r\n"); CHECK(r.find("401") != std::string::npos);        // pehle auth
        r = http(w, l, n, "garbage\r\n\r\n"); CHECK(r.find("400") != std::string::npos);
        r = http(w, l, n, getReq("/nothing", good2)); CHECK(r.find("404") != std::string::npos);
        r = http(w, l, n, "POST /save HTTP/1.1\r\n" + good2 + "Content-Length: 999999\r\n\r\n"); CHECK(r.find("413") != std::string::npos);
        r = http(w, l, n, "POST /save HTTP/1.1\r\n" + good2 + "Transfer-Encoding: chunked\r\n\r\n"); CHECK(r.find("411") != std::string::npos);
        r = http(w, l, n, "GET / HTTP/1.1\r\nX: " + std::string(HTTP_REQ_MAX, 'a') + "\r\n\r\n"); CHECK(r.find("431") != std::string::npos);

        // brute-force lockout: 5 galat -> correct password bhi block
        for (int i = 0; i < WEB_AUTH_MAX_FAILS; i++) http(w, l, n, getReq("/", auth("admin", "wrong" + std::to_string(i))));
        r = http(w, l, n, getReq("/", good2)); CHECK(r.find("429") != std::string::npos);
        g_ms += WEB_LOCK_BASE_MS + 100;
        r = http(w, l, n, getReq("/", good2)); CHECK(r.find("200 OK") != std::string::npos);

        // slow client timeout
        FakeClient *slow = l.add(192, 168, 1, 77); slow->feed("GET / HT");
        w.service(n); g_ms += HTTP_TIMEOUT_MS + 10; w.service(n);
        CHECK(slow->out.find("408") != std::string::npos); delete slow;
    }

    // =============== Settings: factory reset / persistence ===============
    {
        Settings n; settingsGet(n);
        char err[100];
        bool ok = settingsUpdate([](Settings &x) { x.unitId = 33; return true; }, err, sizeof err);
        CHECK(ok);
        ok = settingsUpdate([](Settings &x) { x.unitId = 0; return true; }, err, sizeof err);
        CHECK(!ok); settingsGet(n); CHECK(n.unitId == 33);                // reject hone par kuch commit nahi
        // naya password restart ke baad bhi (flash se) load hota hai
        settingsInit(); settingsGet(n); CHECK(strcmp(n.adminPass, "newpass1") == 0 && !settingsUsingDefaultPassword());
        CHECK(settingsFactoryReset(err, sizeof err)); settingsGet(n);
        CHECK(n.unitId == MB_DEFAULT_UNIT && strcmp(n.adminPass, "12345") == 0 && settingsUsingDefaultPassword());
        settingsInit(); settingsGet(n); CHECK(strcmp(n.adminPass, "12345") == 0);   // reset ke baad reboot par bhi default
    }
    printf("NET/WEB TESTS OK (%d checks)\n", g_pass);
    return 0;
}
