// The BLE task: owns the Link and the manifold session (mlink::Session plus its CalibrationWizard
// on the 3P, down::Session with -D FLAVOR_DOWN). Executes UI commands from the bridge and
// publishes state snapshots back. Nothing here touches LVGL.
#include "link_task.h"

#include "app/bridge.h"
#include "app/prefs.h"
#include "link.h"

#include "gamepad/gamepads.h"

#include "mlink_calibration.h"
#include "mlink_gamepad.h"
#include "mlink_session.h"

static Link *mLink;
static ManifoldSession *session;

#ifdef FLAVOR_DOWN
// No calibration on the DOWN module.
static inline void wizardReset() {}
static inline void wizardTick(uint32_t) {}
static inline uint32_t wizardRevision() { return 0; }
static inline bool wizardActive() { return false; }
#else
static mlink::CalibrationWizard *wizard;
static inline void wizardReset() { wizard->reset(); }
static inline void wizardTick(uint32_t now) { wizard->tick(now); }
static inline uint32_t wizardRevision() { return wizard->revision(); }
static inline bool wizardActive() { return wizard->active(); }
#endif
// Merges touch and gamepad holds into the one manual request (see mlink_gamepad.h).
static mlink::ManualArbiter *arbiter;
static uint8_t touchUp = 0, touchDown = 0;
static bool touchFull = false;
static volatile bool releaseRequested = false;

static void publish()
{
    static Snapshot snap; // ~1.3 KB: keep it off the task stack
    snap.state = session->state();
#ifdef FLAVOR_DOWN
    snap.down = session->extra();
#else
    snap.cal = wizard->view();
#endif
    snap.link = mLink->state();
    strlcpy(snap.linkText, mLink->statusText(), sizeof(snap.linkText));
    strlcpy(snap.peer, mLink->peer(), sizeof(snap.peer));
    snap.simulated = mLink->simulated();
    snap.scanCount = mLink->scanResults(snap.scan, MAX_SCAN_RESULTS);
    gamepadsFill(snap, millis());
    bridgePublish(snap);
}

static bool movingLockout()
{
    const mlink::State &s = session->state();
    return prefsGet().driveLock && s.accelValid && s.accel.isMoving == 1;
}

#ifndef FLAVOR_DOWN
static void readGroup(SettingsGroup g, uint16_t token)
{
    using namespace mlink;
    static const SettingId operation[] = {SET_RISE_ON_START, SET_PRESET_MAINTAIN, SET_MIN_DRIVE_HEIGHT,
                                          SET_CONTROL_MODE,  SET_EQUALIZE,        SET_SHOW_MODE};
    static const SettingId display[] = {SET_DISPLAY_UNITS, SET_ALL_UP_BUTTON, SET_ALL_DOWN_BUTTON, SET_PRESET_MODE};
    static const SettingId compressor[] = {SET_MAX_TANK, SET_COMPRESSOR_COUNT, SET_DUTY_OFF, SET_DUTY_ON};
    static const SettingId setup[] = {SET_MIN_BATTERY, SET_PRESET_MODE};
    auto done = [token](bool ok) { bridgePostResult(token, ok); };
    switch (g)
    {
    case SettingsGroup::Operation: session->readSettings(operation, sizeof(operation) / sizeof(operation[0]), done); break;
    case SettingsGroup::Display: session->readSettings(display, sizeof(display) / sizeof(display[0]), done); break;
    case SettingsGroup::Compressor: session->readSettings(compressor, sizeof(compressor) / sizeof(compressor[0]), done); break;
    case SettingsGroup::Setup: session->readSettings(setup, sizeof(setup) / sizeof(setup[0]), done); break;
    }
}
#endif

