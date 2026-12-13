// Host tests for lib/mlink: pio test -e native
#include <unity.h>

#include <string.h>
#include <vector>

#include "mlink_calibration.h"
#include "mlink_gamepad.h"
#include "mlink_protocol.h"
#include "mlink_session.h"
#include "mlink_simulator.h"
#include "vectors.h"

using namespace mlink;

void setUp() {}
void tearDown() {}

static void assertPacket(const uint8_t *expected, size_t len, const Packet &p)
{
    TEST_ASSERT_EQUAL_UINT32(len, p.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, p.bytes, len);
}
#define ASSERT_VEC(vec, packet) assertPacket(vec, sizeof(vec), packet)

// ---------------------------------------------------------------- protocol

static void test_builders_match_reference()
{
    ControllerStatus s;
    s.status = 16;
    s.controlMode = 0;
    s.modeParam = 0;
    s.commandSeq = 0;
    ASSERT_VEC(VEC_STATUS_CONNECTED, buildControllerStatus(s));

    s.controlMode = 5;
    s.modeParam = 1;
    s.commandSeq = 7;
    s.compressorDisabled = 1;
    s.compressorForceOn = 2;
    ASSERT_VEC(VEC_STATUS_MANUAL, buildControllerStatus(s));

    ControllerStatus cal;
    cal.status = 16;
    cal.controlMode = mode::CAL_BUSY;
    ASSERT_VEC(VEC_STATUS_CAL_IN_PROGRESS, buildControllerStatus(cal));

    const uint8_t frontUp[4] = {1, 1, 0, 0};
    ASSERT_VEC(VEC_MANUAL_FRONT_UP, buildManualControl(frontUp, direction::UP));
    const uint8_t rr[4] = {0, 0, 0, 1};
    ASSERT_VEC(VEC_MANUAL_RR_FULL_DOWN, buildManualControl(rr, direction::FULL_DOWN));

    ASSERT_VEC(VEC_CONNECT, buildConnect((const uint8_t *)"ab12cd34"));
    ASSERT_VEC(VEC_GET_VARIABLE_3, buildGetVariable(3));
    ASSERT_VEC(VEC_SET_VARIABLE_144, buildSetVariable(144, 1));
    ASSERT_VEC(VEC_GET_RECORD_18_1, buildGetRecord(18, 1));
    ASSERT_VEC(VEC_WRITE_RECORD_8_6_550, buildWriteRecord(8, 6, 550));
    ASSERT_VEC(VEC_WRITE_RECORD_3_4_1800000, buildWriteRecord(3, 4, 1800000));
    ASSERT_VEC(VEC_COMMIT_FLASH, buildCommitFlash());
    ASSERT_VEC(VEC_GET_SECTOR_6, buildGetSector(6));
}

static void test_parser_matches_reference_on_noisy_stream()
{
    std::vector<Frame> got;
    FrameParser parser([&](const Frame &f) { got.push_back(f); });
    // Feed in BLE-sized irregular chunks.
    size_t i = 0, k = 0;
    while (i < sizeof(STREAM))
    {
        size_t n = 1 + (k++ * 7) % 20;
        if (i + n > sizeof(STREAM))
            n = sizeof(STREAM) - i;
        parser.push(&STREAM[i], n);
        i += n;
    }
    TEST_ASSERT_EQUAL_UINT32(STREAM_FRAMES, got.size());
    size_t off = 0;
    for (size_t f = 0; f < got.size(); f++)
    {
        TEST_ASSERT_EQUAL_UINT16(STREAM_PGNS[f], got[f].pgn);
        TEST_ASSERT_EQUAL_UINT8(STREAM_LENS[f], got[f].len);
        if (got[f].len)
            TEST_ASSERT_EQUAL_HEX8_ARRAY(&STREAM_DATA[off], got[f].data, got[f].len);
        off += got[f].len;
    }
    TEST_ASSERT_TRUE(parser.errors > 0); // the stream contains corrupted frames
}

