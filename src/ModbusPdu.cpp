#include "ModbusPdu.h"
#include "config.h"

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static size_t buildException(const uint8_t *rx, uint8_t fc, uint8_t code, uint8_t *tx)
{
    tx[0] = rx[0];
    tx[1] = rx[1];
    tx[2] = 0;
    tx[3] = 0;
    put16(tx + 4, 3);
    tx[6] = rx[6];
    tx[7] = (uint8_t)(fc | 0x80);
    tx[8] = code;
    return 9;
}

MbFrameResult mbProcessFrame(const uint8_t *rx, size_t rxLen,
                             uint8_t unitId, const MbRegs &regs,
                             uint8_t *tx, size_t txCap,
                             size_t *consumed, size_t *respLen)
{
    *consumed = 0;
    *respLen = 0;
    if (txCap < 16)
        return MB_FRAME_BAD;
    if (rxLen < 7)
        return MB_NEED_MORE;

    uint16_t proto = (uint16_t)((rx[2] << 8) | rx[3]);
    uint16_t len = (uint16_t)((rx[4] << 8) | rx[5]);
    if (proto != 0)
        return MB_FRAME_BAD;
    if (len < 2 || len > 254) // unit + FC minimum, unit + 253 PDU maximum
        return MB_FRAME_BAD;

    size_t total = 6u + len;
    if (rxLen < total)
        return MB_NEED_MORE;
    *consumed = total;

    // Modbus-TCP implementation guide: directly-addressed server should answer unit 0xFF too.
    // Bahut se SCADA/Modbus-TCP masters default unit ID 0 bhejte hain -> 0 ko bhi jawab do (TCP par broadcast nahi hota).
    if (rx[6] != unitId && rx[6] != 0xFF && rx[6] != 0x00)
        return MB_FRAME_OK; // doosre slave ke liye: chup raho

    uint8_t fc = rx[7];
    if (fc != 0x03 && fc != 0x04)
    {
        *respLen = buildException(rx, fc, 0x01, tx); // illegal function
        return MB_FRAME_OK;
    }
    if (len != 6) // unit + fc + addr(2) + qty(2)
    {
        *respLen = buildException(rx, fc, 0x03, tx); // illegal data value
        return MB_FRAME_OK;
    }

    uint32_t addr = (uint32_t)((rx[8] << 8) | rx[9]);
    uint32_t qty = (uint32_t)((rx[10] << 8) | rx[11]);
    if (qty < 1 || qty > 125)
    {
        *respLen = buildException(rx, fc, 0x03, tx);
        return MB_FRAME_OK;
    }
    if (addr >= MB_REG_COUNT || addr + qty > MB_REG_COUNT)
    {
        *respLen = buildException(rx, fc, 0x02, tx); // illegal data address
        return MB_FRAME_OK;
    }

    uint16_t reg[MB_REG_COUNT];
    reg[0] = regs.valid ? (uint16_t)regs.temp : (uint16_t)MB_TEMP_INVALID;
    reg[1] = regs.valid ? regs.hum : (uint16_t)MB_HUM_INVALID;

    tx[0] = rx[0];
    tx[1] = rx[1];
    tx[2] = 0;
    tx[3] = 0;
    put16(tx + 4, (uint16_t)(3 + 2 * qty));
    tx[6] = rx[6];
    tx[7] = fc;
    tx[8] = (uint8_t)(2 * qty);
    for (uint32_t i = 0; i < qty; i++)
        put16(tx + 9 + 2 * i, reg[addr + i]);
    *respLen = 9 + 2 * qty;
    return MB_FRAME_OK;
}
