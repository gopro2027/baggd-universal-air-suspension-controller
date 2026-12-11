// Host tests for lib/down (DOWN manifold module): pio test -e native
#include <unity.h>

#include <stdio.h>
#include <string.h>
#include <vector>

#include "down_protocol.h"
#include "down_session.h"
#include "down_simulator.h"
#include "mlink_gamepad.h"
#include "vectors.h"

using namespace down;
using mlink::LinkPhase;
namespace dir = mlink::direction;

void setUp() {}
void tearDown() {}

static void assertFrame(const char *hex, const Frame &f)
{
    uint8_t want[MAX_FRAME];
    size_t n = strlen(hex) / 2;
    for (size_t i = 0; i < n; i++)
    {
        unsigned v;
        sscanf(hex + 2 * i, "%2x", &v);
        want[i] = (uint8_t)v;
    }
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(n, f.len, hex);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, f.b, n, hex);
}

// ---------------------------------------------------------------- protocol

static void test_builders_match_known_frames()
{
    assertFrame("020a0a16", buildJog(Target::LF, true));
    assertFrame("020b0b18", buildJog(Target::LF, false));
    assertFrame("02101022", buildJog(Target::LR, true));
    assertFrame("02111124", buildJog(Target::LR, false));
    assertFrame("02080812", buildJog(Target::RF, true));
    assertFrame("02090914", buildJog(Target::RF, false));
    assertFrame("020e0e1e", buildJog(Target::RR, true));
    assertFrame("020f0f20", buildJog(Target::RR, false));
    assertFrame("0206060e", buildJog(Target::Front, true));
    assertFrame("02070710", buildJog(Target::Front, false));
    assertFrame("020c0c1a", buildJog(Target::Rear, true));
    assertFrame("020d0d1c", buildJog(Target::Rear, false));
    assertFrame("02d1d1a4", buildReadGear(1));
    assertFrame("02d2d2a6", buildReadGear(2));
    assertFrame("02d3d3a8", buildReadGear(3));
    assertFrame("02d4d4aa", buildReadGear(4));
    assertFrame("02d5d5ac", buildReadGear(5));
    assertFrame("0218011b", buildApplyGear(1));
    assertFrame("0218021c", buildApplyGear(2));
    assertFrame("0218031d", buildApplyGear(3));
    assertFrame("0218041e", buildApplyGear(4));
    assertFrame("0218051f", buildApplyGear(5));
    assertFrame("02d6d6ae", buildReadPin());
    assertFrame("025d5dbc", buildReadSettings());
    assertFrame("02000507", buildNormalState());
    assertFrame("02131328", buildLieDown());
    assertFrame("85060c220c22e7", buildSetPin(12, 34));
    assertFrame("850612340c22e7", buildLogin(12, 34));
}

