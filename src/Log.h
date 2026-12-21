#pragma once
// Thread-safe logging + Bluetooth serial I/O.
// SerialBT ko sirf yahi file chhoti hai, aur har access ek hi (leaf) mutex ke andar hai
// -> Core0 (BT task) aur Core1 (net task / loop) ki lines kabhi mix nahi hoti.
#include <Arduino.h>

bool logInit();                         // false = mutex ban nahi paya: logging unlocked chalegi (lines mix ho sakti hain), device nahi rukta
void logLine(const char *msg);
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// BT par general logs (IP, SSID, events...) sirf authenticated session ko jaate hain.
// Command ke jawab (AUTH FAILED, errors, GET public status) btReply* se hamesha jaate hain.
void btSetAuthed(bool authed);
void btReply(const char *msg);
void btReplyf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// Sensitive jawab (jaise rescue AP password): SIRF Bluetooth client ko - USB serial log me kabhi nahi.
void btReplyPrivate(const char *msg);
void btReplyfPrivate(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

void btBegin(const char *name);         // optional fixed pairing PIN (factory setup code) + bonded-peer enforcement register
void btService();                       // BT task se har loop: naye peer ka bond check (BT_REQUIRE_BONDING)
bool btHasClient();                     // true sirf jab peer allowed ho (bonded)
int  btAvailable();
int  btRead();