static void execute(const Command &c, uint32_t now)
{
    using namespace mlink;
    uint16_t token = c.token;
    auto done = [token](bool ok) { bridgePostResult(token, ok); };
    switch (c.cmd)
    {
    case Cmd::RecallPreset:
        bridgePostResult(token, !movingLockout() && session->recallPreset(c.a));
        break;
    case Cmd::Manual:
    {
        bool up = direction::isUp(c.b);
        bool ok = !movingLockout() && session->state().phase == LinkPhase::Running && !arbiter->conflicts(up);
        if (ok)
        {
            if (up)
                touchUp |= c.a;
            else
                touchDown |= c.a;
            touchFull = touchFull || c.b == direction::FULL_UP || c.b == direction::FULL_DOWN;
            arbiter->set(ManualArbiter::SOURCE_TOUCH, touchUp, touchDown, touchFull);
            arbiter->apply(now);
        }
        bridgePostResult(token, ok);
        break;
    }
    case Cmd::ManualRelease:
        touchUp &= ~c.a;
        touchDown &= ~c.a;
        if (!touchUp && !touchDown)
            touchFull = false;
        arbiter->set(ManualArbiter::SOURCE_TOUCH, touchUp, touchDown, touchFull);
        arbiter->apply(now);
        bridgePostResult(token, true);
        break;
    case Cmd::ReleaseAll:
        // Touch only: dimming the screen or changing tabs must not drop a gamepad hold.
        touchUp = touchDown = 0;
        touchFull = false;
        arbiter->clear(ManualArbiter::SOURCE_TOUCH);
        arbiter->apply(now);
        bridgePostResult(token, true);
        break;
    case Cmd::GamepadPair:
    case Cmd::GamepadDisconnect:
    case Cmd::GamepadRemove:
    case Cmd::GamepadDisconnectAll:
    case Cmd::GamepadForgetAll:
        gamepadsCommand(c, now);
        bridgePostResult(token, true);
        break;
#ifdef FLAVOR_DOWN
    case Cmd::SavePreset:
        session->savePreset(c.a, c.values, done);
        break;
    case Cmd::DownLieDown:
        bridgePostResult(token, !movingLockout() && session->lieDown());
        break;
    case Cmd::DownSetIgnition:
        bridgePostResult(token, session->setIgnition(c.a != 0, c.b));
        break;
    case Cmd::DownSetGearEnabled:
        bridgePostResult(token, session->setGearEnabled(c.a, c.b != 0));
        break;
    case Cmd::DownSetDropOnOff:
        bridgePostResult(token, session->setDropOnIgnitionOff(c.a != 0));
        break;
    case Cmd::DownSetPin:
        bridgePostResult(token, c.value >= 0 && session->setPin((uint16_t)c.value));
        break;
    // 3P-only commands: settings records, compressor, calibration
    case Cmd::ReadSettings:
    case Cmd::WriteSetting:
    case Cmd::WriteDuty:
    case Cmd::CompressorDisable:
    case Cmd::CompressorForce:
    case Cmd::HeightAdMode:
    case Cmd::FactoryReset:
    case Cmd::TakeControl:
    case Cmd::SyncCalibration:
    case Cmd::CalBegin:
    case Cmd::CalContinue:
    case Cmd::CalRetry:
    case Cmd::CalCancel:
    case Cmd::CalClose:
        bridgePostResult(token, false);
        break;
#else
    case Cmd::SavePreset:
        session->savePreset(c.a, c.values, c.b != 0, done);
        break;
    case Cmd::DownLieDown:
    case Cmd::DownSetIgnition:
    case Cmd::DownSetGearEnabled:
    case Cmd::DownSetDropOnOff:
    case Cmd::DownSetPin:
        bridgePostResult(token, false);
        break;
    case Cmd::ReadSettings:
        readGroup((SettingsGroup)c.a, token);
        break;
    case Cmd::WriteSetting:
        session->writeSetting((SettingId)c.a, c.value, done);
        break;
    case Cmd::WriteDuty:
        session->writeDutyCycle(c.a, done);
        break;
    case Cmd::CompressorDisable:
        session->setCompressorDisabled(c.a != 0);
        bridgePostResult(token, true);
        break;
    case Cmd::CompressorForce:
        session->setCompressorForceOn(c.a);
        bridgePostResult(token, true);
        break;
    case Cmd::HeightAdMode:
        session->setVariable(variable::HEIGHT_SENSOR_AD_MODE, c.a ? 1 : 0, done);
        break;
    case Cmd::FactoryReset:
        session->factoryReset(done);
        break;
    case Cmd::TakeControl:
        session->takeControlFromCalibration();
        bridgePostResult(token, true);
        break;
    case Cmd::SyncCalibration:
        session->syncCalibration(done);
        break;
    case Cmd::CalBegin:
        wizard->begin(c.answers, now);
        bridgePostResult(token, true);
        break;
    case Cmd::CalContinue:
        wizard->continueStep();
        break;
    case Cmd::CalRetry:
        wizard->retry(now);
        break;
    case Cmd::CalCancel:
        wizard->cancel();
        break;
    case Cmd::CalClose:
        wizard->close();
        break;
#endif
    case Cmd::Pair:
        session->end();
        wizardReset();
        mLink->pair(c.text);
        break;
    case Cmd::ForgetManifold:
        session->end();
        wizardReset();
        mLink->forget();
        break;
    case Cmd::Reconnect:
        session->end();
        wizardReset();
        mLink->disconnect(500);
        break;
    }
}

namespace
{
bool sessionUp = false;
uint32_t lastPublishedRev = 0xFFFFFFFF, lastWizardRev = 0xFFFFFFFF;
LinkState lastLink = LinkState::Starting;
uint8_t lastScanCount = 0xFF;
uint32_t lastPublishMs = 0;
uint32_t connectFailedAt = 0;
uint32_t lastGamepadRev = 0;

bool isLinkCommand(Cmd c)
{
    return c == Cmd::Pair || c == Cmd::ForgetManifold || c == Cmd::Reconnect || c == Cmd::GamepadPair ||
           c == Cmd::GamepadDisconnect || c == Cmd::GamepadRemove || c == Cmd::GamepadDisconnectAll ||
           c == Cmd::GamepadForgetAll;
}

void dropAllHolds()
{
    touchUp = touchDown = 0;
    touchFull = false;
    arbiter->clearAll();
}

void stepGamepads(uint32_t now)
{
    const mlink::State &st = session->state();
    bool running = sessionUp && st.phase == mlink::LinkPhase::Running;
    GamepadContext ctx;
    ctx.session = session;
    ctx.arbiter = arbiter;
    ctx.blocked = !running || wizardActive();
    ctx.manifoldUp = running;
    ctx.driveLocked = running && movingLockout();
    ctx.presetsAllowed = running && !movingLockout() && !(st.calibration.valid && st.calibration.needsCalibration());
    gamepadsStep(now, ctx);
}
} // namespace

