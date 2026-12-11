// BTstack central for the manifold's transparent-UART BLE service. The GATT profile depends on the
// build flavor (-D FLAVOR_DOWN or not):
//   3P    Microchip RN4020 MLDP: 128-bit service, one characteristic for notify and write,
//         found by its advertised service UUID.
//   DOWN  generic FFF0 module: notify on FFF1, write (with response) on FFF2, found by the
//         advertised name "DOWN" or FFE1 service data. One Link::write = one ATT write.
//
// BTstack is shared with Bluepad32 (gamepads), so NimBLE is gone. BTstack is not thread-safe:
// every BTstack call runs on its run-loop thread (posted with
// btstack_run_loop_execute_on_main_thread), and BTstack callbacks talk back to the BLE task only
// through a FreeRTOS queue (events) and stream buffers (RX/TX bytes). All link *decisions* (scan,
// connect, back off, pair) are made in poll() on the BLE task, like the NimBLE version.
//
// Bluepad32 4.1 coexistence: Bluepad32 keeps BLE scanning on (gamepads reconnect by advertising),
// and when it sees an LE connection to an address it did not create it only logs "Device not
// found" (uni_bt_le.c), so our manifold connection is left alone.
#include "link.h"

#include "app/prefs.h"
#include "down_protocol.h"
#include "mlink_protocol.h"

#include <freertos/FreeRTOS.h>
#include <freertos/message_buffer.h>
#include <freertos/queue.h>
#include <freertos/stream_buffer.h>

extern "C" {
#include "btstack.h"
}

static constexpr uint32_t CONNECT_TIMEOUT_MS = 6000;
static constexpr uint32_t GATT_TIMEOUT_MS = 8000;
static constexpr uint32_t SCAN_KICK_MS = 5000;

#ifdef FLAVOR_DOWN
// Frames are tiny (<= 8 bytes) and must not be merged or split: the TX buffer keeps message
// boundaries, and every write waits for its response like the module's own app does.
static constexpr bool FORCE_WRITE_WITH_RESPONSE = true;
#else
static constexpr bool FORCE_WRITE_WITH_RESPONSE = false;
#endif

namespace
{
// ---------------------------------------------------------------- BTstack -> BLE task events

enum class Ev : uint8_t { Adv, Connected, ConnectFailed, Ready, SetupFailed, Disconnected };

struct Event
{
    Ev type;
    bd_addr_t addr;
    uint8_t addrType;
    int8_t rssi;
    char name[24];
    char reason[32];
};

// ---------------------------------------------------------------- BLE task -> BTstack commands

enum class Op : uint8_t { None, Connect, Cancel, Disconnect, ScanKick, Kick };

struct BtState
{
    // owned by the BTstack thread
    hci_con_handle_t con = HCI_CON_HANDLE_INVALID;
    bd_addr_t target = {};
    uint8_t targetType = 0;
    bool connecting = false;
    bool secured = false;
    bool pairingTried = false;
    gatt_client_service_t service = {};
    gatt_client_characteristic_t data = {};    // notifications (RX)
    gatt_client_characteristic_t write = {};   // writes (TX); same as data on the 3P
    gatt_client_characteristic_t control = {};
    bool haveData = false, haveWrite = false, haveControl = false;
    gatt_client_notification_t dataListener = {};
    gatt_client_notification_t controlListener = {};
    bool listening = false;
    bool writeRequested = false;
    bool writeInFlight = false;
    uint8_t chunk[20];
    enum class Stage : uint8_t { Idle, Services, Chars, Cccd, ControlCccd, Ready } stage = Stage::Idle;
};

uint8_t SERVICE_UUID[16], DATA_UUID[16], CONTROL_UUID[16];

QueueHandle_t events;
StreamBufferHandle_t rxBuf, txBuf;
BtState bt;
btstack_packet_callback_registration_t hciReg;
btstack_packet_callback_registration_t smReg;
btstack_context_callback_registration_t writeReg;

// Commands from the BLE task. A single pending slot per op is enough (poll() is the only sender).
volatile Op pendingOps[6];
portMUX_TYPE opMux = portMUX_INITIALIZER_UNLOCKED;
btstack_context_callback_registration_t opReg;
volatile bool opScheduled = false;
bd_addr_t cmdAddr;
uint8_t cmdAddrType;

void post(const Event &e) { xQueueSend(events, &e, 0); }

/** "00035b03-58e6-..." -> 16 bytes in BTstack's big-endian (string) order. */
void parseUuid(uint8_t out[16], const char *s)
{
    int n = 0;
    for (; *s && n < 32; s++)
    {
        char c = *s;
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0)
            continue;
        if (n % 2 == 0)
            out[n / 2] = (uint8_t)(v << 4);
        else
            out[n / 2] |= (uint8_t)v;
        n++;
    }
}