static void test_parser_ignores_phone_frames()
{
    int n = 0;
    FrameParser parser([&](const Frame &) { n++; });
    uint8_t d[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    Packet p = encodeFrame(pgn::ECU_STATUS, d, 8, SOURCE_PHONE);
    parser.push(p.bytes, p.len);
    TEST_ASSERT_EQUAL_INT(0, n);
}

static void test_decoders()
{
    Frame f;
    f.pgn = pgn::EE_SECTOR_REPLY;
    f.len = 126;
    f.data[0] = action::READ_OK;
    f.data[1] = 6;
    for (int i = 0; i < 31; i++)
    {
        uint32_t v = (uint32_t)i * 1000;
        memcpy(&f.data[2 + i * 4], &v, 4); // little-endian host
    }
    SectorReply r = decodeSectorReply(f);
    TEST_ASSERT_EQUAL_UINT8(6, r.recordId);
    TEST_ASSERT_EQUAL_UINT8(31, r.count);
    TEST_ASSERT_EQUAL_UINT32(20000, r.values[20]);

    char buf[16];
    formatVersion(0x01030700, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("1.3.7", buf);

    TEST_ASSERT_EQUAL_INT(0, dutyPresetFromValues(1200000, 600000));
    TEST_ASSERT_EQUAL_INT(1, dutyPresetFromValues(900000, 900000));
    TEST_ASSERT_EQUAL_INT(4, dutyPresetFromValues(0, 1800000));
}

// ---------------------------------------------------------------- session + simulator harness

struct Harness
{
    uint32_t now = 1000;
    std::vector<uint8_t> toEcu, toPhone;
    std::vector<std::vector<uint8_t>> phoneChunks;
    Simulator sim;
    Session session;
    CalibrationWizard wizard;

    explicit Harness(SimulatorOptions opt = SimulatorOptions())
        : sim([this](const uint8_t *d, size_t n) { toPhone.insert(toPhone.end(), d, d + n); }, opt),
          session([this](const uint8_t *d, size_t n) {
              TEST_ASSERT_TRUE(n <= BLE_CHUNK_SIZE);
              toEcu.insert(toEcu.end(), d, d + n);
              phoneChunks.emplace_back(d, d + n);
          }),
          wizard(session)
    {
    }

    void connect()
    {
        session.begin((const uint8_t *)"ab12cd34", now);
    }

    /** Advance simulated time in 10 ms steps, shuttling bytes both ways. */
    void run(uint32_t ms)
    {
        for (uint32_t t = 0; t < ms; t += 10)
        {
            now += 10;
            if (!toEcu.empty())
            {
                std::vector<uint8_t> b;
                b.swap(toEcu);
                sim.receive(b.data(), b.size(), now);
            }
            sim.tick(now);
            if (!toPhone.empty())
            {
                std::vector<uint8_t> b;
                b.swap(toPhone);
                session.onBytes(b.data(), b.size(), now);
            }
            session.tick(now);
            wizard.tick(now);
        }
    }

    /** Run until pred() or timeout. */
    template <typename P>
    bool until(P pred, uint32_t timeoutMs)
    {
        for (uint32_t t = 0; t < timeoutMs; t += 10)
        {
            if (pred())
                return true;
            run(10);
        }
        return pred();
    }

    bool connectAndSync()
    {
        connect();
        return until([this] { return session.state().phase == LinkPhase::Running && session.pendingRequests() == 0 &&
                                     session.state().identityValid; },
                     15000);
    }
};

static void test_connect_take_control_and_sync()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    const State &s = h.session.state();
    TEST_ASSERT_TRUE(s.haveControl);
    TEST_ASSERT_EQUAL_UINT8(SOURCE_PHONE, h.sim.controller());
    TEST_ASSERT_TRUE(s.pressureValid);
    TEST_ASSERT_TRUE(s.heightPresets.valid && s.pressurePresets.valid);
    TEST_ASSERT_EQUAL_UINT16(350, s.heightPresets.v[1][0]);
    TEST_ASSERT_EQUAL_UINT16(1200, s.pressurePresets.v[4][3]);
    TEST_ASSERT_TRUE(s.display.valid);
    TEST_ASSERT_EQUAL_UINT8(1, s.display.presetMode);
    TEST_ASSERT_EQUAL_STRING("1.3.0", s.ecuApiVersion);
    TEST_ASSERT_EQUAL_STRING("1.2.3", s.displayVersion);
    TEST_ASSERT_FALSE(s.versionMismatch);
    TEST_ASSERT_EQUAL_STRING("SIM000123456", s.serial);
    TEST_ASSERT_EQUAL_STRING("A1B2", s.macSuffix);
    TEST_ASSERT_TRUE(s.calibration.valid);
    TEST_ASSERT_FALSE(s.calibration.needsCalibration());
    TEST_ASSERT_EQUAL_UINT32(0, s.requestFailures);
}

static void test_rejected_and_no_reply()
{
    SimulatorOptions rej;
    rej.rejectConnect = true;
    Harness a(rej);
    a.connect();
    TEST_ASSERT_TRUE(a.until([&] { return a.session.state().phase == LinkPhase::Rejected; }, 3000));

    SimulatorOptions silent;
    silent.silent = true;
    Harness b(silent);
    b.connect();
    TEST_ASSERT_TRUE(b.until([&] { return b.session.state().phase == LinkPhase::NoReply; }, 3000));
    // 3 attempts x 550 ms
    TEST_ASSERT_TRUE(b.session.rxTimedOut(b.now + RX_TIMEOUT_MS));
}

static void test_keepalive_cadence()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    uint32_t before = h.sim.statusFrames;
    h.run(2000);
    uint32_t sent = h.sim.statusFrames - before;
    // The session ticks every 250 ms and after every IO_STATUS (100 ms in the simulator), alternating
    // status/control, so roughly 5-10 status frames per second.
    TEST_ASSERT_TRUE(sent >= 8 && sent <= 25);
}

