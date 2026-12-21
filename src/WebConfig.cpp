#include "WebConfig.h"
#include "config.h"
#include "Validate.h"
#include "SharedState.h"
#include "Log.h"
#include <esp_system.h>
#if __has_include("esp_random.h")
#include "esp_random.h"
#endif
#include "mbedtls/base64.h"
#include <stdarg.h>
#include <strings.h>

namespace
{
char g_req[HTTP_REQ_MAX + 1]; // static: task stack bachane ke liye

// ---- buffered response writer ------------------------------------------------
struct Out
{
    Client *c;
    uint8_t buf[512];
    size_t  len = 0;
    bool    ok = true;

    explicit Out(Client *cl) : c(cl) {}

    void flush()
    {
        size_t off = 0;
        uint32_t t0 = millis();
        while (ok && off < len)
        {
            size_t w = c->write(buf + off, len - off);
            if (w == 0)
            {
                if (millis() - t0 > 2000)
                    ok = false;
                else
                    delay(1);
                continue;
            }
            off += w;
            t0 = millis();
        }
        len = 0;
    }
    void put(const char *s, size_t n)
    {
        while (n > 0 && ok)
        {
            size_t room = sizeof(buf) - len;
            size_t k = (n < room) ? n : room;
            memcpy(buf + len, s, k);
            len += k;
            s += k;
            n -= k;
            if (len == sizeof(buf))
                flush();
        }
    }
    void str(const char *s) { put(s, strlen(s)); }
    void esc(const char *s)
    {
        for (; *s; s++)
        {
            const char *r = htmlEscChar(*s);
            if (r)
                str(r);
            else
                put(s, 1);
        }
    }
    __attribute__((format(printf, 2, 3))) void f(const char *fmt, ...)
    {
        char t[200];
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(t, sizeof(t), fmt, ap);
        va_end(ap);
        if (n > 0)
            put(t, (size_t)((n < (int)sizeof(t)) ? n : (int)sizeof(t) - 1));
    }
};

const char *reasonText(int code)
{
    switch (code)
    {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 408: return "Request Timeout";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 503: return "Service Unavailable";
    default:  return "Error";
    }
}

void sendHead(Out &o, int code, const char *ctype, const char *extra)
{
    o.f("HTTP/1.1 %d %s\r\n", code, reasonText(code));
    o.f("Content-Type: %s\r\n", ctype);
    o.str("Cache-Control: no-store\r\n"
          "X-Frame-Options: DENY\r\n"
          "X-Content-Type-Options: nosniff\r\n"
          "Referrer-Policy: no-referrer\r\n"
          "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'\r\n"
          "Connection: close\r\n");
    if (extra)
        o.str(extra);
    o.str("\r\n");
}

const char CSS[] =
    "body{font-family:Arial,sans-serif;background:#eef2f3;margin:0;padding:16px;display:flex;justify-content:center}"
    ".box{background:#fff;padding:22px;border-radius:8px;box-shadow:0 4px 10px rgba(0,0,0,.1);width:100%;max-width:480px}"
    "h2{text-align:center;color:#1b2a4a;border-bottom:2px solid #e03a3e;padding-bottom:10px;margin-top:0}"
    "label{font-weight:bold;margin-top:12px;display:block;color:#34495e;font-size:13px}"
    "input,select{width:100%;padding:9px;margin-top:4px;border:1px solid #bdc3c7;border-radius:4px;box-sizing:border-box;font-size:14px}"
    ".btn{width:100%;padding:12px;background:#1b2a4a;color:#fff;border:0;border-radius:4px;margin-top:22px;cursor:pointer;font-size:16px;font-weight:bold}"
    ".sec{background:#eef2f8;padding:7px;margin-top:20px;border-radius:4px;text-align:center;color:#1b2a4a;font-weight:bold}"
    ".st{display:flex;justify-content:space-around;text-align:center;margin:10px 0}"
    ".st b{display:block;font-size:24px;color:#1b2a4a}.st span{font-size:12px;color:#5a6473}"
    "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:8px}td,th{border-bottom:1px solid #d5dbe5;padding:6px;text-align:left}"
    ".warn{background:#fdecea;color:#b71c1c;padding:8px;border-radius:4px;margin-top:12px;font-size:13px}"
    ".ft{text-align:center;margin-top:18px;font-size:12px;color:#7f8c8d}small{color:#7f8c8d}";

bool headerValue(const char *head, size_t headLen, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    size_t i = 0;
    // pehli line (request line) skip
    while (i + 1 < headLen && !(head[i] == '\r' && head[i + 1] == '\n'))
        i++;
    i += 2;
    while (i < headLen)
    {
        size_t j = i;
        while (j + 1 < headLen && !(head[j] == '\r' && head[j + 1] == '\n'))
            j++;
        if (j + 1 >= headLen)
            j = headLen;
        size_t lineLen = j - i;
        if (lineLen > nl + 1 && head[i + nl] == ':' && strncasecmp(head + i, name, nl) == 0)
        {
            size_t v = i + nl + 1;
            while (v < j && (head[v] == ' ' || head[v] == '\t'))
                v++;
            size_t vl = j - v;
            if (vl >= cap)
                return false;
            memcpy(out, head + v, vl);
            out[vl] = '\0';
            return true;
        }
        i = j + 2;
    }
    return false;
}

int findHeadEnd(const char *b, size_t n)
{
    for (size_t i = 0; i + 3 < n; i++)
        if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n')
            return (int)i;
    return -1;
}

const char *ifaceName(uint8_t i) { return i == 1 ? "LAN" : "Wi-Fi"; }
} // namespace

