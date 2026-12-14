#pragma once
// Thread-safe logging + Bluetooth serial I/O.
// SerialBT ko sirf yahi file chhoti hai, aur har access ek hi (leaf) mutex ke andar hai
// -> Core0 (BT task) aur Core1 (net task / loop) ki lines kabhi mix nahi hoti.
#include <Arduino.h>

void logInit();
void logLine(const char *msg);
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// BT par general logs (IP, SSID, events...) sirf authenticated session ko jaate hain.
// Command ke jawab (AUTH FAILED, errors, GET public status) btReply* se hamesha jaate hain.
void btSetAuthed(bool authed);
void btReply(const char *msg);
void btReplyf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

void btBegin(const char *name);
bool btHasClient();
int  btAvailable();
int  btRead();