static void test_manual_hold_and_release()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    uint16_t before = h.sim.pressure(LF);
    TEST_ASSERT_TRUE(h.session.manual(CORNER_MASK_FRONT, direction::UP));
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(mode::VALVES, h.sim.controlMode());
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[RF]);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[LR]);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.sim.direction());
    // Conflicting direction refused while up is held.
    TEST_ASSERT_FALSE(h.session.manual(1 << RR, direction::DOWN));

    uint32_t manualBefore = h.sim.manualFrames;
    h.run(1500);
    TEST_ASSERT_TRUE(h.sim.manualFrames - manualBefore >= 3); // keep-alive repeats it
    TEST_ASSERT_TRUE(h.sim.pressure(LF) > before + 100);

    h.session.manualRelease(CORNER_MASK_FRONT);
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.direction());
    uint16_t held = h.sim.pressure(LF);
    h.run(1000);
    TEST_ASSERT_UINT16_WITHIN(5, held, h.sim.pressure(LF));
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.lastStatus[2]); // modeParam back to 0
}

static void test_preset_recall_and_save()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    TEST_ASSERT_TRUE(h.session.recallPreset(1));
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(mode::HEIGHT_PRESET, h.sim.lastStatus[1]);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.lastStatus[2]);
    TEST_ASSERT_TRUE(h.until([&] { return h.sim.height(LF) < 380 && h.sim.height(LF) > 320; }, 15000));

    bool done = false, ok = false;
    const uint16_t values[4] = {420, 430, 440, 450};
    h.session.savePreset(2, values, false, [&](bool r) {
        done = true;
        ok = r;
    });
    TEST_ASSERT_TRUE(h.until([&] { return done; }, 10000));
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_UINT32(1, h.sim.commits);
    TEST_ASSERT_EQUAL_UINT32(440, h.sim.record(6, presetVariableId(2, 2)));
    TEST_ASSERT_EQUAL_UINT16(450, h.session.state().heightPresets.v[2][3]);
}

