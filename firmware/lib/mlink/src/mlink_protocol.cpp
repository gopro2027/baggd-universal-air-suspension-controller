#include "mlink_protocol.h"

#include <stdio.h>
#include <string.h>

namespace mlink
{

uint8_t checksum(const uint8_t *bytes, size_t from, size_t to)
{
    uint32_t sum = 0;
    for (size_t i = from; i < to; i++)
        sum += bytes[i];
    return (uint8_t)(~sum & 0xFF);
}

Packet encodeFrame(uint16_t pgn, const uint8_t *data, uint8_t len, uint8_t source)
{
    Packet p;
    p.bytes[0] = 0xAA;
    p.bytes[1] = 0x55;
    p.bytes[2] = 0xAA;
    p.bytes[3] = 0x56;
    p.bytes[4] = MESSAGE_ID;
    p.bytes[5] = pgn & 0xFF;
    p.bytes[6] = (pgn >> 8) & 0xFF;
    p.bytes[7] = source;
    p.bytes[8] = len;
    if (len)
        memcpy(&p.bytes[9], data, len);
    p.bytes[9 + len] = checksum(p.bytes, 4, 9 + len);
    p.len = (uint16_t)(10 + len);
    return p;
}

// ---------------------------------------------------------------- FrameParser

FrameParser::FrameParser(Callback onFrame, int acceptSource)
    : onFrame_(std::move(onFrame)), acceptSource_(acceptSource) {}

void FrameParser::reset()
{
    sync_ = 0;
    state_ = State::Sync;
    count_ = 0;
}

void FrameParser::push(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++)
        pushByte(data[i]);
}

void FrameParser::pushByte(uint8_t b)
{
    // The sync pattern restarts the parser wherever it appears, even mid-frame.
    sync_ = (sync_ << 8) | b;
    if (sync_ == 0xAA55AA56u)
    {
        state_ = State::Header;
        count_ = 0;
    }
    if (state_ == State::Sync)
        return;

    // buf[0] = 0x56 (last sync byte), [1] messageId, [2] pgnLo, [3] pgnHi, [4] src, [5] len,
    // [6..6+len) data, [6+len] checksum.
    buf_[count_++] = b;
    if (state_ == State::Header)
    {
        if (count_ < 6)
            return;
        bool sourceOk = acceptSource_ == ACCEPT_ANY_SOURCE || buf_[4] == (uint8_t)acceptSource_;
        if (buf_[1] == MESSAGE_ID && sourceOk)
        {
            state_ = State::Data;
        }
        else
        {
            errors++;
            state_ = State::Sync;
        }
        return;
    }

    size_t len = buf_[5];
    if (count_ < len + 7)
        return;
    size_t end = len + 6;
    if (checksum(buf_, 1, end) == buf_[end])
    {
        Frame f;
        f.pgn = (uint16_t)(buf_[2] | (buf_[3] << 8));
        f.source = buf_[4];
        f.len = (uint8_t)len;
        memcpy(f.data, &buf_[6], len);
        if (onFrame_)
            onFrame_(f);
    }
    else
    {
        errors++;
    }
    state_ = State::Sync;
}

// ---------------------------------------------------------------- names

const char *modeName(uint8_t m)
{
    static const char *names[] = {
        "Preset height", "Manual height", "Preset pressure", "Manual pressure", "Direct control",
        "Manual control", "Calibrate limits", "Calibrate pressure", "Calibrate height",
        "Factory pressure cal", "Calibrate accel", "Init", "Manual height cal", "Show mode",
        "Leak detect", "Manual pressure cal", "Calibration in progress", "Error"};
    return m < sizeof(names) / sizeof(names[0]) ? names[m] : "Unknown";
}

// ---------------------------------------------------------------- builders

Packet buildControllerStatus(const ControllerStatus &s)
{
    uint8_t d[5];
    if (s.controlMode == mode::CAL_BUSY)
    {
        memset(d, 0xFF, sizeof(d));
    }
    else
    {
        d[0] = s.status;
        d[1] = s.controlMode;
        d[2] = s.modeParam;
        d[3] = s.commandSeq;
        d[4] = (uint8_t)((s.compressorDisabled & 0x03) | ((s.compressorForceOn << 2) & 0x0C));
    }
    return encodeFrame(pgn::CONTROLLER_STATUS, d, 5);
}

Packet buildManualControl(const uint8_t springs[4], uint8_t dir)
{
    uint8_t d[2];
    d[0] = (uint8_t)((springs[0] & 3) | ((springs[1] & 3) << 2) | ((springs[2] & 3) << 4) | ((springs[3] & 3) << 6));
    d[1] = dir;
    return encodeFrame(pgn::MANUAL_CONTROL, d, 2);
}

Packet buildConnect(const uint8_t clientId[8])
{
    return encodeFrame(pgn::CONNECT, clientId, 8);
}

Packet buildGetVariable(uint8_t variableId)
{
    uint8_t d[8] = {action::READ, variableId, 0, 0, 0, 0, 0, 0};
    return encodeFrame(pgn::VARIABLE, d, 8);
}

Packet buildSetVariable(uint8_t variableId, uint8_t value)
{
    uint8_t d[8] = {action::WRITE, variableId, value, 0, 0, 0, 0, 0};
    return encodeFrame(pgn::VARIABLE, d, 8);
}