void postSimple(Ev type, const char *reason = "")
{
    Event e = {};
    e.type = type;
    strlcpy(e.reason, reason, sizeof(e.reason));
    post(e);
}

// ---------------------------------------------------------------- BTstack thread: TX

void sendNextChunk(void *);

bool writeWithoutResponse()
{
    return !FORCE_WRITE_WITH_RESPONSE && (bt.write.properties & ATT_PROPERTY_WRITE_WITHOUT_RESPONSE);
}

void requestWrite()
{
    if (bt.con == HCI_CON_HANDLE_INVALID || bt.stage != BtState::Stage::Ready || bt.writeRequested || bt.writeInFlight)
        return;
    if (xStreamBufferIsEmpty(txBuf))
        return;
    if (writeWithoutResponse())
    {
        bt.writeRequested = true;
        writeReg.callback = sendNextChunk;
        if (gatt_client_request_to_write_without_response(&writeReg, bt.con) != ERROR_CODE_SUCCESS)
            bt.writeRequested = false;
    }
    else
    {
        sendNextChunk(nullptr);
    }
}

void writeResponseHandler(uint8_t type, uint16_t, uint8_t *packet, uint16_t)
{
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != GATT_EVENT_QUERY_COMPLETE)
        return;
    bt.writeInFlight = false;
    requestWrite();
}

void sendNextChunk(void *)
{
    bt.writeRequested = false;
    if (bt.con == HCI_CON_HANDLE_INVALID || bt.stage != BtState::Stage::Ready)
        return;
    size_t n = xStreamBufferReceive(txBuf, bt.chunk, sizeof(bt.chunk), 0);
    if (n == 0)
        return;
    if (writeWithoutResponse())
    {
        gatt_client_write_value_of_characteristic_without_response(bt.con, bt.write.value_handle, (uint16_t)n, bt.chunk);
        requestWrite();
    }
    else
    {
        bt.writeInFlight = true;
        if (gatt_client_write_value_of_characteristic(writeResponseHandler, bt.con, bt.write.value_handle, (uint16_t)n,
                                                      bt.chunk) != ERROR_CODE_SUCCESS)
            bt.writeInFlight = false;
    }
}

// ---------------------------------------------------------------- BTstack thread: GATT setup

void gattHandler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size);

void fail(const char *why)
{
    log_w("Manifold link setup failed: %s", why);
    bt.stage = BtState::Stage::Idle;
    postSimple(Ev::SetupFailed, why);
    if (bt.con != HCI_CON_HANDLE_INVALID)
        gap_disconnect(bt.con);
}

void notificationHandler(uint8_t type, uint16_t, uint8_t *packet, uint16_t)
{
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != GATT_EVENT_NOTIFICATION)
        return;
    if (gatt_event_notification_get_value_handle(packet) != bt.data.value_handle)
        return; // control characteristic: carries no protocol traffic
    xStreamBufferSend(rxBuf, gatt_event_notification_get_value(packet), gatt_event_notification_get_value_length(packet), 0);
}

void writeCccd()
{
    bt.stage = BtState::Stage::Cccd;
    uint16_t cfg = (bt.data.properties & ATT_PROPERTY_NOTIFY) ? GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION
                                                              : GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_INDICATION;
    if (gatt_client_write_client_characteristic_configuration(gattHandler, bt.con, &bt.data, cfg) != ERROR_CODE_SUCCESS)
        fail("CCCD write refused");
}

void ready()
{
    bt.stage = BtState::Stage::Ready;
    postSimple(Ev::Ready);
    requestWrite();
}