// ============================================================================
void WebConfig::setListener(int idx, Listener *l)
{
    if (idx < 0 || idx >= MAX_LISTENERS)
        return;
    if (curLst_ == lst_[idx])
        finish(); // jis listener ka connection chal raha tha wo hata rahe hain
    lst_[idx] = l;
}

void WebConfig::finish()
{
    if (cur_.c && curLst_)
        curLst_->release(cur_);
    cur_ = Conn();
    curLst_ = nullptr;
    reqLen_ = 0;
}

void WebConfig::releaseAll()
{
    finish();
}

void WebConfig::service(const Settings &s)
{
    // busy ho to naye connections ko 503 de kar hata do (starvation nahi)
    for (int i = 0; i < MAX_LISTENERS; i++)
    {
        Listener *l = lst_[i];
        if (!l)
            continue;
        Conn n;
        while (l->accept(n))
        {
            bool apNet = (n.remote[0] == 192 && n.remote[1] == 168 && n.remote[2] == 4);
            // MANAGEMENT NETWORK RESTRICTION: HTTP plain-text hai (Basic auth encrypted nahi), isliye page sirf device ke
            // apne subnet (ya rescue-AP subnet) se. Routed/doosre VLAN ke clients ko response hi nahi. Mask maloom na ho to fail-closed.
            NetStatus ns = sharedGetNetStatus();
            bool sameNet = ns.ipUp && ns.mask != 0 && (((uint32_t)n.remote) & ns.mask) == (ns.ip & ns.mask);
            bool allowed = apNet || (s.webEnabled && sameNet);
            if (!allowed)
            {
                static uint32_t lastBlockLog = 0;
                if (s.webEnabled && (uint32_t)(millis() - lastBlockLog) > 10000UL)
                {
                    lastBlockLog = millis();
                    logf("[WEB] Blocked off-subnet client %u.%u.%u.%u (management network only).",
                         (unsigned)n.remote[0], (unsigned)n.remote[1], (unsigned)n.remote[2], (unsigned)n.remote[3]);
                }
                l->release(n);
                n = Conn();
                continue;
            }
            if (cur_.c)
            {
                Out o(n.c);
                sendHead(o, 503, "text/plain", "Retry-After: 2\r\n");
                o.str("Busy");
                o.flush();
                l->release(n);
                n = Conn();
                continue;
            }
            cur_ = n;
            curLst_ = l;
            startMs_ = millis();
            reqLen_ = 0;
            n = Conn();
            break;
        }
    }
    if (cur_.c)
        pump(s);
}

