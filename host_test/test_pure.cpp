#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/Validate.h"
#include "../src/ModbusPdu.h"
#include "../src/NetPolicy.h"

static int g_pass = 0;
#define CHECK(c) do { if(!(c)){ printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } g_pass++; } while(0)

static size_t req(uint8_t *b, uint16_t tid, uint8_t unit, uint8_t fc, uint16_t addr, uint16_t qty)
{
    b[0] = tid >> 8; b[1] = tid & 0xFF; b[2] = 0; b[3] = 0; b[4] = 0; b[5] = 6;
    b[6] = unit; b[7] = fc; b[8] = addr >> 8; b[9] = addr & 0xFF; b[10] = qty >> 8; b[11] = qty & 0xFF;
    return 12;
}

int main()
{
    // ---------------- Validate ----------------
    uint8_t o[4];
    CHECK(parseIPv4("192.168.1.100", o) && o[0] == 192 && o[3] == 100);
    CHECK(!isValidIPv4("256.1.1.1"));
    CHECK(!isValidIPv4("1.2.3"));
    CHECK(!isValidIPv4("1.2.3.4.5"));
    CHECK(!isValidIPv4(" 1.2.3.4"));
    CHECK(!isValidIPv4("+1.2.3.4"));
    CHECK(!isValidIPv4("1.2.3.4 "));
    CHECK(!isValidIPv4("1111.2.3.4"));
    CHECK(!isValidIPv4(""));
    CHECK(isValidNetmask("255.255.255.0") && isValidNetmask("255.255.254.0") && isValidNetmask("255.255.255.255"));
    CHECK(!isValidNetmask("255.0.255.0") && !isValidNetmask("0.0.0.0") && !isValidNetmask("255.255.255.1"));
    CHECK(isUsableHostIP("10.0.0.5") && !isUsableHostIP("0.0.0.0") && !isUsableHostIP("127.0.0.1") && !isUsableHostIP("224.0.0.1"));
    CHECK(sameSubnet("192.168.1.100", "255.255.255.0", "192.168.1.1"));
    CHECK(!sameSubnet("192.168.1.100", "255.255.255.0", "192.168.2.1"));
    CHECK(constTimeEquals("abc", "abc", 32) && !constTimeEquals("abc", "abd", 32) && !constTimeEquals("abc", "abcd", 32));
    char d[16];
    copyStr(d, 4, "abcdef"); CHECK(strcmp(d, "abc") == 0);
    char out[64];
    urlDecode("a%20b+c%2Fd%zz%0", 16, out, sizeof out); CHECK(strcmp(out, "a b c/d%zz%0") == 0);
    urlDecode("ab%00cd", 7, out, sizeof out); CHECK(strcmp(out, "abcd") == 0);
    urlDecode("abcdefgh", 8, out, 4); CHECK(strcmp(out, "abc") == 0);
    const char *body = "unit=5&ip=192.168.1.9&ssid=My+Net%26x&empty=&csrf=ab12";
    CHECK(formGet(body, strlen(body), "unit", out, sizeof out) && strcmp(out, "5") == 0);
    CHECK(formGet(body, strlen(body), "ssid", out, sizeof out) && strcmp(out, "My Net&x") == 0);
    CHECK(formGet(body, strlen(body), "empty", out, sizeof out) && out[0] == 0);
    CHECK(formGet(body, strlen(body), "csrf", out, sizeof out) && strcmp(out, "ab12") == 0);
    CHECK(!formGet(body, strlen(body), "nokey", out, sizeof out));
    CHECK(!formGet(body, strlen(body), "uni", out, sizeof out)); // prefix match nahi hona chahiye
    CHECK(isPrintableAscii("Abc123!", false) && !isPrintableAscii("a b", false) && isPrintableAscii("a b", true) && !isPrintableAscii("a\x01", true));
    CHECK(strcmp(htmlEscChar('<'), "&lt;") == 0 && htmlEscChar('a') == nullptr);

    // ---------------- Modbus ----------------
    uint8_t rx[300], tx[300];
    size_t used, rl;
    MbRegs regs = { 2534, 553, true };

    size_t n = req(rx, 0x1234, 1, 4, 0, 2);
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK);
    CHECK(used == 12 && rl == 13);
    CHECK(tx[0] == 0x12 && tx[1] == 0x34 && tx[2] == 0 && tx[3] == 0 && tx[4] == 0 && tx[5] == 7);
    CHECK(tx[6] == 1 && tx[7] == 4 && tx[8] == 4);
    CHECK(tx[9] == (2534 >> 8) && tx[10] == (2534 & 0xFF) && tx[11] == (553 >> 8) && tx[12] == (553 & 0xFF));

    // FC03 same table
    n = req(rx, 1, 1, 3, 0, 1);
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK && rl == 11 && tx[7] == 3 && tx[8] == 2);
    // sirf humidity (30002)
    n = req(rx, 1, 1, 4, 1, 1);
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK && rl == 11 && tx[9] == (553 >> 8) && tx[10] == (553 & 0xFF));

    // negative temperature: -12.34 C = -1234 -> two's complement
    MbRegs neg = { -1234, 400, true };
    n = req(rx, 1, 1, 4, 0, 1);
    mbProcessFrame(rx, n, 1, neg, tx, sizeof tx, &used, &rl);
    CHECK((int16_t)((tx[9] << 8) | tx[10]) == -1234);

    // invalid sensor -> sentinel values
    MbRegs bad = { 0, 0, false };
    n = req(rx, 1, 1, 4, 0, 2);
    mbProcessFrame(rx, n, 1, bad, tx, sizeof tx, &used, &rl);
    CHECK(tx[9] == 0x7F && tx[10] == 0xFF && tx[11] == 0xFF && tx[12] == 0xFF);

    // wrong address / qty
    n = req(rx, 1, 1, 4, 2, 1);  mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[7] == 0x84 && tx[8] == 2);
    n = req(rx, 1, 1, 4, 1, 2);  mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[7] == 0x84 && tx[8] == 2);
    n = req(rx, 1, 1, 4, 0, 0);  mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[8] == 3);
    n = req(rx, 1, 1, 4, 0, 126); mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[8] == 3);
    n = req(rx, 1, 1, 4, 65535, 65535); mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[8] == 3); // qty check pehle (spec)
    n = req(rx, 1, 1, 4, 65535, 2); mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[8] == 2); // overflow safe
    // unsupported function (write single register) -> illegal function
    n = req(rx, 1, 1, 6, 0, 5);  mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl); CHECK(rl == 9 && tx[7] == 0x86 && tx[8] == 1);
    // wrong unit id -> silent ignore, frame consume
    n = req(rx, 1, 9, 4, 0, 1);
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK && used == 12 && rl == 0);
    // length field != 6 for FC04 -> illegal data value
    n = req(rx, 1, 1, 4, 0, 1); rx[5] = 7; rx[12] = 0;
    mbProcessFrame(rx, 13, 1, regs, tx, sizeof tx, &used, &rl); CHECK(used == 13 && rl == 9 && tx[8] == 3);

    // framing: partial -> need more
    n = req(rx, 1, 1, 4, 0, 2);
    for (size_t k = 0; k < 12; k++)
        CHECK(mbProcessFrame(rx, k, 1, regs, tx, sizeof tx, &used, &rl) == MB_NEED_MORE);
    // bad protocol id / bad length -> BAD
    n = req(rx, 1, 1, 4, 0, 2); rx[3] = 1;
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_BAD);
    n = req(rx, 1, 1, 4, 0, 2); rx[5] = 1;
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_BAD);
    n = req(rx, 1, 1, 4, 0, 2); rx[4] = 1; rx[5] = 0;
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_BAD);
    // two back-to-back frames
    uint8_t two[24];
    req(two, 1, 1, 4, 0, 1); req(two + 12, 2, 1, 4, 1, 1);
    CHECK(mbProcessFrame(two, 24, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK && used == 12 && tx[1] == 1);
    CHECK(mbProcessFrame(two + used, 24 - used, 1, regs, tx, sizeof tx, &used, &rl) == MB_FRAME_OK && used == 12 && tx[1] == 2);
    // tiny tx buffer is rejected, never overflowed
    n = req(rx, 1, 1, 4, 0, 2);
    CHECK(mbProcessFrame(rx, n, 1, regs, tx, 8, &used, &rl) == MB_FRAME_BAD);

    // ---------------- NetPolicy ----------------
    const uint32_t FO = 60000;
    CHECK(netSelectInterface(1, 1, false, false, true, false, 0, FO, true) == 2);   // LAN cut, wifi backup
    CHECK(netSelectInterface(1, 1, false, false, false, false, 0, FO, true) == 1);  // wifi configured nahi -> LAN par hi
    CHECK(netSelectInterface(1, 2, true, true, true, true, 0, FO, true) == 1);     // LAN back
    CHECK(netSelectInterface(2, 2, true, true, true, false, 61000, FO, true) == 1);// wifi 60s down + LAN up
    CHECK(netSelectInterface(2, 2, true, true, true, false, 1000, FO, true) == 2);
    CHECK(netSelectInterface(2, 2, false, false, true, false, 90000, FO, true) == 2);
    CHECK(netSelectInterface(2, 1, true, true, true, true, 0, FO, true) == 2);     // wifi restored
    CHECK(netSelectInterface(2, 1, false, false, true, false, 0, FO, true) == 2);   // LAN backup lost
    CHECK(netSelectInterface(2, 1, true, true, true, false, 0, FO, true) == 1);
    CHECK(netSelectInterface(2, 2, true, true, false, false, 0, FO, true) == 1);   // SSID set nahi + LAN link -> turant LAN
    CHECK(netSelectInterface(2, 2, false, false, false, false, 0, FO, true) == 2);  // SSID nahi, LAN link bhi nahi -> wahin
    CHECK(netSelectInterface(2, 2, true, true, true, false, 0, FO, true) == 2);    // SSID set hai -> Wi-Fi ko mauka

    printf("ALL OK (%d checks)\n", g_pass);
    return 0;
}