void linkStep(uint32_t now)
{
    static uint8_t buf[256];
    mLink->poll(now);

    if (mLink->connected() && !sessionUp)
    {
#ifdef FLAVOR_DOWN
        session->begin(now); // the DOWN module has no client authorisation
#else
        ControllerPrefs p = prefsGet();
        session->begin((const uint8_t *)p.clientId, now);
#endif
        sessionUp = true;
        connectFailedAt = 0;
    }
    else if (!mLink->connected() && sessionUp)
    {
        session->end();
        wizardReset();
        dropAllHolds();
        sessionUp = false;
    }

    if (sessionUp)
    {
        size_t n;
        while ((n = mLink->read(buf, sizeof(buf))) > 0)
            session->onBytes(buf, n, now);

        if (releaseRequested)
        {
            releaseRequested = false;
            dropAllHolds();
            session->releaseAll();
        }

        Command c;
        while (bridgeNextCommand(c))
            execute(c, now);

        stepGamepads(now);
        // Drive lock: the arbiter drops every open valve the moment the manifold says the car is
        // moving, whoever (touch or gamepad) asked for it.
        arbiter->setLocked(movingLockout());
        arbiter->apply(now);

        session->tick(now);
        wizardTick(now);

        mlink::LinkPhase phase = session->state().phase;
        if (session->rxTimedOut(now))
        {
            log_w("No data from manifold for %u ms, reconnecting", (unsigned)mlink::RX_TIMEOUT_MS);
            session->end();
            wizardReset();
            dropAllHolds();
            sessionUp = false;
            mLink->disconnect(1000);
        }
        else if (phase == mlink::LinkPhase::Rejected || phase == mlink::LinkPhase::NoReply)
        {
            // Leave the phase visible for a moment, then retry.
            if (!connectFailedAt)
            {
                connectFailedAt = now ? now : 1;
                log_w("Manifold %s the CONNECT request", phase == mlink::LinkPhase::Rejected ? "rejected" : "did not answer");
            }
            if (now - connectFailedAt > 5000)
            {
                connectFailedAt = 0;
                session->end();
                sessionUp = false;
                mLink->disconnect(2000);
            }
        }
    }
    else
    {
        // Not connected: still accept link and gamepad management commands.
        Command c;
        while (bridgeNextCommand(c))
        {
            if (isLinkCommand(c.cmd))
                execute(c, now);
            else
                bridgePostResult(c.token, false);
        }
        stepGamepads(now); // keeps pairing/connection handling and the list alive
    }

    // Publish on change, and at least every 500 ms (scan list, status text).
    static ScanResult scanTmp[MAX_SCAN_RESULTS];
    uint8_t scanCount = mLink->scanResults(scanTmp, MAX_SCAN_RESULTS);
    if (session->revision() != lastPublishedRev || wizardRevision() != lastWizardRev || mLink->state() != lastLink ||
        scanCount != lastScanCount || gamepadsRevision() != lastGamepadRev || now - lastPublishMs > 500)
    {
        lastGamepadRev = gamepadsRevision();
        lastPublishedRev = session->revision();
        lastWizardRev = wizardRevision();
        lastLink = mLink->state();
        lastScanCount = scanCount;
        lastPublishMs = now;
        publish();
    }
}

void linkSetup(Link *link)
{
    mLink = link;
    session = new ManifoldSession([](const uint8_t *d, size_t n) { mLink->write(d, n); });
#ifdef FLAVOR_DOWN
    session->setTxIdle([] { return mLink->txIdle(); });
#else
    wizard = new mlink::CalibrationWizard(*session);
#endif
    arbiter = new mlink::ManualArbiter(*session);
    gamepadsSetup(); // Bluepad32 first: it owns BTstack scanning; the BLE link hooks in after
    mLink->begin();
}

#ifndef UI_PREVIEW
static void bleTask(void *)
{
    for (;;)
    {
        linkStep(millis());
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void linkTaskStart()
{
#ifdef MLINK_SIMULATOR
    linkSetup(createSimLink());
#else
    linkSetup(createBleLink());
#endif
    // Priority 5 like the reference controller: above the Arduino loop (LVGL) without starving it.
    xTaskCreatePinnedToCore(bleTask, "mlink", 12 * 1024, nullptr, 5, nullptr, 0);
}
#endif

void linkRequestReleaseAll()
{
    releaseRequested = true;
}