void WebConfig::pump(const Settings &s)
{
    if ((uint32_t)(millis() - startMs_) > HTTP_TIMEOUT_MS)
    {
        sendSimple(408, "Timeout", "Request timed out.");
        finish();
        return;
    }
    Client &cl = *cur_.c;
    int av = cl.available();
    if (av > 0)
    {
        size_t room = HTTP_REQ_MAX - reqLen_;
        if (room == 0)
        {
            sendSimple(431, "Too large", "Request headers too large.");
            finish();
            return;
        }
        size_t n = ((size_t)av < room) ? (size_t)av : room;
        int r = cl.read((uint8_t *)g_req + reqLen_, n);
        if (r > 0)
            reqLen_ += (size_t)r;
    }
    else if (!cl.connected())
    {
        finish();
        return;
    }

    int he = findHeadEnd(g_req, reqLen_);
    if (he < 0)
    {
        if (reqLen_ >= HTTP_REQ_MAX)
        {
            sendSimple(431, "Too large", "Request headers too large.");
            finish();
        }
        return; // aur data ka wait
    }
    g_req[reqLen_] = '\0';
    size_t headLen = (size_t)he + 2; // pehli CRLF tak (last header line ka CRLF include)

    // ---- request line ----
    char method[8] = {0}, path[64] = {0};
    {
        const char *p = g_req;
        size_t i = 0;
        while (*p && *p != ' ' && i < sizeof(method) - 1)
            method[i++] = *p++;
        if (*p != ' ')
        {
            sendSimple(400, "Bad request", "Malformed request line.");
            finish();
            return;
        }
        p++;
        i = 0;
        while (*p && *p != ' ' && *p != '?' && *p != '\r' && i < sizeof(path) - 1)
            path[i++] = *p++;
        while (*p && *p != ' ' && *p != '\r')
            p++;
        if (path[0] != '/' || *p != ' ' || strncmp(p + 1, "HTTP/1.", 7) != 0)
        {
            sendSimple(400, "Bad request", "Malformed request line.");
            finish();
            return;
        }
    }

    // ---- content-length / body ----
    size_t bodyStart = (size_t)he + 4;
    size_t bodyLen = 0;
    char tmp[24];
    if (headerValue(g_req, headLen, "transfer-encoding", tmp, sizeof(tmp)))
    {
        sendSimple(411, "Length required", "Chunked encoding not supported.");
        finish();
        return;
    }
    if (strcmp(method, "POST") == 0)
    {
        if (!headerValue(g_req, headLen, "content-length", tmp, sizeof(tmp)))
        {
            sendSimple(411, "Length required", "Content-Length required.");
            finish();
            return;
        }
        char *endp;
        unsigned long cl2 = strtoul(tmp, &endp, 10);
        if (*endp != '\0' || endp == tmp || cl2 > HTTP_BODY_MAX)
        {
            sendSimple(413, "Too large", "Body too large.");
            finish();
            return;
        }
        if (reqLen_ - bodyStart < cl2)
        {
            if (bodyStart + cl2 > HTTP_REQ_MAX)
            {
                sendSimple(413, "Too large", "Body too large.");
                finish();
            }
            return; // body abhi poori nahi aayi
        }
        bodyLen = (size_t)cl2;
    }

    route(s, method, path, g_req, headLen, g_req + bodyStart, bodyLen);
    finish();
}

