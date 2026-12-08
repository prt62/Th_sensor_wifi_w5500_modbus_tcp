#include "ModbusServer.h"
#include "ModbusPdu.h"
#include "SharedState.h"
#include "Log.h"

void ModbusServer::drop(int i)
{
    if (lst_ && c_[i].c)
        lst_->release(c_[i]);
    c_[i] = Conn();
    rxLen_[i] = 0;
}

void ModbusServer::detach()
{
    for (int i = 0; i < MB_MAX_CLIENTS; i++)
        drop(i);
    lst_ = nullptr;
}

void ModbusServer::attach(Listener *l)
{
    detach();
    lst_ = l;
}

uint8_t ModbusServer::clients() const
{
    uint8_t n = 0;
    for (int i = 0; i < MB_MAX_CLIENTS; i++)
        if (c_[i].c)
            n++;
    return n;
}

void ModbusServer::service(const Settings &s, bool settingsChanged)
{
    if (lst_ == nullptr)
        return;

    IPAddress allow;
    bool haveAllow = (s.allowIp[0] != '\0') && allow.fromString(s.allowIp);
    uint8_t tx[32];

    // 1) pehle existing clients ka data padho (taaki accept() unhe dobara na dikhaye)
    for (int i = 0; i < MB_MAX_CLIENTS; i++)
    {
        if (!c_[i].c)
            continue;
        if (settingsChanged && haveAllow && c_[i].remote != allow)
        {
            drop(i);
            continue;
        }
        Client &cl = *c_[i].c;
        int av = cl.available();
        if (av > 0)
        {
            size_t room = MB_RX_BUF - rxLen_[i];
            if (room == 0)
            {
                drop(i);
                continue;
            }
            size_t n = ((size_t)av < room) ? (size_t)av : room;
            int r = cl.read(rx_[i] + rxLen_[i], n);
            if (r > 0)
            {
                rxLen_[i] += (uint16_t)r;
                last_[i] = millis();
            }
        }

        for (int k = 0; k < 8 && rxLen_[i] > 0; k++) // fairness: ek pass me max 8 frames
        {
            RegSnapshot rs = sharedReadRegs();
            MbRegs regs = {rs.temp, rs.hum, rs.valid};
            size_t used = 0, resp = 0;
            MbFrameResult fr = mbProcessFrame(rx_[i], rxLen_[i], s.unitId, regs, tx, sizeof(tx), &used, &resp);
            if (fr == MB_NEED_MORE)
                break;
            if (fr == MB_FRAME_BAD)
            {
                drop(i);
                break;
            }
            memmove(rx_[i], rx_[i] + used, rxLen_[i] - used);
            rxLen_[i] -= (uint16_t)used;
            if (resp > 0 && cl.write(tx, resp) != resp)
            {
                drop(i);
                break;
            }
        }
        if (!c_[i].c)
            continue;
        if (av <= 0 && !cl.connected())
            drop(i);
        else if ((uint32_t)(millis() - last_[i]) > MB_IDLE_TIMEOUT_MS)
            drop(i);
    }

    // 2) naye clients
    for (int guard = 0; guard < 4; guard++)
    {
        Conn n;
        if (!lst_->accept(n))
            break;
        if (haveAllow && n.remote != allow)
        {
            lst_->release(n);
            continue;
        }
        // listener device ke apne IP par hi: rescue-AP (192.168.4.1) ya kisi aur local IP par aaya connection reject
        if (bind_ != IPAddress(0, 0, 0, 0) && n.local != IPAddress(0, 0, 0, 0) && n.local != bind_)
        {
            lst_->release(n);
            continue;
        }
        int slot = -1;
        for (int i = 0; i < MB_MAX_CLIENTS; i++)
            if (!c_[i].c)
            {
                slot = i;
                break;
            }
        if (slot < 0)
        {
            lst_->release(n); // sab slots bhare -> naya reject
            continue;
        }
        c_[slot] = n;
        rxLen_[slot] = 0;
        last_[slot] = millis();
    }
}