Packet buildGetRecord(uint8_t recordId, uint8_t variableId)
{
    uint8_t d[8] = {action::READ, recordId, variableId, 0, 0, 0, 0, 0};
    return encodeFrame(pgn::EE_MEMORY, d, 8);
}

Packet buildWriteRecord(uint8_t recordId, uint8_t variableId, uint32_t value, bool legacyEncoding)
{
    uint8_t d[8] = {
        action::WRITE,
        recordId,
        variableId,
        (uint8_t)(value & 0xFF),
        (uint8_t)((value >> 8) & 0xFF),
        (uint8_t)((value >> 16) & 0xFF),
        (uint8_t)((value >> (legacyEncoding ? 14 : 24)) & 0xFF),
        0xFF};
    return encodeFrame(pgn::EE_MEMORY, d, 8);
}

Packet buildCommitFlash()
{
    uint8_t d[8] = {action::COMMIT_FLASH, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    return encodeFrame(pgn::EE_MEMORY, d, 8);
}

Packet buildGetSector(uint8_t recordId)
{
    uint8_t d[8] = {action::READ, recordId, 0, 0, 0, 0, 0, 0};
    return encodeFrame(pgn::EE_SECTOR_READ, d, 8);
}

// ---------------------------------------------------------------- decoders

static inline uint8_t at(const Frame &f, size_t i) { return i < f.len ? f.data[i] : 0; }
static inline uint16_t u16(const Frame &f, size_t i) { return (uint16_t)(at(f, i) | (at(f, i + 1) << 8)); }
static inline uint32_t u32(const Frame &f, size_t i)
{
    return (uint32_t)at(f, i) | ((uint32_t)at(f, i + 1) << 8) | ((uint32_t)at(f, i + 2) << 16) | ((uint32_t)at(f, i + 3) << 24);
}

EcuStatus decodeEcuStatus(const Frame &f)
{
    EcuStatus s;
    s.okState = at(f, 0) & 3;
    s.pressureState = (at(f, 0) >> 2) & 3;
    s.pcState = (at(f, 0) >> 4) & 3;
    s.activeMode = at(f, 1);
    s.modeStep = at(f, 2);
    s.controlMode = at(f, 3);
    s.modeParam = at(f, 4);
    s.controlSource = at(f, 5);
    s.ecuSeq = at(f, 6);
    s.demoMode = (at(f, 7) & 1) != 0;
    return s;
}

void decodeQuad(const Frame &f, uint16_t out[4])
{
    for (int i = 0; i < 4; i++)
        out[i] = u16(f, i * 2);
}

AnalogStatus decodeAnalogStatus(const Frame &f)
{
    AnalogStatus a;
    a.tank = u16(f, 0);
    a.ext5vSense = u16(f, 2);
    a.pcbTemperature = u16(f, 4);
    a.input1 = u16(f, 6);
    return a;
}

IoStatus decodeIoStatus(const Frame &f)
{
    IoStatus io;
    io.outputs[0] = (at(f, 3) & 3) == 1;
    io.outputs[1] = ((at(f, 3) >> 2) & 3) == 1;
    return io;
}

Accel decodeAccel(const Frame &f)
{
    auto tri = [](uint8_t v) -> uint8_t { return v == 1 ? 1 : v == 0 ? 0 : 255; };
    Accel a;
    a.x = u16(f, 0);
    a.y = u16(f, 2);
    a.z = u16(f, 4);
    a.isMoving = tri(at(f, 6) & 3);
    a.isAccelerating = tri((at(f, 6) >> 2) & 3);
    return a;
}

bool EcuFaults::any() const
{
    return heightSensorLimit || heightSensorNotPresent || pressureSensor || calibration || compressor || power || valve ||
           heightSensorRange || misc;
}

EcuFaults decodeFaults(const Frame &f)
{
    EcuFaults x;
    x.heightSensorLimit = at(f, 0) & 0x0F;
    x.heightSensorNotPresent = (at(f, 0) >> 4) & 0x0F;
    x.pressureSensor = at(f, 1) & 0x1F;
    x.calibration = at(f, 2) & 0x1F;
    x.compressor = at(f, 3) & 0x07;
    x.power = at(f, 4) & 0x0F;
    x.valve = at(f, 5) & 0x3F;
    x.heightSensorRange = at(f, 6) & 0x0F;
    x.misc = at(f, 7) & 0x7F;
    return x;
}

RecordReply decodeRecordReply(const Frame &f)
{
    RecordReply r;
    r.action = at(f, 0);
    r.recordId = at(f, 1);
    r.variableId = at(f, 2);
    r.value = u32(f, 3);
    return r;
}

VariableReply decodeVariableReply(const Frame &f)
{
    VariableReply r;
    r.action = at(f, 0);
    r.variableId = at(f, 1);
    r.value = u32(f, 2);
    return r;
}

SectorReply decodeSectorReply(const Frame &f)
{
    SectorReply r;
    r.action = at(f, 0);
    r.recordId = at(f, 1);
    for (size_t i = 0; i < SECTOR_VALUES && 2 + i * 4 + 3 < f.len; i++)
    {
        r.values[i] = u32(f, 2 + i * 4);
        r.count = (uint8_t)(i + 1);
    }
    return r;
}

void formatVersion(uint32_t v, char *out, size_t outLen)
{
    snprintf(out, outLen, "%u.%u.%u", (unsigned)((v >> 24) & 0xFF), (unsigned)((v >> 16) & 0xFF), (unsigned)((v >> 8) & 0xFF));
}

} // namespace mlink