WebConfig::AuthResult WebConfig::authCheck(const Settings &s, const char *head, size_t headLen)
{
    if (authFails_ >= WEB_AUTH_MAX_FAILS)
    {
        if ((int32_t)(millis() - lockUntil_) < 0)
            return AUTH_LOCKED;
        authFails_ = 0; // lock window khatam
    }

    char hv[160];
    bool have = headerValue(head, headLen, "authorization", hv, sizeof(hv));
    bool good = false;
    if (have && strncasecmp(hv, "Basic ", 6) == 0)
    {
        const char *b64 = hv + 6;
        while (*b64 == ' ')
            b64++;
        unsigned char dec[96];
        size_t olen = 0;
        int rc = mbedtls_base64_decode(dec, sizeof(dec) - 1, &olen, (const unsigned char *)b64, strlen(b64));
        if (rc == 0)
        {
            dec[olen] = 0;
            char *colon = strchr((char *)dec, ':');
            if (colon)
            {
                *colon = '\0';
                // dono compare hamesha chalte hain (short-circuit nahi)
                bool u = constTimeEquals((const char *)dec, WEB_USER, 16);
                bool p = constTimeEquals(colon + 1, s.adminPass, 32);
                good = (u & p) && settingsCredState() != CRED_LOCKED; // unprovisioned: placeholder password kabhi match nahi hota (explicit)
            }
        }
        memset(dec, 0, sizeof(dec));
    }
    memset(hv, 0, sizeof(hv));

    if (good)
    {
        authFails_ = 0;
        lockRounds_ = 0;
        return AUTH_OK;
    }
    if (have && authFails_ < 255)
        authFails_++; // bina header ke pehli request (browser ka challenge) fail nahi gina jaata
    if (authFails_ >= WEB_AUTH_MAX_FAILS)
    {
        uint32_t ms = WEB_LOCK_BASE_MS << (lockRounds_ < 4 ? lockRounds_ : 4);
        if (ms > WEB_LOCK_MAX_MS)
            ms = WEB_LOCK_MAX_MS;
        if (lockRounds_ < 8)
            lockRounds_++;
        lockUntil_ = millis() + ms;
        logLine("[WEB] Too many failed logins. Web login locked.");
        return AUTH_LOCKED;
    }
    return AUTH_FAIL;
}

void WebConfig::csrfIssue(char *out, size_t n)
{
    uint32_t a = esp_random(), b = esp_random();
    snprintf(csrf_, sizeof(csrf_), "%08x%08x", (unsigned)a, (unsigned)b);
    csrfExpiry_ = millis() + CSRF_TTL_MS;
    copyStr(out, n, csrf_);
}

bool WebConfig::csrfValid(const char *tok)
{
    if (csrf_[0] == '\0')
        return false;
    if ((int32_t)(millis() - csrfExpiry_) > 0)
    {
        csrf_[0] = '\0';
        return false;
    }
    bool ok = constTimeEquals(tok, csrf_, 17);
    return ok;
}

void WebConfig::sendSimple(int code, const char *title, const char *msg, const char *extra)
{
    Out o(cur_.c);
    sendHead(o, code, "text/html; charset=utf-8", extra);
    o.str("<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'><style>");
    o.str(CSS);
    o.str("</style></head><body><div class='box'><h2>");
    o.esc(title);
    o.str("</h2><p>");
    o.esc(msg);
    o.str("</p><p><a href='/'>&laquo; Back</a></p></div></body></html>");
    o.flush();
}