void gattHandler(uint8_t type, uint16_t, uint8_t *packet, uint16_t)
{
    if (type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(packet))
    {
    case GATT_EVENT_SERVICE_QUERY_RESULT:
        gatt_event_service_query_result_get_service(packet, &bt.service);
        break;
    case GATT_EVENT_CHARACTERISTIC_QUERY_RESULT:
    {
        gatt_client_characteristic_t c;
        gatt_event_characteristic_query_result_get_characteristic(packet, &c);
#ifdef FLAVOR_DOWN
        if (c.uuid16 == down::NOTIFY_UUID16)
        {
            bt.data = c;
            bt.haveData = true;
        }
        else if (c.uuid16 == down::WRITE_UUID16)
        {
            bt.write = c;
            bt.haveWrite = true;
        }
        break;
#endif
        if (memcmp(c.uuid128, DATA_UUID, 16) == 0)
        {
            bt.data = c;
            bt.haveData = true;
        }
        else if (memcmp(c.uuid128, CONTROL_UUID, 16) == 0)
        {
            bt.control = c;
            bt.haveControl = true;
        }
        break;
    }
    case GATT_EVENT_QUERY_COMPLETE:
    {
        uint8_t status = gatt_event_query_complete_get_att_status(packet);
        switch (bt.stage)
        {
        case BtState::Stage::Services:
            if (status != ATT_ERROR_SUCCESS || bt.service.end_group_handle == 0)
                return fail("manifold service not found");
            bt.stage = BtState::Stage::Chars;
            if (gatt_client_discover_characteristics_for_service(gattHandler, bt.con, &bt.service) != ERROR_CODE_SUCCESS)
                fail("characteristic discovery refused");
            break;
        case BtState::Stage::Chars:
            if (status != ATT_ERROR_SUCCESS || !bt.haveData)
                return fail("data characteristic missing");
#ifdef FLAVOR_DOWN
            if (!bt.haveWrite || !(bt.write.properties & (ATT_PROPERTY_WRITE | ATT_PROPERTY_WRITE_WITHOUT_RESPONSE)))
                return fail("write characteristic missing");
#else
            bt.write = bt.data;
            bt.haveWrite = true;
#endif
            if (!(bt.data.properties & (ATT_PROPERTY_NOTIFY | ATT_PROPERTY_INDICATE)))
                return fail("data characteristic cannot notify");
            gatt_client_listen_for_characteristic_value_updates(&bt.dataListener, notificationHandler, bt.con, &bt.data);
            bt.listening = true;
            writeCccd();
            break;
        case BtState::Stage::Cccd:
            if ((status == ATT_ERROR_INSUFFICIENT_AUTHENTICATION || status == ATT_ERROR_INSUFFICIENT_ENCRYPTION) &&
                !bt.pairingTried)
            {
                // The RN4020 wants an encrypted link: just-works pair once, then retry (smHandler).
                bt.pairingTried = true;
                log_i("Manifold link needs encryption, pairing");
                sm_request_pairing(bt.con);
                return;
            }
            if (status != ATT_ERROR_SUCCESS)
                return fail("could not subscribe");
            // Enable notifications on every notifiable characteristic in the service.
            if (bt.haveControl && (bt.control.properties & ATT_PROPERTY_NOTIFY))
            {
                bt.stage = BtState::Stage::ControlCccd;
                gatt_client_listen_for_characteristic_value_updates(&bt.controlListener, notificationHandler, bt.con, &bt.control);
                if (gatt_client_write_client_characteristic_configuration(
                        gattHandler, bt.con, &bt.control, GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION) ==
                    ERROR_CODE_SUCCESS)
                    break;
            }
            ready();
            break;
        case BtState::Stage::ControlCccd:
            ready(); // best effort, the result doesn't matter
            break;
        default:
            break;
        }
        break;
    }
    default:
        break;
    }
}

void startGatt()
{
    bt.stage = BtState::Stage::Services;
    bt.haveData = bt.haveWrite = bt.haveControl = false;
    memset(&bt.service, 0, sizeof(bt.service));
#ifdef FLAVOR_DOWN
    uint8_t err = gatt_client_discover_primary_services_by_uuid16(gattHandler, bt.con, down::SERVICE_UUID16);
#else
    uint8_t err = gatt_client_discover_primary_services_by_uuid128(gattHandler, bt.con, SERVICE_UUID);
#endif
    if (err != ERROR_CODE_SUCCESS)
        fail("service discovery refused");
}

// ---------------------------------------------------------------- BTstack thread: HCI / SM events

