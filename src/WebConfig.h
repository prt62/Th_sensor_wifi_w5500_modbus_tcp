#pragma once
#include "Transport.h"
#include "Settings.h"

// Chhota HTTP server (Client& par chalta hai, isliye Wi-Fi AUR W5500 LAN dono par kaam karta hai).
// Device ka current IP browser me daalo -> config page. Sirf net task chalata hai.
//   GET  /            : config page (Basic auth)
//   GET  /status.json : live status (Basic auth)
//   POST /save        : settings save + restart (Basic auth + CSRF token)
//   POST /password    : password change (current password + CSRF), restart nahi
class WebConfig
{
public:
    static const int MAX_LISTENERS = 2;
    void setListener(int idx, Listener *l);   // nullptr = us slot par web band
    void releaseAll();
    void service(const Settings &s);

private:
    enum AuthResult { AUTH_OK, AUTH_FAIL, AUTH_LOCKED };

    void       finish();
    void       pump(const Settings &s);
    void       route(const Settings &s, const char *method, const char *path,
                     const char *head, size_t headLen, const char *body, size_t bodyLen);
    AuthResult authCheck(const Settings &s, const char *head, size_t headLen);
    void       sendPage(const Settings &s);
    void       sendStatusJson(const Settings &s);
    void       handleSave(const char *body, size_t bodyLen);
    void       handlePassword(const Settings &cur, const char *body, size_t bodyLen);
    void       sendSimple(int code, const char *title, const char *msg, const char *extraHeader = nullptr);
    bool       csrfValid(const char *tok);
    void       csrfIssue(char *out, size_t n);

    Listener *lst_[MAX_LISTENERS] = {nullptr, nullptr};
    Conn      cur_;
    Listener *curLst_ = nullptr;
    uint32_t  startMs_ = 0;
    size_t    reqLen_ = 0;

    // brute-force protection (sirf net task ki state)
    uint8_t   authFails_ = 0;
    uint8_t   lockRounds_ = 0;
    uint32_t  lockUntil_ = 0;
    // CSRF token
    char      csrf_[17] = {0};
    uint32_t  csrfExpiry_ = 0;
};