static void test_settings_read_and_write_with_markers()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    const SettingId ids[] = {SET_MIN_DRIVE_HEIGHT, SET_MAX_TANK, SET_EQUALIZE, SET_MIN_BATTERY};
    bool done = false;
    h.session.readSettings(ids, 4, [&](bool ok) { done = ok; });
    TEST_ASSERT_TRUE(h.until([&] { return done; }, 5000));
    TEST_ASSERT_EQUAL_INT32(200, h.session.state().settings[SET_MIN_DRIVE_HEIGHT]);
    TEST_ASSERT_EQUAL_INT32(1650, h.session.state().settings[SET_MAX_TANK]);

    done = false;
    h.session.writeSetting(SET_MIN_DRIVE_HEIGHT, 300, [&](bool ok) { done = ok; });
    TEST_ASSERT_TRUE(h.until([&] { return done; }, 5000));
    TEST_ASSERT_EQUAL_UINT32(300, h.sim.record(9, 4));
    TEST_ASSERT_EQUAL_UINT32(1, h.sim.record(18, 13)); // marker write
    TEST_ASSERT_EQUAL_INT32(300, h.session.state().settings[SET_MIN_DRIVE_HEIGHT]);

    done = false;
    h.session.writeDutyCycle(3, [&](bool ok) { done = ok; });
    TEST_ASSERT_TRUE(h.until([&] { return done; }, 5000));
    TEST_ASSERT_EQUAL_UINT32(420000, h.sim.record(3, 3));
    TEST_ASSERT_EQUAL_UINT32(1380000, h.sim.record(3, 4));
    TEST_ASSERT_EQUAL_UINT32(1, h.sim.record(18, 15));
}

static void test_compressor_override_bits()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    h.session.setCompressorForceOn(1);
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0x04, h.sim.lastStatus[4]);
    h.session.setCompressorForceOn(0);
    h.session.setCompressorDisabled(true);
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0x01, h.sim.lastStatus[4]);
}

static void test_link_loss_fails_pending_requests()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    bool called = false, result = true;
    h.session.getRecord(9, 4, [&](bool ok, uint32_t) {
        called = true;
        result = ok;
    });
    h.session.end();
    TEST_ASSERT_TRUE(called);
    TEST_ASSERT_FALSE(result);
    TEST_ASSERT_EQUAL(LinkPhase::Idle, h.session.state().phase);
}

// ---------------------------------------------------------------- calibration

static CalibrationAnswers answers(bool autoPressure, bool heightSensors, bool autoHeight)
{
    CalibrationAnswers a;
    a.twoCompressors = true;
    a.autoPressure = autoPressure;
    a.heightSensors = heightSensors;
    a.autoHeight = autoHeight;
    return a;
}

/** Drive the wizard, pressing Continue whenever offered. Returns the steps visited. */
static std::vector<CalStep> runWizard(Harness &h, uint32_t timeoutMs)
{
    std::vector<CalStep> visited;
    for (uint32_t t = 0; t < timeoutMs; t += 10)
    {
        const CalibrationView &v = h.wizard.view();
        if (v.step != CalStep::None && (visited.empty() || visited.back() != v.step))
            visited.push_back(v.step);
        if (v.finished || v.fault || v.error)
            break;
        if (v.canContinue)
            h.wizard.continueStep();
        h.run(10);
    }
    return visited;
}

static void test_calibration_auto_full_flow()
{
    SimulatorOptions o;
    o.uncalibrated = true;
    Harness h(o);
    TEST_ASSERT_TRUE(h.connectAndSync());
    TEST_ASSERT_TRUE(h.session.state().calibration.needsCalibration());

    h.wizard.begin(answers(true, true, true), h.now);
    TEST_ASSERT_EQUAL_UINT8(4, h.wizard.view().stepCount);
    auto steps = runWizard(h, 60000);
    TEST_ASSERT_TRUE(h.wizard.view().finished);
    std::vector<CalStep> expected = {CalStep::SavingAnswers, CalStep::Accelerometer, CalStep::Pressure,
                                     CalStep::AutoLimits,    CalStep::Height,        CalStep::Done};
    TEST_ASSERT_EQUAL_UINT32(expected.size(), steps.size());
    for (size_t i = 0; i < expected.size(); i++)
        TEST_ASSERT_EQUAL_UINT8((uint8_t)expected[i], (uint8_t)steps[i]);
    TEST_ASSERT_EQUAL_UINT32(0, h.sim.record(9, 1)); // height sensors -> pressureOnly 0
    TEST_ASSERT_EQUAL_UINT32(1, h.sim.record(3, 6)); // two compressors
    // ECU back in manual control, and the re-read calibration flags are good.
    TEST_ASSERT_TRUE(h.until([&] { return h.session.state().calibration.valid && !h.session.state().calibration.needsCalibration(); }, 5000));
    TEST_ASSERT_EQUAL_UINT8(mode::VALVES, h.sim.lastStatus[1]);
}

