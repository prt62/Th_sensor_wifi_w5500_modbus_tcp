#pragma once
// Modbus TCP frame handler - PURE logic (koi Arduino/network dependency nahi).
// Server-side: MBAP header validate karta hai, FC03/FC04 (read registers) serve karta hai,
// baaki sab function codes par exception 01 deta hai.
#include <stddef.h>
#include <stdint.h>

struct MbRegs
{
    int16_t  temp;   // degC x 100  (30001)
    uint16_t hum;    // %RH x 10    (30002)
    bool     valid;  // false => invalid-marker values bheje jaate hain
};

enum MbFrameResult
{
    MB_NEED_MORE = 0, // poora frame abhi aaya nahi
    MB_FRAME_OK  = 1, // ek frame process hua (respLen == 0 ho sakta hai: ignore)
    MB_FRAME_BAD = 2  // protocol violation -> connection band karo
};

MbFrameResult mbProcessFrame(const uint8_t *rx, size_t rxLen,
                             uint8_t unitId, const MbRegs &regs,
                             uint8_t *tx, size_t txCap,
                             size_t *consumed, size_t *respLen);