static void test_save_gear_and_settings_write()
{
    Frame f = buildSaveGear(3, 40, 41, 42, 43);
    TEST_ASSERT_EQUAL_UINT8(7, f.len);
    TEST_ASSERT_EQUAL_HEX8(0x85, f.b[0]);
    TEST_ASSERT_EQUAL_HEX8((0x85 + 3 + 40 + 41 + 42 + 43) & 0xFF, f.b[6]);
    GearRecord g = decodeGear(f);
    TEST_ASSERT_EQUAL_UINT8(3, g.gear);
    TEST_ASSERT_EQUAL_UINT8(40, g.lf);
    TEST_ASSERT_EQUAL_UINT8(41, g.lr);
    TEST_ASSERT_EQUAL_UINT8(42, g.rr);
    TEST_ASSERT_EQUAL_UINT8(43, g.rf);

    // The checksum wraps to 8 bits.
    const uint8_t d[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    Frame w = buildSettingsWrite(d);
    TEST_ASSERT_EQUAL_UINT8(6, w.len);
    TEST_ASSERT_EQUAL_HEX8(0x04, w.b[0]);
    TEST_ASSERT_EQUAL_HEX8((0x04 + 4 * 0xFF) & 0xFF, w.b[5]);
}

static void test_settings_fields()
{
    Settings s;
    memcpy(s.d, "\x04\x7A\x00\x04", 4);
    TEST_ASSERT_TRUE(s.ignitionEnabled());
    TEST_ASSERT_EQUAL_UINT8(2, s.ignitionGear());
    for (uint8_t g = 1; g <= 5; g++)
        TEST_ASSERT_TRUE(s.gearEnabled(g));
    TEST_ASSERT_FALSE(s.dropOnIgnitionOff());

    s.setGearEnabled(3, false);
    TEST_ASSERT_EQUAL_HEX8(0x08, s.d[2]);
    TEST_ASSERT_FALSE(s.gearEnabled(3));
    s.setDropOnIgnitionOff(true);
    TEST_ASSERT_EQUAL_HEX8(0x00, s.d[3]);
    s.setIgnition(false, 4);
    TEST_ASSERT_EQUAL_HEX8(0x09, s.d[0]);
    TEST_ASSERT_EQUAL_HEX8(0x7A, s.d[1]); // unknown byte untouched
}

static void test_parser_noisy_stream()
{
    std::vector<uint8_t> stream;
    auto add = [&](const Frame &f) { stream.insert(stream.end(), f.b, f.b + f.len); };
    const uint8_t tele[] = {0x06, 2, 150, 80, 75, 76, 81};
    Frame t;
    memcpy(t.b, tele, 7);
    t.b[7] = checksum(tele, 7);
    t.len = 8;

    stream.push_back(0x55); // junk
    add(t);
    add(buildSaveGear(1, 1, 2, 3, 4));
    Frame bad = t;
    bad.b[7] ^= 0xFF; // bad checksum
    add(bad);
    add(t);
    stream.push_back(0x06); // truncated tail

    FrameParser p;
    std::vector<Frame> got;
    // feed in odd-sized pieces to exercise reassembly
    for (size_t i = 0; i < stream.size(); i += 3)
    {
        size_t n = stream.size() - i < 3 ? stream.size() - i : 3;
        p.push(&stream[i], n);
        Frame f;
        while (p.next(f))
            got.push_back(f);
    }
    TEST_ASSERT_EQUAL_UINT32(3, got.size());
    TEST_ASSERT_EQUAL_HEX8(0x06, got[0].b[0]);
    TEST_ASSERT_EQUAL_HEX8(0x85, got[1].b[0]);
    TEST_ASSERT_EQUAL_HEX8(0x06, got[2].b[0]);
    TEST_ASSERT_TRUE(p.errors() > 0);
    Telemetry d = decodeTelemetry(got[2]);
    TEST_ASSERT_EQUAL_UINT8(2, d.gear);
    TEST_ASSERT_EQUAL_UINT8(150, d.tank);
    TEST_ASSERT_EQUAL_UINT8(80, d.lf);
    TEST_ASSERT_EQUAL_UINT8(81, d.rf);
}

// ---------------------------------------------------------------- TypeScript vectors

#define ASSERT_DVEC(vec, frame)                                                                    \
    do                                                                                             \
    {                                                                                              \
        Frame f_ = (frame);                                                                        \
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(sizeof(vec), f_.len, #vec);                               \
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(vec, f_.b, sizeof(vec), #vec);                        \
    } while (0)

// vectors.h is generated by tools/gen_vectors.ts from packages/baggd-ble: both ports must build
// the same bytes and split the same stream into the same frames.
static void test_vectors_from_typescript()
{
    ASSERT_DVEC(DVEC_JOG_LF_UP, buildJog(Target::LF, true));
    ASSERT_DVEC(DVEC_JOG_LF_DOWN, buildJog(Target::LF, false));
    ASSERT_DVEC(DVEC_JOG_RF_UP, buildJog(Target::RF, true));
    ASSERT_DVEC(DVEC_JOG_RF_DOWN, buildJog(Target::RF, false));
    ASSERT_DVEC(DVEC_JOG_LR_UP, buildJog(Target::LR, true));
    ASSERT_DVEC(DVEC_JOG_LR_DOWN, buildJog(Target::LR, false));
    ASSERT_DVEC(DVEC_JOG_RR_UP, buildJog(Target::RR, true));
    ASSERT_DVEC(DVEC_JOG_RR_DOWN, buildJog(Target::RR, false));
    ASSERT_DVEC(DVEC_JOG_FRONT_UP, buildJog(Target::Front, true));
    ASSERT_DVEC(DVEC_JOG_FRONT_DOWN, buildJog(Target::Front, false));
    ASSERT_DVEC(DVEC_JOG_REAR_UP, buildJog(Target::Rear, true));
    ASSERT_DVEC(DVEC_JOG_REAR_DOWN, buildJog(Target::Rear, false));
    ASSERT_DVEC(DVEC_READ_GEAR_1, buildReadGear(1));
    ASSERT_DVEC(DVEC_READ_GEAR_2, buildReadGear(2));
    ASSERT_DVEC(DVEC_READ_GEAR_3, buildReadGear(3));
    ASSERT_DVEC(DVEC_READ_GEAR_4, buildReadGear(4));
    ASSERT_DVEC(DVEC_READ_GEAR_5, buildReadGear(5));
    ASSERT_DVEC(DVEC_APPLY_GEAR_1, buildApplyGear(1));
    ASSERT_DVEC(DVEC_APPLY_GEAR_2, buildApplyGear(2));
    ASSERT_DVEC(DVEC_APPLY_GEAR_3, buildApplyGear(3));
    ASSERT_DVEC(DVEC_APPLY_GEAR_4, buildApplyGear(4));
    ASSERT_DVEC(DVEC_APPLY_GEAR_5, buildApplyGear(5));
    ASSERT_DVEC(DVEC_READ_PIN, buildReadPin());
    ASSERT_DVEC(DVEC_READ_SETTINGS, buildReadSettings());
    ASSERT_DVEC(DVEC_NORMAL_STATE, buildNormalState());
    ASSERT_DVEC(DVEC_LIE_DOWN, buildLieDown());
    ASSERT_DVEC(DVEC_SAVE_GEAR_3, buildSaveGear(3, 40, 41, 42, 43));
    ASSERT_DVEC(DVEC_SAVE_GEAR_5_MAX, buildSaveGear(5, 255, 254, 253, 252));
    ASSERT_DVEC(DVEC_SET_PIN_1234, buildSetPin(12, 34));
    ASSERT_DVEC(DVEC_SET_PIN_CLEAR, buildSetPin(0, 0));
    ASSERT_DVEC(DVEC_LOGIN_1234, buildLogin(12, 34));
    const uint8_t sw[4] = {0x04, 0x7A, 0x00, 0x04};
    ASSERT_DVEC(DVEC_SETTINGS_WRITE, buildSettingsWrite(sw));
    const uint8_t ff[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    ASSERT_DVEC(DVEC_SETTINGS_WRITE_FF, buildSettingsWrite(ff));

    Settings s;
    memcpy(s.d, DVEC_SETTINGS_IN, 4);
    s.setGearEnabled(3, false);
    s.setDropOnIgnitionOff(true);
    s.setIgnition(false, 4);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(DVEC_SETTINGS_OUT, s.d, 4);

    FrameParser p;
    size_t got = 0, off = 0;
    for (size_t i = 0; i < sizeof(DSTREAM); i += DSTREAM_CHUNK)
    {
        size_t n = sizeof(DSTREAM) - i < DSTREAM_CHUNK ? sizeof(DSTREAM) - i : DSTREAM_CHUNK;
        p.push(&DSTREAM[i], n);
        Frame f;
        while (p.next(f))
        {
            TEST_ASSERT_TRUE(got < DSTREAM_FRAMES);
            TEST_ASSERT_EQUAL_UINT8(DSTREAM_LENS[got], f.len);
            TEST_ASSERT_EQUAL_HEX8_ARRAY(&DSTREAM_DATA[off], f.b, f.len);
            off += f.len;
            got++;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(DSTREAM_FRAMES, got);
}

// ---------------------------------------------------------------- session

struct Harness
{
    uint32_t now = 1000;
    std::vector<Frame> written;
    std::vector<uint32_t> writtenAt;
    Simulator sim;
    Session session;

    explicit Harness(SimulatorOptions o = SimulatorOptions())
        : sim([this](const uint8_t *d, size_t n) { session.onBytes(d, n, now); }, o),
          session([this](const uint8_t *d, size_t n) {
              TEST_ASSERT_TRUE(n <= MAX_FRAME);
              Frame f;
              f.len = (uint8_t)n;
              memcpy(f.b, d, n);
              written.push_back(f);
              writtenAt.push_back(now);
              sim.receive(d, n, now);
          })
    {
    }

    void run(uint32_t ms)
    {
        for (uint32_t t = 0; t < ms; t += 10)
        {
            now += 10;
            sim.tick(now);
            session.tick(now);
        }
    }

    size_t count(uint8_t h) const
    {
        size_t n = 0;
        for (auto &f : written)
            if (f.b[0] == h)
                n++;
        return n;
    }

    size_t countFrame(const Frame &x, size_t from = 0) const
    {
        size_t n = 0;
        for (size_t i = from; i < written.size(); i++)
            if (written[i].len == x.len && memcmp(written[i].b, x.b, x.len) == 0)
                n++;
        return n;
    }
};

static void test_connect_reads_only_and_runs()
{
    Harness h;
    h.session.begin(h.now);
    TEST_ASSERT_EQUAL(LinkPhase::Sync, h.session.state().phase);
    h.run(2500);
    const auto &s = h.session.state();
    TEST_ASSERT_EQUAL(LinkPhase::Running, s.phase);
    TEST_ASSERT_TRUE(s.pressureValid);
    TEST_ASSERT_TRUE(s.pressureMode());
    TEST_ASSERT_EQUAL_UINT16(600, s.pressure[mlink::LF]);
    TEST_ASSERT_EQUAL_UINT16(610, s.pressure[mlink::RF]);
    TEST_ASSERT_EQUAL_UINT16(580, s.pressure[mlink::LR]);
    TEST_ASSERT_EQUAL_UINT16(1500, s.analog.tank);
    TEST_ASSERT_FALSE(s.heightValid);
    TEST_ASSERT_FALSE(s.faultsValid);
    TEST_ASSERT_FALSE(s.calibration.valid);

    const auto &x = h.session.extra();
    TEST_ASSERT_TRUE(x.pinKnown);
    TEST_ASSERT_FALSE(x.pinSet);
    TEST_ASSERT_TRUE(x.settingsValid);
    for (int i = 0; i < 5; i++)
        TEST_ASSERT_TRUE(x.presetKnown[i]);
    TEST_ASSERT_TRUE(s.pressurePresets.valid);
    TEST_ASSERT_EQUAL_UINT16(600, s.pressurePresets.v[1][mlink::LF]);
    TEST_ASSERT_EQUAL_UINT16(580, s.pressurePresets.v[1][mlink::LR]);

    // Nothing persistent was written on connect, and nothing but 02 commands at all.
    TEST_ASSERT_EQUAL_UINT32(0, h.count(header::SETTINGS_WRITE));
    TEST_ASSERT_EQUAL_UINT32(0, h.count(header::SLOT));
    TEST_ASSERT_EQUAL_UINT32(0, h.countFrame(buildNormalState()));
    TEST_ASSERT_EQUAL_UINT32(h.written.size(), h.count(header::COMMAND));
}

static void test_wake_when_silent_at_start()
{
    SimulatorOptions o;
    o.needsWake = true;
    Harness h(o);
    // the start-up reads wake this simulator, so swallow them to test the 2 s poke
    h.sim.options.silent = true;
    h.session.begin(h.now);
    h.run(1900);
    size_t before = h.countFrame(buildReadPin());
    h.run(200);
    TEST_ASSERT_EQUAL_UINT32(before + 1, h.countFrame(buildReadPin()));
    h.run(3000);
    TEST_ASSERT_EQUAL_UINT32(before + 1, h.countFrame(buildReadPin())); // only once
}

static void test_jog_repeat_and_release()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    size_t start = h.written.size();
    TEST_ASSERT_TRUE(h.session.manual(1 << mlink::LF, dir::UP));
    h.run(1000);
    size_t jogs = h.countFrame(buildJog(Target::LF, true), start);
    TEST_ASSERT_TRUE(jogs >= 10 && jogs <= 11); // immediately, then every 100 ms
    TEST_ASSERT_TRUE(h.sim.pressure(0) > 65);

    h.session.manualRelease(1 << mlink::LF);
    size_t after = h.written.size();
    h.run(1000);
    TEST_ASSERT_EQUAL_UINT32(0, h.countFrame(buildJog(Target::LF, true), after));
    TEST_ASSERT_EQUAL_UINT8(0, h.session.state().springs);
}

static void test_jog_repeat_waits_for_tx()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    bool idle = false;
    h.session.setTxIdle([&idle] { return idle; });
    size_t start = h.written.size();
    TEST_ASSERT_TRUE(h.session.manual(1 << mlink::LF, dir::UP));
    h.run(500);
    // the first jog goes out at once; repeats wait while the link is still busy
    TEST_ASSERT_EQUAL_UINT32(1, h.countFrame(buildJog(Target::LF, true), start));
    idle = true;
    h.run(10);
    TEST_ASSERT_EQUAL_UINT32(2, h.countFrame(buildJog(Target::LF, true), start));
    h.session.releaseAll();
}

static void test_jog_pairs_and_all()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    size_t s0 = h.written.size();
    h.session.manual(mlink::CORNER_MASK_FRONT, dir::DOWN);
    h.run(400);
    TEST_ASSERT_TRUE(h.countFrame(buildJog(Target::Front, false), s0) >= 2);
    TEST_ASSERT_EQUAL_UINT32(0, h.countFrame(buildJog(Target::LF, false), s0));
    h.session.releaseAll();

    size_t s1 = h.written.size();
    h.session.manual(mlink::CORNER_MASK_ALL, dir::FULL_UP);
    h.run(400);
    size_t fr = h.countFrame(buildJog(Target::Front, true), s1);
    size_t re = h.countFrame(buildJog(Target::Rear, true), s1);
    TEST_ASSERT_TRUE(fr >= 2);
    TEST_ASSERT_EQUAL_UINT32(fr, re);
    h.session.releaseAll();

    // A side pair (gamepad) has no single code: both corners go separately.
    size_t s2 = h.written.size();
    h.session.manual((1 << mlink::LF) | (1 << mlink::LR), dir::UP);
    h.run(200);
    TEST_ASSERT_TRUE(h.countFrame(buildJog(Target::LF, true), s2) >= 1);
    TEST_ASSERT_TRUE(h.countFrame(buildJog(Target::LR, true), s2) >= 1);
    // Opposite direction is refused while held.
    TEST_ASSERT_FALSE(h.session.manual(1 << mlink::RR, dir::DOWN));
}

static void test_arbiter_drives_down_session()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    mlink::ManualArbiter arb(h.session);
    size_t s0 = h.written.size();
    arb.set(mlink::ManualArbiter::SOURCE_TOUCH, mlink::CORNER_MASK_REAR, 0);
    arb.apply();
    h.run(200);
    TEST_ASSERT_TRUE(h.countFrame(buildJog(Target::Rear, true), s0) >= 1);
    arb.clearAll();
    arb.apply();
    TEST_ASSERT_EQUAL_UINT8(0, h.session.state().springs);
}

static void test_preset_apply_cooldown_and_unknown()
{
    Harness h;
    h.session.begin(h.now);
    h.run(600); // telemetry running, gear records not read yet
    TEST_ASSERT_EQUAL(LinkPhase::Running, h.session.state().phase);
    TEST_ASSERT_FALSE(h.session.recallPreset(2)); // gear 3 not reported yet
    h.run(2000);
    size_t s0 = h.written.size();
    TEST_ASSERT_TRUE(h.session.recallPreset(2));
    TEST_ASSERT_EQUAL_UINT32(1, h.countFrame(buildApplyGear(3), s0));
    TEST_ASSERT_FALSE(h.session.recallPreset(3)); // cooldown
    h.run(600);
    TEST_ASSERT_EQUAL_UINT32(1, h.countFrame(buildReadGear(3), s0)); // re-read after 0.5 s
    h.run(10000);
    TEST_ASSERT_EQUAL_UINT8(mlink::mode::PRESSURE_PRESET, h.session.state().status.controlMode);
    TEST_ASSERT_EQUAL_UINT8(2, h.session.state().status.modeParam);
    TEST_ASSERT_EQUAL_UINT16(800, h.session.state().pressure[mlink::LF]);
    TEST_ASSERT_TRUE(h.session.recallPreset(0));
    TEST_ASSERT_FALSE(h.session.recallPreset(5));
}

static void test_save_preset_order_and_units()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    // mlink order LF RF LR RR, 0.1 psi
    const uint16_t v[4] = {654, 701, 499, 520};
    bool done = false, okResult = false;
    h.session.savePreset(3, v, [&](bool ok) { done = true; okResult = ok; });
    h.run(1000);
    TEST_ASSERT_TRUE(done);
    TEST_ASSERT_TRUE(okResult);
    TEST_ASSERT_EQUAL_UINT32(1, h.countFrame(buildSaveGear(4, 65, 50, 52, 70)));
    TEST_ASSERT_EQUAL_UINT8(65, h.sim.gear(4, 0));
    TEST_ASSERT_EQUAL_UINT8(70, h.sim.gear(4, 3));
    TEST_ASSERT_EQUAL_UINT16(650, h.session.state().pressurePresets.v[3][mlink::LF]);
    TEST_ASSERT_EQUAL_UINT16(700, h.session.state().pressurePresets.v[3][mlink::RF]);

    // A module that never answers fails the save.
    h.sim.options.silent = true;
    done = false;
    h.session.savePreset(0, v, [&](bool ok) { done = true; okResult = ok; });
    h.run(3000);
    TEST_ASSERT_TRUE(done);
    TEST_ASSERT_FALSE(okResult);
}

static void test_settings_writes_one_field()
{
    Harness h;
    TEST_ASSERT_FALSE(h.session.setDropOnIgnitionOff(true)); // not connected
    h.session.begin(h.now);
    h.run(2500);
    uint8_t before[4];
    memcpy(before, h.sim.settings(), 4);

    TEST_ASSERT_TRUE(h.session.setGearEnabled(5, false));
    h.run(700);
    TEST_ASSERT_EQUAL_HEX8(before[0], h.sim.settings()[0]);
    TEST_ASSERT_EQUAL_HEX8(before[1], h.sim.settings()[1]);
    TEST_ASSERT_EQUAL_HEX8(before[2] | 0x20, h.sim.settings()[2]);
    TEST_ASSERT_EQUAL_HEX8(before[3], h.sim.settings()[3]);
    TEST_ASSERT_FALSE(h.session.extra().settings.gearEnabled(5)); // read back

    TEST_ASSERT_TRUE(h.session.setDropOnIgnitionOff(true));
    h.run(700);
    TEST_ASSERT_TRUE(h.session.extra().settings.dropOnIgnitionOff());
    TEST_ASSERT_TRUE(h.session.setIgnition(true, 3));
    h.run(700);
    TEST_ASSERT_TRUE(h.session.extra().settings.ignitionEnabled());
    TEST_ASSERT_EQUAL_UINT8(3, h.session.extra().settings.ignitionGear());
    TEST_ASSERT_FALSE(h.session.setIgnition(true, 6));
}

static void test_pin_and_lie_down()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    TEST_ASSERT_TRUE(h.session.setPin(1234));
    h.run(700);
    TEST_ASSERT_EQUAL_UINT8(12, h.sim.pinHi);
    TEST_ASSERT_EQUAL_UINT8(34, h.sim.pinLo);
    TEST_ASSERT_TRUE(h.session.extra().pinSet);
    TEST_ASSERT_TRUE(h.session.setPin(0));
    h.run(700);
    TEST_ASSERT_FALSE(h.session.extra().pinSet);
    TEST_ASSERT_FALSE(h.session.setPin(10000));

    TEST_ASSERT_TRUE(h.session.lieDown());
    TEST_ASSERT_TRUE(h.sim.loweredFlat);
}

