#include "down_protocol.h"

#include <initializer_list>
#include <string.h>

namespace down
{

uint8_t frameLength(uint8_t h)
{
    switch (h)
    {
    case header::COMMAND: return 4;
    case header::SETTINGS_WRITE: return 6;
    case header::TELEMETRY: return 8;
    case header::SETTINGS: return 6;
    case header::SLOT: return 7;
    default: return 0;
    }
}

uint8_t checksum(const uint8_t *data, size_t len)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < len; i++)
        sum += data[i];
    return (uint8_t)(sum & 0xFF);
}

static Frame make(std::initializer_list<uint8_t> body)
{
    Frame f;
    for (uint8_t v : body)
        f.b[f.len++] = v;
    f.b[f.len] = checksum(f.b, f.len);
    f.len++;
    return f;
}

static Frame command(uint8_t a, uint8_t b) { return make({header::COMMAND, a, b}); }

uint8_t jogCode(Target t, bool up)
{
    uint8_t base = 0;
    switch (t)
    {
    case Target::LF: base = 0x0A; break;
    case Target::RF: base = 0x08; break;
    case Target::LR: base = 0x10; break;
    case Target::RR: base = 0x0E; break;
    case Target::Front: base = 0x06; break;
    case Target::Rear: base = 0x0C; break;
    }
    return up ? base : (uint8_t)(base + 1);
}

Frame buildJog(Target t, bool up)
{
    uint8_t c = jogCode(t, up);
    return command(c, c);
}

Frame buildApplyGear(uint8_t gear) { return command(0x18, gear); }
Frame buildReadGear(uint8_t gear) { return command((uint8_t)(0xD0 + gear), (uint8_t)(0xD0 + gear)); }
Frame buildReadPin() { return command(0xD6, 0xD6); }
Frame buildReadSettings() { return command(0x5D, 0x5D); }
Frame buildNormalState() { return command(0x00, 0x05); }
Frame buildLieDown() { return command(0x13, 0x13); }

Frame buildSaveGear(uint8_t gear, uint8_t lf, uint8_t lr, uint8_t rr, uint8_t rf)
{
    return make({header::SLOT, gear, lf, lr, rr, rf});
}

Frame buildSetPin(uint8_t hi, uint8_t lo) { return make({header::SLOT, PIN_SLOT, hi, lo, hi, lo}); }

Frame buildLogin(uint8_t hi, uint8_t lo)
{
    Frame f = make({header::SLOT, PIN_SLOT, 0x12, 0x34, hi, lo});
    f.b[6] = (uint8_t)((header::SLOT + PIN_SLOT + 12 + 34 + hi + lo) & 0xFF);
    return f;
}

Frame buildSettingsWrite(const uint8_t d[4]) { return make({header::SETTINGS_WRITE, d[0], d[1], d[2], d[3]}); }

Telemetry decodeTelemetry(const Frame &f)
{
    Telemetry t;
    t.gear = f.b[1] <= GEAR_COUNT ? f.b[1] : 0;
    t.tank = f.b[2];
    t.lf = f.b[3];
    t.lr = f.b[4];
    t.rr = f.b[5];
    t.rf = f.b[6];
    return t;
}

GearRecord decodeGear(const Frame &f)
{
    GearRecord g;
    g.gear = f.b[1];
    g.lf = f.b[2];
    g.lr = f.b[3];
    g.rr = f.b[4];
    g.rf = f.b[5];
    return g;
}

PinRecord decodePin(const Frame &f)
{
    PinRecord p;
    p.hi = f.b[2];
    p.lo = f.b[3];
    p.set = !(p.hi == 0 && p.lo == 0);
    return p;
}

Settings decodeSettings(const Frame &f)
{
    Settings s;
    memcpy(s.d, &f.b[1], 4);
    return s;
}

void FrameParser::push(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++)
    {
        if (count_ == sizeof(buf_))
        {
            drop(1); // only reachable if next() is never called
            errors_++;
        }
        buf_[count_++] = data[i];
    }
}

void FrameParser::drop(size_t n)
{
    if (n >= count_)
    {
        count_ = 0;
        return;
    }
    memmove(buf_, buf_ + n, count_ - n);
    count_ -= n;
}

bool FrameParser::next(Frame &out)
{
    while (count_ > 0)
    {
        uint8_t len = frameLength(buf_[0]);
        if (len == 0)
        {
            drop(1);
            errors_++;
            continue;
        }
        if (count_ < len)
            return false;
        if (checksum(buf_, len - 1) != buf_[len - 1])
        {
            drop(1);
            errors_++;
            continue;
        }
        out.len = len;
        memcpy(out.b, buf_, len);
        drop(len);
        return true;
    }
    return false;
}

} // namespace down