static void test_calibration_manual_pressure_and_height()
{
    SimulatorOptions o;
    o.uncalibrated = true;
    Harness h(o);
    TEST_ASSERT_TRUE(h.connectAndSync());
    h.wizard.begin(answers(false, true, false), h.now);
    TEST_ASSERT_EQUAL_UINT8(5, h.wizard.view().stepCount);
    auto steps = runWizard(h, 90000);
    TEST_ASSERT_TRUE(h.wizard.view().finished);
    std::vector<CalStep> expected = {CalStep::SavingAnswers, CalStep::Accelerometer, CalStep::ManualPressure, CalStep::Pressure,
                                     CalStep::ManualLimits,  CalStep::Height,        CalStep::Done};
    TEST_ASSERT_EQUAL_UINT32(expected.size(), steps.size());
    for (size_t i = 0; i < expected.size(); i++)
        TEST_ASSERT_EQUAL_UINT8((uint8_t)expected[i], (uint8_t)steps[i]);
}

static void test_calibration_pressure_only()
{
    SimulatorOptions o;
    o.uncalibrated = true;
    Harness h(o);
    TEST_ASSERT_TRUE(h.connectAndSync());
    h.wizard.begin(answers(true, false, true), h.now);
    TEST_ASSERT_EQUAL_UINT8(2, h.wizard.view().stepCount);
    runWizard(h, 60000);
    TEST_ASSERT_TRUE(h.wizard.view().finished);
    TEST_ASSERT_EQUAL_UINT32(1, h.sim.record(9, 1));
}

static void test_calibration_fault_retry_and_cancel()
{
    SimulatorOptions o;
    o.failCalibration = true;
    Harness h(o);
    TEST_ASSERT_TRUE(h.connectAndSync());
    h.wizard.begin(answers(true, true, true), h.now);
    runWizard(h, 30000);
    TEST_ASSERT_TRUE(h.wizard.view().fault);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)CalStep::Accelerometer, (uint8_t)h.wizard.view().step);
    h.run(100);
    TEST_ASSERT_EQUAL_UINT8(mode::VALVES, h.sim.lastStatus[1]); // fault -> stop sent

    h.sim.options.failCalibration = false;
    h.wizard.retry(h.now);
    runWizard(h, 60000);
    TEST_ASSERT_TRUE(h.wizard.view().finished);

    // Cancel mid-step returns the ECU to manual control.
    h.wizard.close();
    h.wizard.begin(answers(true, true, true), h.now);
    TEST_ASSERT_TRUE(h.until([&] { return h.wizard.view().step == CalStep::Accelerometer; }, 5000));
    h.run(300);
    TEST_ASSERT_EQUAL_UINT8(mode::CAL_ACCEL, h.sim.controlMode());
    h.wizard.cancel();
    h.run(100);
    TEST_ASSERT_FALSE(h.wizard.active());
    TEST_ASSERT_EQUAL_UINT8(mode::VALVES, h.sim.controlMode());
}

static void test_calibration_running_on_connect_take_control()
{
    SimulatorOptions o;
    o.calibrationRunning = true;
    Harness h(o);
    h.connect();
    TEST_ASSERT_TRUE(h.until([&] { return h.session.state().calibrationInProgress; }, 3000));
    h.run(500);
    TEST_ASSERT_EQUAL_HEX8(0xFF, h.sim.lastStatus[1]); // hands-off status
    TEST_ASSERT_EQUAL(LinkPhase::Sync, h.session.state().phase);
    TEST_ASSERT_EQUAL_UINT8(mode::CAL_LIMITS, h.sim.controlMode());

    h.session.takeControlFromCalibration();
    TEST_ASSERT_TRUE(h.until([&] { return h.session.state().phase == LinkPhase::Running; }, 3000));
    TEST_ASSERT_TRUE(h.until([&] { return h.sim.controlMode() == mode::VALVES; }, 3000));
    TEST_ASSERT_FALSE(h.session.state().calibrationInProgress);
}


// ---------------------------------------------------------------- gamepad mapping (OAS-Man parity)