static void test_rx_timeout_and_end()
{
    Harness h;
    h.session.begin(h.now);
    h.run(2500);
    TEST_ASSERT_FALSE(h.session.rxTimedOut(h.now));
    h.sim.options.silent = true;
    h.run(4100);
    TEST_ASSERT_TRUE(h.session.rxTimedOut(h.now));
    h.session.end();
    TEST_ASSERT_EQUAL(LinkPhase::Idle, h.session.state().phase);
    TEST_ASSERT_FALSE(h.session.rxTimedOut(h.now));
    TEST_ASSERT_FALSE(h.session.manual(1, dir::UP));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_builders_match_known_frames);
    RUN_TEST(test_save_gear_and_settings_write);
    RUN_TEST(test_settings_fields);
    RUN_TEST(test_parser_noisy_stream);
    RUN_TEST(test_vectors_from_typescript);
    RUN_TEST(test_connect_reads_only_and_runs);
    RUN_TEST(test_wake_when_silent_at_start);
    RUN_TEST(test_jog_repeat_and_release);
    RUN_TEST(test_jog_repeat_waits_for_tx);
    RUN_TEST(test_jog_pairs_and_all);
    RUN_TEST(test_arbiter_drives_down_session);
    RUN_TEST(test_preset_apply_cooldown_and_unknown);
    RUN_TEST(test_save_preset_order_and_units);
    RUN_TEST(test_settings_writes_one_field);
    RUN_TEST(test_pin_and_lie_down);
    RUN_TEST(test_rx_timeout_and_end);
    return UNITY_END();
}
