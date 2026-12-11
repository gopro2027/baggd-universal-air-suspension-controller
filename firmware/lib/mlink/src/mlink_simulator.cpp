#include "mlink_simulator.h"

#include <math.h>
#include <string.h>

namespace mlink
{

static void le16(uint8_t *out, uint32_t v)
{
    out[0] = v & 0xFF;
    out[1] = (v >> 8) & 0xFF;
}
static void le32(uint8_t *out, uint32_t v)
{
    out[0] = v & 0xFF;
    out[1] = (v >> 8) & 0xFF;
    out[2] = (v >> 16) & 0xFF;
    out[3] = (v >> 24) & 0xFF;
}
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static bool isSimCalMode(uint8_t m)
{
    return m == mode::CAL_LIMITS || m == mode::CAL_PRESSURE || m == mode::CAL_HEIGHT ||
           m == mode::CAL_ACCEL || m == mode::CAL_HEIGHT_MANUAL || m == mode::CAL_PRESSURE_MANUAL;
}

Simulator::Simulator(Emit toPhone, SimulatorOptions opts)
    : options(opts), toPhone_(std::move(toPhone)), rx_([this](const Frame &f) { handle(f); }, SOURCE_PHONE)
{
    pressureMode_ = options.pressureMode;
    controlMode_ = pressureMode_ ? mode::PRESSURE_PRESET : mode::HEIGHT_PRESET;

    static const uint16_t heightPresets[5][4] = {
        {150, 150, 150, 150}, {350, 350, 330, 330}, {500, 500, 500, 500}, {650, 650, 640, 640}, {900, 900, 900, 900}};
    static const uint16_t pressurePresets[5][4] = {
        {200, 200, 300, 300}, {450, 450, 550, 550}, {600, 600, 700, 700}, {800, 800, 900, 900}, {1100, 1100, 1200, 1200}};
    for (int p = 0; p < 5; p++)
        for (int c = 0; c < 4; c++)
        {
            setRecord(record::HEIGHT_PRESETS, presetVariableId(p, c), heightPresets[p][c]);
            setRecord(record::PRESSURE_PRESETS, presetVariableId(p, c), pressurePresets[p][c]);
        }
    // Display: rotation, units psi, all up/down = all corners, refresh rate 4, preset mode single
    setRecord(12, 6, 0);
    setRecord(12, 7, 0);
    setRecord(12, 8, 0);
    setRecord(12, 9, 0);
    setRecord(12, 10, 4);
    setRecord(12, 12, 1);
    const char *serial = "SIM000123456";
    for (int i = 0; i < 12; i++)
        setRecord(18, (uint8_t)(1 + i), (uint8_t)serial[i]);
    const char *mac = "A1B2";
    for (int i = 0; i < 4; i++)
        setRecord(18, (uint8_t)(17 + i), (uint8_t)mac[i]);
    uint32_t cal = options.uncalibrated ? 0 : 1;
    setRecord(5, 14, cal);
    setRecord(5, 15, cal);
    setRecord(7, 26, cal);
    setRecord(1, 9, cal);
    setRecord(11, 17, cal);
    setRecord(9, 1, pressureMode_ ? 1 : 0);
    // Operation / setup / compressor settings
    setRecord(9, 2, 1);
    setRecord(9, 3, 0);
    setRecord(9, 4, 200);
    setRecord(9, 5, 120);
    setRecord(9, 6, 1);
    setRecord(9, 7, 0);
    setRecord(3, 2, 1650);
    setRecord(3, 6, 0);
    setRecord(3, 3, 900000);
    setRecord(3, 4, 900000);

    if (options.calibrationRunning)
    {
        controlMode_ = mode::CAL_LIMITS;
        calMode_ = mode::CAL_LIMITS;
        modeStep_ = 3;
        calNextAt_ = 0xFFFFFFFF; // stuck until aborted
        controller_ = SOURCE_PCC;
    }
}

uint32_t Simulator::record(uint8_t r, uint8_t v) const
{
    auto it = records_.find((uint16_t)((r << 8) | v));
    return it == records_.end() ? 0 : it->second;
}

void Simulator::receive(const uint8_t *data, size_t len, uint32_t nowMs)
{
    now_ = nowMs;
    rx_.push(data, len);
}

void Simulator::emit(uint16_t p, const uint8_t *data, uint8_t len)
{
    if (options.silent || !toPhone_)
        return;
    Packet pk = encodeFrame(p, data, len, SOURCE_ECU);
    for (size_t i = 0; i < pk.len; i += BLE_CHUNK_SIZE)
    {
        size_t n = pk.len - i < BLE_CHUNK_SIZE ? pk.len - i : BLE_CHUNK_SIZE;
        toPhone_(&pk.bytes[i], n);
    }
}

// ---------------------------------------------------------------- calibration

void Simulator::startCalibration(uint8_t m)
{
    calMode_ = m;
    hasTarget_ = false;
    calWaitingForPulse_ = false;
    if (m == mode::CAL_HEIGHT_MANUAL || m == mode::CAL_PRESSURE_MANUAL)
    {
        modeStep_ = 1; // moving up
        calWaitingForPulse_ = true;
        calNextAt_ = 0;
    }
    else
    {
        modeStep_ = m == mode::CAL_HEIGHT || m == mode::CAL_ACCEL ? 0 : 1;
        calNextAt_ = now_ + 500;
    }
}

void Simulator::endCalibration(bool success)
{
    calNextAt_ = 0;
    calWaitingForPulse_ = false;
    if (!success)
        return;
    switch (calMode_)
    {
    case mode::CAL_ACCEL:
        setRecord(5, 14, 1);
        setRecord(5, 15, 1);
        break;
    case mode::CAL_PRESSURE:
        setRecord(7, 26, 1);
        break;
    case mode::CAL_LIMITS:
    case mode::CAL_HEIGHT_MANUAL:
        setRecord(1, 9, 1);
        break;
    case mode::CAL_HEIGHT:
        setRecord(11, 17, 1);
        break;
    default:
        break;
    }
}

void Simulator::stepCalibration()
{
    bool fail = options.failCalibration;
    switch (calMode_)
    {
    case mode::CAL_ACCEL: // 0,1,2 mount, 3 baseline, 4 success, 5 fault
        if (modeStep_ < 3)
            modeStep_++;
        else if (modeStep_ == 3)
        {
            modeStep_ = fail ? 5 : 4;
            endCalibration(!fail);
            return;
        }
        break;
    case mode::CAL_PRESSURE: // 1..9 fill/dump, 10 save, 11 success, 12 fault
        if (fail && modeStep_ == 5)
        {
            modeStep_ = 12;
            endCalibration(false);
            return;
        }
        if (modeStep_ < 10)
            modeStep_++;
        else
        {
            modeStep_ = 11;
            endCalibration(true);
            return;
        }
        break;
    case mode::CAL_LIMITS: // 1..10, 11 finished, 12..16 faults
        if (fail && modeStep_ == 6)
        {
            modeStep_ = 14; // wire error
            endCalibration(false);
            return;
        }
        if (modeStep_ < 10)
            modeStep_++;
        else
        {
            modeStep_ = 11;
            endCalibration(true);
            return;
        }
        break;
    case mode::CAL_HEIGHT: // 0..7 running, 8 success, 9 fault
        if (modeStep_ < 7)
            modeStep_++;
        else
        {
            modeStep_ = fail ? 9 : 8;
            endCalibration(!fail);
            return;
        }
        break;
    case mode::CAL_HEIGHT_MANUAL:
    case mode::CAL_PRESSURE_MANUAL: // 2 save upper -> 3 moving down; 4 save lower -> 5 done
        if (modeStep_ == 2)
        {
            modeStep_ = 3;
            calWaitingForPulse_ = true;
            calNextAt_ = 0;
            return;
        }
        if (modeStep_ == 4)
        {
            modeStep_ = 5;
            endCalibration(true);
            return;
        }
        return;
    default:
        return;
    }
    calNextAt_ = now_ + 400;
}

// ---------------------------------------------------------------- phone frames

void Simulator::handle(const Frame &f)
{
    const uint8_t *d = f.data;
    switch (f.pgn)
    {
    case pgn::CONNECT:
    {
        uint8_t r[8] = {(uint8_t)(options.rejectConnect ? 0 : 1)};
        emit(pgn::CONNECT_REPLY, r, 8);
        break;
    }
    case pgn::CONTROLLER_STATUS:
    {
        statusFrames++;
        memcpy(lastStatus, d, 5);
        if (d[1] == 0xFF && d[0] == 0xFF)
            break; // hands-off status while the ECU calibrates
        controller_ = SOURCE_PHONE;
        uint8_t m = d[1], sub = d[2], seq = d[3];
        compressorDisabled_ = (d[4] & 3) == 1;
        compressorForced_ = ((d[4] >> 2) & 3) == 1;
        bool newCommand = seq != sequence_;
        sequence_ = seq;

        if (isSimCalMode(m))
        {
            if (calMode_ != m)
            {
                calMode_ = 0;
                startCalibration(m);
            }
            else if (calWaitingForPulse_ && ((modeStep_ == 1 && sub == 2) || (modeStep_ == 3 && sub == 4)))
            {
                modeStep_ = sub; // save upper / save lower
                calWaitingForPulse_ = false;
                calNextAt_ = now_ + 600;
            }
            controlMode_ = m;
            modeParam_ = sub;
            break;
        }
        if (calMode_)
        {
            calMode_ = 0; // any non-calibration mode aborts
            modeStep_ = 0;
        }
        controlMode_ = m;
        modeParam_ = sub;
        if (newCommand && (m == mode::HEIGHT_PRESET || m == mode::PRESSURE_PRESET) && sub < 5)
        {
            uint8_t rec = m == mode::PRESSURE_PRESET ? record::PRESSURE_PRESETS : record::HEIGHT_PRESETS;
            for (int c = 0; c < 4; c++)
                target_[c] = (float)record(rec, presetVariableId(sub, c));
            hasTarget_ = true;
            pressureMode_ = m == mode::PRESSURE_PRESET;
        }
        if (m == mode::VALVES)
            hasTarget_ = false;
        break;
    }
    case pgn::MANUAL_CONTROL:
        manualFrames++;
        for (int c = 0; c < 4; c++)
            springs_[c] = (d[0] >> (c * 2)) & 3;
        direction_ = d[1];
        lastManualAt_ = now_;
        break;
    case pgn::EE_MEMORY:
        if (d[0] == action::READ)
        {
            uint8_t r[8] = {action::READ_OK, d[1], d[2]};
            le32(&r[3], record(d[1], d[2]));
            emit(pgn::EE_MEMORY_REPLY, r, 8);
        }
        else if (d[0] == action::WRITE)
        {
            writes++;
            // Only trust the low three bytes (byte 6 differs between encodings, see buildWriteRecord).
            setRecord(d[1], d[2], (uint32_t)d[3] | ((uint32_t)d[4] << 8) | ((uint32_t)d[5] << 16));
            uint8_t r[8] = {action::WRITE_OK, d[1], d[2], d[3], d[4], d[5], d[6], 0};
            emit(pgn::EE_MEMORY_REPLY, r, 8);
        }
        else if (d[0] == action::COMMIT_FLASH)
        {
            commits++;
            uint8_t r[8] = {action::COMMIT_OK};
            emit(pgn::EE_MEMORY_REPLY, r, 8);
        }
        break;
    case pgn::VARIABLE:
        if (d[0] == action::READ)
        {
            static const uint32_t versions[4] = {0x01030000, 0x02040100, 0x00000000, 0x01020300};
            uint8_t r[8] = {action::READ_OK, d[1]};
            le32(&r[2], d[1] < 4 ? versions[d[1]] : 0);
            emit(pgn::VARIABLE_REPLY, r, 8);
        }
        else if (d[0] == action::WRITE)
        {
            uint8_t r[8] = {action::WRITE_OK, d[1], d[2]};
            emit(pgn::VARIABLE_REPLY, r, 8);
        }
        break;
    case pgn::EE_SECTOR_READ:
    {
        uint8_t r[2 + 31 * 4] = {action::READ_OK, d[1]};
        for (int i = 0; i < 31; i++)
            le32(&r[2 + i * 4], record(d[1], (uint8_t)i));
        emit(pgn::EE_SECTOR_REPLY, r, sizeof(r));
        break;
    }
    default:
        break;
    }
}

// ---------------------------------------------------------------- time

void Simulator::tick(uint32_t nowMs)
{
    now_ = nowMs;

    if (calMode_ && calNextAt_ && calNextAt_ != 0xFFFFFFFF && (int32_t)(now_ - calNextAt_) >= 0)
        stepCalibration();

    if (now_ - lastPhysics_ >= 50)
    {
        lastPhysics_ = now_;
        bool manualActive = (controlMode_ == mode::VALVES || controlMode_ == mode::CAL_HEIGHT_MANUAL ||
                             controlMode_ == mode::CAL_PRESSURE_MANUAL) &&
                            now_ - lastManualAt_ < 1200;
        bool filling = false;
        for (int c = 0; c < 4; c++)
        {
            int dir = 0;
            if (manualActive && springs_[c])
                dir = direction::isUp(direction_) ? 1 : direction_ ? -1 : 0;
            else if (hasTarget_)
            {
                float err = pressureMode_ ? target_[c] - pressure_[c] : target_[c] - height_[c];
                dir = fabsf(err) < (pressureMode_ ? 6 : 3) ? 0 : (err > 0 ? 1 : -1);
            }
            float rate = (direction_ == direction::FULL_UP || direction_ == direction::FULL_DOWN) ? 1.6f : 1.0f;
            if (dir > 0 && tank_ > pressure_[c])
            {
                pressure_[c] += 9 * rate;
                tank_ -= 2;
                filling = true;
            }
            else if (dir < 0)
            {
                pressure_[c] -= 11 * rate;
            }
            pressure_[c] = clampf(pressure_[c], 0, 1500);
            float h = clampf(pressure_[c] - (c < 2 ? 100 : 200), 0, 1000);
            height_[c] += (h - height_[c]) * 0.25f;
        }
        if (hasTarget_ && !filling)
        {
            bool reached = true;
            for (int c = 0; c < 4; c++)
                if (fabsf(target_[c] - (pressureMode_ ? pressure_[c] : height_[c])) >= 8)
                    reached = false;
            if (reached)
                hasTarget_ = false;
        }
        if ((tank_ < 1200 || compressorForced_) && !compressorDisabled_)
            tank_ = tank_ + 3 > 1500 ? 1500 : tank_ + 3;
    }

    if (now_ - lastBroadcast_ >= 100)
    {
        lastBroadcast_ = now_;
        uint8_t st[8] = {(uint8_t)(1 | ((pressureMode_ ? 1 : 0) << 2)), controlMode_, modeStep_, controlMode_,
                         modeParam_, controller_, sequence_, 0};
        if (!calMode_)
            st[2] = 0;
        emit(pgn::ECU_STATUS, st, 8);

        uint8_t q[8];
        for (int c = 0; c < 4; c++)
            le16(&q[c * 2], (uint32_t)pressure_[c]);
        emit(pgn::SPRING_PRESSURE, q, 8);
        for (int c = 0; c < 4; c++)
            le16(&q[c * 2], (uint32_t)height_[c]);
        emit(pgn::SPRING_HEIGHT, q, 8);

        uint8_t a[8];
        le16(&a[0], (uint32_t)tank_);
        le16(&a[2], 500);
        le16(&a[4], 310);
        le16(&a[6], 0);
        emit(pgn::ANALOG_STATUS, a, 8);

        for (int c = 0; c < 4; c++)
            le16(&q[c * 2], (uint32_t)(hasTarget_ ? target_[c] : (pressureMode_ ? pressure_[c] : height_[c])));
        emit(pressureMode_ ? pgn::TARGET_PRESSURE : pgn::TARGET_HEIGHT, q, 8);

        bool compressorOn = (tank_ < 1200 || compressorForced_) && !compressorDisabled_;
        uint8_t io[8] = {0, 0, 0, (uint8_t)(compressorOn ? 1 : 0), 0, 0, 0, 0};
        emit(pgn::IO_STATUS, io, 8);

        uint8_t acc[8] = {0x10, 0, 0x20, 0, 0x00, 0x04, 0, 0};
        emit(pgn::ACCEL, acc, 8);
    }

    if (now_ - lastFaults_ >= 1000)
    {
        lastFaults_ = now_;
        uint8_t fl[8] = {0, 0, 0, (uint8_t)(tank_ < 900 ? 4 : 0), 0, 0, 0, 0};
        emit(pgn::ECU_FAULT, fl, 8);
    }
}

} // namespace mlink