#ifdef FLAVOR_DOWN
/** Advertised name "DOWN", or service data under FFE1. */
bool advertisesManifold(const uint8_t *data, uint8_t len)
{
    ad_context_t ctx;
    const size_t nameLen = strlen(down::ADV_NAME);
    for (ad_iterator_init(&ctx, len, data); ad_iterator_has_more(&ctx); ad_iterator_next(&ctx))
    {
        uint8_t t = ad_iterator_get_data_type(&ctx);
        const uint8_t *d = ad_iterator_get_data(&ctx);
        uint8_t n = ad_iterator_get_data_len(&ctx);
        if ((t == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME || t == BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME) &&
            n == nameLen && memcmp(d, down::ADV_NAME, nameLen) == 0)
            return true;
        if (t == BLUETOOTH_DATA_TYPE_SERVICE_DATA_16_BIT_UUID && n >= 2 &&
            little_endian_read_16(d, 0) == down::ADV_SERVICE_DATA_UUID16)
            return true;
    }
    return false;
}
#else
bool advertisesManifold(const uint8_t *data, uint8_t len)
{
    return ad_data_contains_uuid128(len, data, SERVICE_UUID);
}
#endif

void advName(const uint8_t *data, uint8_t len, char *out, size_t outLen)
{
    out[0] = 0;
    ad_context_t ctx;
    for (ad_iterator_init(&ctx, len, data); ad_iterator_has_more(&ctx); ad_iterator_next(&ctx))
    {
        uint8_t t = ad_iterator_get_data_type(&ctx);
        if (t == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME || t == BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME)
        {
            size_t n = ad_iterator_get_data_len(&ctx);
            if (n >= outLen)
                n = outLen - 1;
            memcpy(out, ad_iterator_get_data(&ctx), n);
            out[n] = 0;
        }
    }
}

void cleanupConnection()
{
    if (bt.listening)
    {
        gatt_client_stop_listening_for_characteristic_value_updates(&bt.dataListener);
        if (bt.haveControl)
            gatt_client_stop_listening_for_characteristic_value_updates(&bt.controlListener);
        bt.listening = false;
    }
    bt.con = HCI_CON_HANDLE_INVALID;
    bt.stage = BtState::Stage::Idle;
    bt.writeRequested = bt.writeInFlight = false;
    bt.secured = false;
    bt.pairingTried = false;
}

void hciHandler(uint8_t type, uint16_t, uint8_t *packet, uint16_t size)
{
    if (type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(packet))
    {
    case GAP_EVENT_ADVERTISING_REPORT:
    {
        uint8_t len = gap_event_advertising_report_get_data_length(packet);
        const uint8_t *data = gap_event_advertising_report_get_data(packet);
        if (!advertisesManifold(data, len))
            return;
        Event e = {};
        e.type = Ev::Adv;
        gap_event_advertising_report_get_address(packet, e.addr);
        e.addrType = gap_event_advertising_report_get_address_type(packet);
        e.rssi = (int8_t)gap_event_advertising_report_get_rssi(packet);
        advName(data, len, e.name, sizeof(e.name));
        post(e);
        break;
    }
    case HCI_EVENT_LE_META:
        if (hci_event_le_meta_get_subevent_code(packet) != HCI_SUBEVENT_LE_CONNECTION_COMPLETE)
            return;
        {
            bd_addr_t peer;
            hci_subevent_le_connection_complete_get_peer_address(packet, peer);
            if (!bt.connecting || bd_addr_cmp(peer, bt.target) != 0)
                return; // a gamepad (Bluepad32's) or someone else
            bt.connecting = false;
            // Bluepad32 stops scanning to connect; keep gamepads able to reconnect.
            gap_start_scan();
            if (hci_subevent_le_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS)
            {
                postSimple(Ev::ConnectFailed, "connection failed");
                return;
            }
            bt.con = hci_subevent_le_connection_complete_get_connection_handle(packet);
            postSimple(Ev::Connected);
            startGatt();
        }
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        if (hci_event_disconnection_complete_get_connection_handle(packet) != bt.con || bt.con == HCI_CON_HANDLE_INVALID)
            return;
        cleanupConnection();
        postSimple(Ev::Disconnected, "disconnected");
        break;
    default:
        break;
    }
    (void)size;
}