static GamepadState stickState(int16_t lx, int16_t ly, int16_t rx, int16_t ry)
{
    GamepadState g;
    g.lx = lx;
    g.ly = ly;
    g.rx = rx;
    g.ry = ry;
    return g;
}

static void test_gamepad_sticks_match_oasman()
{
    const uint8_t LFm = 1 << LF, RFm = 1 << RF, LRm = 1 << LR, RRm = 1 << RR;
    struct Case
    {
        int16_t lx, ly, rx, ry;
        uint8_t up, down;
    } cases[] = {
        {-500, 0, 0, 0, LFm | LRm, 0}, // left stick left: driver side up
        {500, 0, 0, 0, 0, LFm | LRm},  // left stick right: driver side down
        {0, -500, 0, 0, LFm | RFm, 0}, // left stick up: front up
        {0, 500, 0, 0, 0, LFm | RFm},  // left stick down: front down
        {0, 0, -500, 0, 0, RFm | RRm}, // right stick left: passenger side down
        {0, 0, 500, 0, RFm | RRm, 0},  // right stick right: passenger side up
        {0, 0, 0, -500, LRm | RRm, 0}, // right stick up: rear up
        {0, 0, 0, 500, 0, LRm | RRm},  // right stick down: rear down
        {399, -399, 399, 399, 0, 0},   // inside the 400 dead zone
    };
    for (const Case &c : cases)
    {
        GamepadMapper m;
        MapperOutput o = m.update(stickState(c.lx, c.ly, c.rx, c.ry));
        TEST_ASSERT_EQUAL_HEX8(c.up, o.upMask);
        TEST_ASSERT_EQUAL_HEX8(c.down, o.downMask);
    }
}

static void test_gamepad_b_single_stick_and_arming()
{
    GamepadMapper m;
    GamepadState g = stickState(0, -500, 0, 0); // left stick up
    g.buttons = pad::BUTTON_B;                   // ...acts as the right stick: rear up
    MapperOutput o = m.update(g);
    TEST_ASSERT_EQUAL_HEX8((1 << LR) | (1 << RR), o.upMask);

    g = stickState(0, -500, 0, 0);
    g.buttons = pad::BUTTON_L1 | pad::BUTTON_R1;
    o = m.update(g);
    TEST_ASSERT_TRUE(o.armToggled);
    TEST_ASSERT_FALSE(m.armed());
    TEST_ASSERT_EQUAL_HEX8(0, o.upMask); // disarmed: no valves
    o = m.update(g);                     // still held: no second toggle
    TEST_ASSERT_FALSE(o.armToggled);
    g.buttons = 0;
    m.update(g);
    g.buttons = pad::BUTTON_L1 | pad::BUTTON_R1;
    o = m.update(g);
    TEST_ASSERT_TRUE(m.armed());

    GamepadState sys;
    sys.misc = pad::MISC_SYSTEM;
    TEST_ASSERT_TRUE(m.update(sys).disconnect);
}

static void test_gamepad_presets_edge_triggered()
{
    GamepadMapper m;
    GamepadState g;
    g.dpad = pad::DPAD_UP;
    TEST_ASSERT_EQUAL_INT8(-1, m.update(g).preset); // no R2: plain D-pad does nothing
    g.throttle = 900;
    TEST_ASSERT_EQUAL_INT8(2, m.update(g).preset);  // R2 + up = preset 3
    TEST_ASSERT_EQUAL_INT8(-1, m.update(g).preset); // held: fires once
    g.dpad = 0;
    m.update(g);
    g.dpad = pad::DPAD_DOWN;
    TEST_ASSERT_EQUAL_INT8(0, m.update(g).preset);
    g.dpad = 0;
    g.buttons = pad::BUTTON_Y;
    TEST_ASSERT_EQUAL_INT8(4, m.update(g).preset);
}