void WebConfig::route(const Settings &s, const char *method, const char *path,
                      const char *head, size_t headLen, const char *body, size_t bodyLen)
{
    AuthResult a = authCheck(s, head, headLen);
    if (a == AUTH_LOCKED)
    {
        sendSimple(429, "Locked", "Too many failed logins. Please wait and retry.", "Retry-After: 30\r\n");
        return;
    }
    if (a != AUTH_OK)
    {
        sendSimple(401, "Login required", "Username: admin, Password: device password.",
                   "WWW-Authenticate: Basic realm=\"Sensor Config\", charset=\"UTF-8\"\r\n");
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/") == 0)
        sendPage(s);
    else if (strcmp(method, "GET") == 0 && strcmp(path, "/status.json") == 0)
        sendStatusJson(s);
    else if (strcmp(method, "POST") == 0 && strcmp(path, "/save") == 0)
        handleSave(body, bodyLen);
    else if (strcmp(method, "POST") == 0 && strcmp(path, "/password") == 0)
        handlePassword(s, body, bodyLen);
    else
        sendSimple(404, "Not found", "No such page.");
}

void WebConfig::sendStatusJson(const Settings &s)
{
    RegSnapshot r = sharedReadRegs();
    NetStatus ns = sharedGetNetStatus();
    IPAddress ia(ns.ip);
    Out o(cur_.c);
    sendHead(o, 200, "application/json", nullptr);
    o.f("{\"fw\":\"%s\",\"model\":\"%s\",\"mac\":\"%s\",\"iface\":\"%s\",\"ip\":\"%u.%u.%u.%u\",",
        FW_VERSION, DEVICE_MODEL, g_macStr, ifaceName(ns.activeIface),
        (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3]);
    o.f("\"unit\":%u,\"port\":%u,\"clients\":%u,\"valid\":%s,", (unsigned)s.unitId, (unsigned)s.mbPort,
        (unsigned)ns.mbClients, r.valid ? "true" : "false");
    if (r.valid)
        o.f("\"temp\":%.2f,\"hum\":%.1f,", r.temp / 100.0, r.hum / 10.0);
    else
        o.str("\"temp\":null,\"hum\":null,");
    o.f("\"uptime_s\":%lu}", (unsigned long)(millis() / 1000UL));
    o.flush();
}

static const char *selAttr(bool b) { return b ? " selected" : ""; }

void WebConfig::sendPage(const Settings &s)
{
    char tok[17];
    csrfIssue(tok, sizeof(tok));
    RegSnapshot r = sharedReadRegs();
    NetStatus ns = sharedGetNetStatus();
    IPAddress ia(ns.ip);

    Out o(cur_.c);
    sendHead(o, 200, "text/html; charset=utf-8", nullptr);
    o.str("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>");
    o.str(DEVICE_BRAND);
    o.str(" Sensor Setup</title><style>");
    o.str(CSS);
    o.str("</style></head><body><div class='box'><h2>");
    o.str(DEVICE_BRAND);
    o.str(" T&amp;H Sensor Setup</h2>");

    if (settingsUsingDefaultPassword())
        o.str("<div class='warn'>You are using the factory default password (12345). "
              "Please change it in the <b>Change Password</b> section below.</div>");

    // ---- live status ----
    o.str("<div class='st'><div>");
    if (r.valid) o.f("<b>%.2f &deg;C</b>", r.temp / 100.0); else o.str("<b>--</b>");
    o.str("<span>Temperature</span></div><div>");
    if (r.valid) o.f("<b>%.1f %%</b>", r.hum / 10.0); else o.str("<b>--</b>");
    o.str("<span>Humidity</span></div></div>");
    o.f("<small>Link: %s &middot; IP: %u.%u.%u.%u &middot; MAC: %s &middot; FW %s &middot; Modbus clients: %u</small>",
        ifaceName(ns.activeIface), (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3],
        g_macStr, FW_VERSION, (unsigned)ns.mbClients);

    o.str("<form action='/save' method='POST' autocomplete='off'>");
    o.str("<input type='hidden' name='csrf' value='"); o.esc(tok); o.str("'>");

    // ---- Modbus ----
    o.str("<div class='sec'>Modbus TCP</div>");
    if (ns.ipUp)
        o.f("<small>Clients connect to <b>%u.%u.%u.%u:%u</b> (the device IP)</small>",
            (unsigned)ia[0], (unsigned)ia[1], (unsigned)ia[2], (unsigned)ia[3], (unsigned)s.mbPort);
    o.f("<label>Slave ID (1-247)</label><input type='number' name='unit' min='1' max='247' value='%u'>", (unsigned)s.unitId);
    o.f("<label>Modbus Port</label><input type='number' name='mbport' min='1' max='65535' value='%u'>", (unsigned)s.mbPort);
    o.str("<label>Allowed Client IP <small>(empty = any client)</small></label><input type='text' name='allow' maxlength='15' value='");
    o.esc(s.allowIp);
    o.str("'>");

    // ---- IP address (Wi-Fi aur LAN dono ke liye ek hi) ----
    o.str("<div class='sec'>IP Address</div>");
    o.str("<small>The same IP settings are used on Wi-Fi and LAN. Only one interface is active at a time, "
          "so after a failover the device keeps the same address.</small>");
    o.str("<label>IP Mode</label><select name='dhcp'>");
    o.f("<option value='1'%s>DHCP (Auto)</option><option value='0'%s>Static IP (set manually)</option></select>",
        selAttr(s.useDhcp), selAttr(!s.useDhcp));
    o.str("<label>Device IP</label><input type='text' name='ip' maxlength='15' value='"); o.esc(s.ip);
    o.str("'><label>Subnet Mask</label><input type='text' name='sn' maxlength='15' value='"); o.esc(s.sn);
    o.str("'><label>Gateway</label><input type='text' name='gw' maxlength='15' value='"); o.esc(s.gw);
    o.str("'><label>DNS</label><input type='text' name='dns' maxlength='15' value='"); o.esc(s.dns);
    o.str("'><small>These four fields are used only when IP Mode = Static. "
          "If DHCP is selected and no DHCP server is found on LAN, the device falls back to this Device IP.</small>");

    // ---- Interface + Wi-Fi ----
    o.str("<div class='sec'>Network Interface</div>");
    o.str("<label>Preferred Interface</label><select name='mode'>");
    o.f("<option value='2'%s>Wi-Fi</option><option value='1'%s>LAN (Ethernet)</option></select>",
        selAttr(s.commMode == 2), selAttr(s.commMode == 1));
    o.str("<label>Automatic Failover</label><select name='fo'>");
    o.f("<option value='1'%s>Enabled (switch to the other interface when preferred one fails, switch back when it returns)</option>"
        "<option value='0'%s>Disabled (always stay on preferred interface)</option></select>",
        selAttr(s.failover), selAttr(!s.failover));
    o.str("<label>Wi-Fi SSID</label><input type='text' name='ssid' maxlength='32' value='"); o.esc(s.wifiSsid);
    o.str("'><label>Wi-Fi Password <small>(blank = keep current)</small></label>"
          "<input type='password' name='wpass' maxlength='63' autocomplete='new-password'>"
          "<label><input type='checkbox' name='wclear' value='1' style='width:auto'> Clear Wi-Fi password (open network)</label>");

    // ---- Security ----
    o.str("<div class='sec'>Security</div>");
    o.str("<label>This web page</label><select name='web'>");
    o.f("<option value='1'%s>Enabled</option><option value='0'%s>Disabled (re-enable via Bluetooth WEB,1#)</option></select>",
        selAttr(s.webEnabled), selAttr(!s.webEnabled));

    o.str("<button type='submit' class='btn'>Save &amp; Restart</button></form>");

    // ---- Change password (alag form: restart nahi hota) ----
    o.str("<form action='/password' method='POST' autocomplete='off'>");
    o.str("<input type='hidden' name='csrf' value='"); o.esc(tok); o.str("'>");
    o.str("<div class='sec'>Change Password</div>"
          "<small>Login user: <b>admin</b>. The same password is used for Bluetooth AUTH. Factory default: 12345.</small>"
          "<label>Current Password</label><input type='password' name='cpass' maxlength='31' autocomplete='current-password' required>"
          "<label>New Password <small>(5-31 chars, no spaces, no '#')</small></label>"
          "<input type='password' name='npass' minlength='5' maxlength='31' autocomplete='new-password' required>"
          "<label>Confirm New Password</label>"
          "<input type='password' name='npass2' minlength='5' maxlength='31' autocomplete='new-password' required>"
          "<button type='submit' class='btn'>Change Password</button></form>");

    // ---- register map ----
    o.str("<div class='sec'>Modbus Register Map</div><table><tr><th>Addr</th><th>Parameter</th><th>Type</th><th>Scale</th></tr>"
          "<tr><td>30001</td><td>Temperature</td><td>int16</td><td>x100 (&deg;C)</td></tr>"
          "<tr><td>30002</td><td>Humidity</td><td>uint16</td><td>x10 (%RH)</td></tr></table>"
          "<small>Read with FC04 (FC03 also works). Sensor fault: 30001 = 32767, 30002 = 65535.</small>");
    o.str("<div class='ft'>" DEVICE_BRAND " " DEVICE_MODEL "</div></div></body></html>");
    o.flush();
}

void WebConfig::handleSave(const char *body, size_t n)
{
    char tok[40];
    formGet(body, n, "csrf", tok, sizeof(tok));
    if (!csrfValid(tok))
    {
        sendSimple(403, "Session expired", "Please reload the page and try again.");
        return;
    }
    csrf_[0] = '\0'; // ek token ek hi baar

    char unit[8], port[8], allow[24], mode[4], dhcp[4], ip[24], sn[24], gw[24], dns[24];
    char ssid[40], wpass[72], wclear[4], web[4], fo[4];
    formGet(body, n, "unit", unit, sizeof(unit));
    formGet(body, n, "mbport", port, sizeof(port));
    formGet(body, n, "allow", allow, sizeof(allow));
    formGet(body, n, "mode", mode, sizeof(mode));
    formGet(body, n, "dhcp", dhcp, sizeof(dhcp));
    formGet(body, n, "ip", ip, sizeof(ip));
    formGet(body, n, "sn", sn, sizeof(sn));
    formGet(body, n, "gw", gw, sizeof(gw));
    formGet(body, n, "dns", dns, sizeof(dns));
    formGet(body, n, "ssid", ssid, sizeof(ssid));
    formGet(body, n, "wpass", wpass, sizeof(wpass));
    formGet(body, n, "wclear", wclear, sizeof(wclear));
    formGet(body, n, "web", web, sizeof(web));
    formGet(body, n, "fo", fo, sizeof(fo));

    char localErr[160];
    localErr[0] = '\0';
    char err[200];
    err[0] = '\0';
    bool persisted = false;

    bool ok = settingsUpdate([&](Settings &s) -> bool {
        char *e;
        long u = strtol(unit, &e, 10);
        if (unit[0] == '\0' || *e != '\0' || u < 1 || u > 247) { copyStr(localErr, sizeof(localErr), "Slave ID must be 1-247."); return false; }
        long p = strtol(port, &e, 10);
        if (port[0] == '\0' || *e != '\0' || p < 1 || p > 65535) { copyStr(localErr, sizeof(localErr), "Modbus port must be 1-65535."); return false; }
        s.unitId = (uint8_t)u;
        s.mbPort = (uint16_t)p;
        if (strlen(allow) > 15) { copyStr(localErr, sizeof(localErr), "Allowed client IP invalid."); return false; }
        copyStr(s.allowIp, sizeof(s.allowIp), allow);

        long m = strtol(mode, &e, 10);
        s.commMode = (uint8_t)((m == 1 || m == 2) ? m : 0);
        s.useDhcp = (strcmp(dhcp, "0") != 0);
        if (strlen(ip) > 15 || strlen(sn) > 15 || strlen(gw) > 15 || strlen(dns) > 15)
        {
            copyStr(localErr, sizeof(localErr), "IP field too long.");
            return false;
        }
        if (!s.useDhcp || ip[0] != '\0') copyStr(s.ip, sizeof(s.ip), ip);
        if (!s.useDhcp || sn[0] != '\0') copyStr(s.sn, sizeof(s.sn), sn);
        if (!s.useDhcp || gw[0] != '\0') copyStr(s.gw, sizeof(s.gw), gw);
        if (!s.useDhcp || dns[0] != '\0') copyStr(s.dns, sizeof(s.dns), dns);

        if (strlen(ssid) > 32 || strlen(wpass) > 63) { copyStr(localErr, sizeof(localErr), "Wi-Fi SSID/password too long."); return false; }
        copyStr(s.wifiSsid, sizeof(s.wifiSsid), ssid);
        if (wclear[0] == '1')
            s.wifiPass[0] = '\0';
        else if (wpass[0] != '\0')
            copyStr(s.wifiPass, sizeof(s.wifiPass), wpass);

        s.webEnabled = (strcmp(web, "0") != 0);
        s.failover = (strcmp(fo, "0") != 0);
        return true;
    }, err, sizeof(err), &persisted);

    if (!ok)
    {
        sendSimple(400, "Invalid settings", localErr[0] ? localErr : (err[0] ? err : "Rejected."));
        return;
    }

    if (!persisted)
    {
        // RAM me lag gaya (net task live apply karega) par flash me NAHI gaya: restart karne se change gayab ho jaata
        sendSimple(200, "Applied - NOT saved",
                   "Settings are active now, but flash storage is unavailable, so they will be LOST at the next restart. "
                   "Service the device (NVS/flash).");
        logLine("[WEB] Settings applied but NOT persisted (NVS problem). No restart requested.");
        return;
    }
    Settings now;
    settingsGet(now);
    Out o(cur_.c);
    sendHead(o, 200, "text/html; charset=utf-8", nullptr);
    o.str("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>");
    if (!now.useDhcp)
    {
        // naye static IP par browser khud chala jaayega (restart ke baad)
        o.str("<meta http-equiv='refresh' content='20;url=http://");
        o.esc(now.ip);
        o.str("/'>");
    }
    o.str("<style>");
    o.str(CSS);
    o.str("</style></head><body><div class='box'><h2 style='color:#2e7d32'>Settings Saved</h2><p>Device is restarting.</p>");
    if (!now.useDhcp)
    {
        o.str("<p>New address: <a href='http://");
        o.esc(now.ip);
        o.str("/'>http://");
        o.esc(now.ip);
        o.str("</a><br><small>This page will open it automatically in about 20 seconds. "
              "Your PC must be in the same subnet as the new IP.</small></p>");
    }
    else
        o.str("<p>IP is assigned by DHCP. Check your router, or send <b>GET#</b> over Bluetooth to see it.</p>");
    o.str("</div></body></html>");
    o.flush();
    logLine("[WEB] Settings saved. Restarting...");
    requestRestart(2000);
}

// POST /password : current password check + naya password save. Restart nahi; browser naye password se dobara login maangta hai.
void WebConfig::handlePassword(const Settings &cur, const char *body, size_t n)
{
    char tok[40];
    formGet(body, n, "csrf", tok, sizeof(tok));
    if (!csrfValid(tok))
    {
        sendSimple(403, "Session expired", "Please reload the page and try again.");
        return;
    }
    csrf_[0] = '\0';

    char cpass[40], npass[40], npass2[40];
    formGet(body, n, "cpass", cpass, sizeof(cpass));
    formGet(body, n, "npass", npass, sizeof(npass));
    formGet(body, n, "npass2", npass2, sizeof(npass2));

    const char *bad = nullptr;
    if (!constTimeEquals(cpass, cur.adminPass, 32))
        bad = "Current password is wrong.";
    else if (strcmp(npass, npass2) != 0)
        bad = "New passwords do not match.";
    else if (!passwordAcceptable(npass))
        bad = "Password must be 5-31 printable chars, no spaces, no '#'.";
    else if (strcmp(npass, cur.adminPass) == 0)
        bad = "New password must be different from the current password.";
    if (bad)
    {
        memset(cpass, 0, sizeof(cpass)); memset(npass, 0, sizeof(npass)); memset(npass2, 0, sizeof(npass2));
        sendSimple(400, "Password not changed", bad);
        return;
    }

    char err[200];
    err[0] = '\0';
    bool persisted = false;
    bool ok = settingsUpdate([&](Settings &s) -> bool {
        copyStr(s.adminPass, sizeof(s.adminPass), npass);
        return true;
    }, err, sizeof(err), &persisted);
    memset(cpass, 0, sizeof(cpass)); memset(npass, 0, sizeof(npass)); memset(npass2, 0, sizeof(npass2));

    if (!ok)
    {
        sendSimple(400, "Password not changed", err[0] ? err : "Rejected.");
        return;
    }
    if (!persisted)
    {
        sendSimple(200, "Password changed - NOT saved",
                   "The new password works now, but flash storage is unavailable, so it will be LOST at the next restart.");
        logLine("[WEB] Password changed in RAM only (NVS problem).");
        return;
    }
    sendSimple(200, "Password Changed",
               "The new password is saved (web + Bluetooth). Open the page again and log in with user admin and the new password.");
    logLine("[WEB] Admin password changed.");
}