void smHandler(uint8_t type, uint16_t, uint8_t *packet, uint16_t)
{
    if (type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(packet))
    {
    case SM_EVENT_JUST_WORKS_REQUEST:
        if (sm_event_just_works_request_get_handle(packet) == bt.con)
            sm_just_works_confirm(bt.con);
        break;
    case SM_EVENT_PAIRING_COMPLETE:
        if (sm_event_pairing_complete_get_handle(packet) != bt.con)
            break;
        if (sm_event_pairing_complete_get_status(packet) == ERROR_CODE_SUCCESS && bt.stage == BtState::Stage::Cccd)
        {
            bt.secured = true;
            writeCccd();
        }
        else if (bt.stage == BtState::Stage::Cccd)
        {
            fail("pairing failed");
        }
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------- BTstack thread: commands

void runOps(void *)
{
    opScheduled = false;
    Op ops[6];
    portENTER_CRITICAL(&opMux);
    for (int i = 0; i < 6; i++)
    {
        ops[i] = pendingOps[i];
        pendingOps[i] = Op::None;
    }
    bd_addr_t addr;
    memcpy(addr, cmdAddr, sizeof(addr));
    uint8_t addrType = cmdAddrType;
    portEXIT_CRITICAL(&opMux);

    for (Op op : ops)
    {
        switch (op)
        {
        case Op::Connect:
            if (bt.connecting || bt.con != HCI_CON_HANDLE_INVALID)
                break;
            memcpy(bt.target, addr, sizeof(bt.target));
            bt.targetType = addrType;
            bt.connecting = true;
            gap_stop_scan(); // like Bluepad32's hog_connect
            if (gap_connect(bt.target, (bd_addr_type_t)bt.targetType) != ERROR_CODE_SUCCESS)
            {
                bt.connecting = false;
                gap_start_scan();
                postSimple(Ev::ConnectFailed, "radio busy");
            }
            break;
        case Op::Cancel:
            if (bt.connecting)
            {
                bt.connecting = false;
                gap_connect_cancel();
                gap_start_scan();
            }
            break;
        case Op::Disconnect:
            if (bt.con != HCI_CON_HANDLE_INVALID)
                gap_disconnect(bt.con);
            break;
        case Op::ScanKick:
            gap_start_scan(); // no-op if Bluepad32 already scans
            break;
        case Op::Kick:
            requestWrite();
            break;
        case Op::None:
            break;
        }
    }
}

void schedule(Op op)
{
    portENTER_CRITICAL(&opMux);
    pendingOps[(int)op] = op;
    bool post = !opScheduled;
    opScheduled = true;
    portEXIT_CRITICAL(&opMux);
    if (post)
    {
        opReg.callback = runOps;
        btstack_run_loop_execute_on_main_thread(&opReg);
    }
}

void initBtstackSide(void *)
{
    hciReg.callback = hciHandler;
    hci_add_event_handler(&hciReg);
    smReg.callback = smHandler;
    sm_add_event_handler(&smReg);
}
btstack_context_callback_registration_t initReg;
} // namespace

// ---------------------------------------------------------------- the Link (BLE task side)

class BtstackLink : public Link
{
public:
    void begin() override
    {
        parseUuid(SERVICE_UUID, mlink::MLDP_SERVICE_UUID);
        parseUuid(DATA_UUID, mlink::MLDP_DATA_CHAR_UUID);
        parseUuid(CONTROL_UUID, mlink::MLDP_CONTROL_CHAR_UUID);
        events = xQueueCreate(32, sizeof(Event));
        rxBuf = xStreamBufferCreate(4096, 1);
#ifdef FLAVOR_DOWN
        // keeps each frame whole (one ATT write each); the stream-buffer calls work on it too
        txBuf = (StreamBufferHandle_t)xMessageBufferCreate(1024);
#else
        txBuf = xStreamBufferCreate(1024, 1);
#endif
        // Bluepad32 has already started BTstack (bp32 setup runs first); hook in on its thread.
        initReg.callback = initBtstackSide;
        btstack_run_loop_execute_on_main_thread(&initReg);
        setState(LinkState::Scanning, "Searching for manifold");
    }

    void poll(uint32_t now) override
    {
        now_ = now;
        Event e;
        while (xQueueReceive(events, &e, 0) == pdTRUE)
            onEvent(e);

        switch (state_)
        {
        case LinkState::Starting:
            break;
        case LinkState::Backoff:
            if ((int32_t)(now - deadline_) >= 0)
                startScanning();
            break;
        case LinkState::Scanning:
            pollScan(now);
            break;
        case LinkState::Connecting:
            if ((int32_t)(now - deadline_) >= 0)
            {
                log_w("Manifold connect timed out");
                schedule(Op::Cancel);
                schedule(Op::Disconnect);
                failConnect("Could not connect");
            }
            break;
        case LinkState::Connected:
            break;
        }
    }

    bool connected() const override { return state_ == LinkState::Connected; }

    void write(const uint8_t *data, size_t len) override
    {
        if (state_ != LinkState::Connected)
            return;
        xStreamBufferSend(txBuf, data, len, 0);
        schedule(Op::Kick);
    }

    bool txIdle() const override { return !txBuf || xStreamBufferIsEmpty(txBuf) == pdTRUE; }

    size_t read(uint8_t *out, size_t max) override { return xStreamBufferReceive(rxBuf, out, max, 0); }

    void disconnect(uint32_t backoffMs) override
    {
        teardown();
        backoff(backoffMs, "Reconnecting");
    }

    void pair(const char *mac) override
    {
        prefsSetManifoldMac(mac);
        teardown();
        startScanning();
    }

    void forget() override
    {
        prefsSetManifoldMac("");
        teardown();
        portENTER_CRITICAL(&mux_);
        resultCount_ = 0;
        portEXIT_CRITICAL(&mux_);
        startScanning();
    }

    LinkState state() const override { return state_; }
    const char *statusText() const override { return status_; }
    const char *peer() const override { return peer_; }

    uint8_t scanResults(ScanResult *out, uint8_t max) const override
    {
        portENTER_CRITICAL(&mux_);
        uint8_t n = resultCount_ < max ? resultCount_ : max;
        memcpy(out, results_, n * sizeof(ScanResult));
        portEXIT_CRITICAL(&mux_);
        return n;
    }

private:
    void setState(LinkState s, const char *text)
    {
        state_ = s;
        strlcpy(status_, text, sizeof(status_));
    }

    void backoff(uint32_t ms, const char *text)
    {
        deadline_ = now_ + ms;
        setState(LinkState::Backoff, text);
    }

    void startScanning()
    {
        scanStartedAt_ = now_;
        lastKick_ = 0;
        haveTarget_ = false;
        setState(LinkState::Scanning, "Searching for manifold");
    }

    void onEvent(const Event &e)
    {
        switch (e.type)
        {
        case Ev::Adv:
        {
            char mac[18];
            strlcpy(mac, bd_addr_to_str(e.addr), sizeof(mac));
            portENTER_CRITICAL(&mux_);
            int idx = -1;
            for (int i = 0; i < resultCount_; i++)
                if (strcasecmp(results_[i].mac, mac) == 0)
                    idx = i;
            if (idx < 0 && resultCount_ < MAX_SCAN_RESULTS)
                idx = resultCount_++;
            if (idx >= 0)
            {
                strlcpy(results_[idx].mac, mac, sizeof(results_[idx].mac));
                strlcpy(results_[idx].name, e.name[0] ? e.name : "Manifold", sizeof(results_[idx].name));
                results_[idx].rssi = e.rssi;
                memcpy(addrs_[idx], e.addr, 6);
                addrTypes_[idx] = e.addrType;
            }
            portEXIT_CRITICAL(&mux_);
            if (state_ == LinkState::Scanning && strcasecmp(mac, prefsGet().manifoldMac) == 0)
            {
                memcpy(target_, e.addr, 6);
                targetType_ = e.addrType;
                haveTarget_ = true;
            }
            break;
        }
        case Ev::Connected:
            setState(LinkState::Connecting, "Setting up link");
            deadline_ = now_ + GATT_TIMEOUT_MS;
            break;
        case Ev::Ready:
        {
            if (state_ != LinkState::Connecting)
                break;
            char mac[18];
            strlcpy(mac, bd_addr_to_str(target_), sizeof(mac));
            strlcpy(peer_, mac, sizeof(peer_));
            if (autoPairing_ || prefsGet().manifoldMac[0] == 0)
                prefsSetManifoldMac(mac);
            autoPairing_ = false;
            xStreamBufferReset(rxBuf);
            log_i("Manifold link ready (%s)", mac);
            setState(LinkState::Connected, "Connected");
            break;
        }
        case Ev::ConnectFailed:
        case Ev::SetupFailed:
            if (state_ == LinkState::Connecting)
                failConnect(e.reason[0] ? e.reason : "Could not connect");
            break;
        case Ev::Disconnected:
            if (state_ == LinkState::Connected)
            {
                log_w("Manifold link lost");
                peer_[0] = 0;
                backoff(1000, "Manifold disconnected");
            }
            else if (state_ == LinkState::Connecting)
            {
                failConnect("Disconnected during setup");
            }
            break;
        }
    }

    void pollScan(uint32_t now)
    {
        if (now - lastKick_ > SCAN_KICK_MS)
        {
            lastKick_ = now;
            schedule(Op::ScanKick);
        }
        ControllerPrefs prefs = prefsGet();
        if (haveTarget_)
        {
            connectTo(target_, targetType_, false);
            return;
        }
#ifdef BAGGD_HEADLESS
        if (prefs.manifoldMac[0] == 0)
        {
            // No screen to choose on: pair with the first manifold found. It is saved once the
            // link is up (Ev::Ready) and from then on it is the only one we connect to.
            portENTER_CRITICAL(&mux_);
            uint8_t n = resultCount_;
            bd_addr_t a;
            memcpy(a, addrs_[0], 6);
            uint8_t t = addrTypes_[0];
            portEXIT_CRITICAL(&mux_);
            if (n > 0)
                connectTo(a, t, true);
            else
                setState(LinkState::Scanning, "No manifold found, still searching");
            return;
        }
#endif
        if (prefs.manifoldMac[0] == 0 && now - scanStartedAt_ > 4000)
        {
            // One scan window passed with no saved manifold: pair automatically if exactly one.
            portENTER_CRITICAL(&mux_);
            uint8_t n = resultCount_;
            bd_addr_t a;
            memcpy(a, addrs_[0], 6);
            uint8_t t = addrTypes_[0];
            portEXIT_CRITICAL(&mux_);
            if (n == 1)
            {
                connectTo(a, t, true);
                return;
            }
            setState(LinkState::Scanning, n == 0 ? "No manifold found, still searching" : "Choose a manifold in Settings");
        }
        else if (prefs.manifoldMac[0])
        {
            setState(LinkState::Scanning, "Searching for paired manifold");
        }
    }

    void connectTo(const bd_addr_t a, uint8_t type, bool autoPair)
    {
        haveTarget_ = false;
        autoPairing_ = autoPair;
        memcpy(target_, a, 6);
        targetType_ = type;
        portENTER_CRITICAL(&opMux);
        memcpy(cmdAddr, a, 6);
        cmdAddrType = type;
        portEXIT_CRITICAL(&opMux);
        schedule(Op::Connect);
        deadline_ = now_ + CONNECT_TIMEOUT_MS;
        log_i("Connecting to %s", bd_addr_to_str(target_));
        setState(LinkState::Connecting, "Connecting");
    }

    void failConnect(const char *why)
    {
        teardown();
        if (autoPairing_)
        {
            autoPairing_ = false; // don't keep retrying a device we merely guessed at
            portENTER_CRITICAL(&mux_);
            resultCount_ = 0;
            portEXIT_CRITICAL(&mux_);
        }
        backoff(3000, why);
    }

    void teardown()
    {
        schedule(Op::Cancel);
        schedule(Op::Disconnect);
        haveTarget_ = false;
        peer_[0] = 0;
        xStreamBufferReset(rxBuf);
        xStreamBufferReset(txBuf);
    }

    LinkState state_ = LinkState::Starting;
    char status_[48] = "Starting";
    char peer_[18] = "";
    uint32_t now_ = 0, deadline_ = 0, scanStartedAt_ = 0, lastKick_ = 0;
    bool haveTarget_ = false, autoPairing_ = false;
    bd_addr_t target_ = {};
    uint8_t targetType_ = 0;

    mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    ScanResult results_[MAX_SCAN_RESULTS] = {};
    bd_addr_t addrs_[MAX_SCAN_RESULTS] = {};
    uint8_t addrTypes_[MAX_SCAN_RESULTS] = {};
    uint8_t resultCount_ = 0;
};

Link *createBleLink() { return new BtstackLink(); }