static void test_arbiter_merges_sources_and_conflicts()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    ManualArbiter arb(h.session);
    const int TOUCH = ManualArbiter::SOURCE_TOUCH, PAD = ManualArbiter::SOURCE_GAMEPAD0;

    arb.set(PAD, (1 << LF) | (1 << RF), 0);
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.sim.direction());

    // Touch asks to lower the rear while the pad raises the front: refused (waits).
    TEST_ASSERT_TRUE(arb.conflicts(false));
    arb.set(TOUCH, 0, (1 << LR) | (1 << RR));
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[LR]);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.sim.direction());

    // Pad releases: the waiting touch request takes over.
    arb.clear(PAD);
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[LR]);
    TEST_ASSERT_EQUAL_UINT8(direction::DOWN, h.sim.direction());

    // Two sources raising different corners combine; releasing one keeps the other.
    arb.clearAll();
    arb.apply();
    arb.set(TOUCH, 1 << LF, 0);
    arb.set(PAD, 1 << RR, 0);
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[RR]);
    arb.clear(TOUCH);
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[LF]);
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[RR]);

    // Drive lock closes everything and ignores requests.
    arb.setLocked(true);
    arb.apply();
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.springs()[RR]);
    TEST_ASSERT_EQUAL_UINT8(0, h.sim.direction());
}

static void test_arbiter_hold_turns_full()
{
    Harness h;
    TEST_ASSERT_TRUE(h.connectAndSync());
    ManualArbiter arb(h.session);
    const uint32_t HOLD = ManualArbiter::HOLD_FULL_MS;
    uint32_t t = 1000;

    // Tap: released before the hold time, stays UP.
    arb.set(0, 1 << LF, 0);
    arb.apply(t);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.session.state().direction);
    arb.apply(t + HOLD - 1);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.session.state().direction);
    arb.clear(0);
    arb.apply(t + HOLD - 1);
    TEST_ASSERT_EQUAL_UINT8(0, h.session.state().springs);

    // Hold: FULL_UP once held long enough, and on the wire too.
    t += 1000;
    arb.set(0, 1 << LF, 0);
    arb.apply(t);
    TEST_ASSERT_EQUAL_UINT8(direction::UP, h.session.state().direction);
    arb.apply(t + HOLD);
    h.run(30);
    TEST_ASSERT_EQUAL_UINT8(direction::FULL_UP, h.session.state().direction);
    TEST_ASSERT_EQUAL_UINT8(direction::FULL_UP, h.sim.direction());
    TEST_ASSERT_EQUAL_UINT8(1, h.sim.springs()[LF]);

    // Flip to lowering: the hold starts again.
    t += 1000;
    arb.clearAll();
    arb.set(0, 0, 1 << RR);
    arb.apply(t);
    TEST_ASSERT_EQUAL_UINT8(direction::DOWN, h.session.state().direction);
    arb.apply(t + HOLD);
    TEST_ASSERT_EQUAL_UINT8(direction::FULL_DOWN, h.session.state().direction);
    arb.clearAll();
    arb.apply(t + HOLD);
    TEST_ASSERT_EQUAL_UINT8(0, h.session.state().springs);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_builders_match_reference);
    RUN_TEST(test_parser_matches_reference_on_noisy_stream);
    RUN_TEST(test_parser_ignores_phone_frames);
    RUN_TEST(test_decoders);
    RUN_TEST(test_connect_take_control_and_sync);
    RUN_TEST(test_rejected_and_no_reply);
    RUN_TEST(test_keepalive_cadence);
    RUN_TEST(test_manual_hold_and_release);
    RUN_TEST(test_preset_recall_and_save);
    RUN_TEST(test_settings_read_and_write_with_markers);
    RUN_TEST(test_compressor_override_bits);
    RUN_TEST(test_link_loss_fails_pending_requests);
    RUN_TEST(test_calibration_auto_full_flow);
    RUN_TEST(test_calibration_manual_pressure_and_height);
    RUN_TEST(test_calibration_pressure_only);
    RUN_TEST(test_calibration_fault_retry_and_cancel);
    RUN_TEST(test_calibration_running_on_connect_take_control);
    RUN_TEST(test_gamepad_sticks_match_oasman);
    RUN_TEST(test_gamepad_b_single_stick_and_arming);
    RUN_TEST(test_gamepad_presets_edge_triggered);
    RUN_TEST(test_arbiter_merges_sources_and_conflicts);
    RUN_TEST(test_arbiter_hold_turns_full);
    return UNITY_END();
}
