// Native unit tests for capabilities::BoardLink + PeriscopeCapiLogic.h v0.5.0 handlers.
#include <unity.h>
#include <string.h>

#include "PeriscopeCapiLogic.h"
#include "PeriscopeCapiTables.h"
#include "capabilities/board_link.h"
#include "capabilities/reply.h"

using namespace capabilities;

struct SentLine
{
    uint8_t origin;
    char text[kReplyBufferSize];
    size_t len;
};

class MockSink : public BoardLinkSink
{
public:
    static const size_t kMaxSent = 160;

    uint32_t now = 1000;
    uint16_t delay = 100;
    bool allowSend = true;
    int sendBudget = -1;
    SentLine sent[kMaxSent] = {};
    size_t sentCount = 0;

    uint32_t nowMs() override { return now; }
    bool canSend(uint8_t) override { return allowSend && sendBudget != 0; }
    uint16_t rollCallDelay() override { return delay; }

    void send(uint8_t origin, const char* line, size_t size) override
    {
        if (sendBudget > 0)
            sendBudget--;
        if (sentCount >= kMaxSent)
            return;
        SentLine& slot = sent[sentCount++];
        slot.origin = origin;
        size_t n = size < kReplyBufferSize - 1 ? size : kReplyBufferSize - 1;
        memcpy(slot.text, line, n);
        slot.text[n] = '\0';
        slot.len = n;
    }

    void clear() { sentCount = 0; }
};

class MockBackend : public PeriscopeCapiBackend
{
public:
    PeriscopeStateSnapshot state = {};
    PeriscopeParamsSnapshot params = {};
    PeriscopeWifiApInfo wifiAp = {};

    char lastMotion[64] = {};
    uint32_t motionCount = 0;
    uint32_t estopCount = 0;
    bool lastStopLifter = false;
    bool lastStopRotary = false;
    int8_t lastLightMode = -1;
    uint32_t randVal = 3;
    int32_t lastParamIdx = -1;
    int32_t lastParamVal = -1;
    uint32_t saveCount = 0;
    int32_t lastResetIdx = -2;
    uint32_t rebootCount = 0;
    bool saveOk = true;
    bool wifiRuntimeOk = true;

    MockBackend()
    {
        state.heightPct = 80;
        state.heightTicks = 360;
        state.lifterDistance = 450;
        state.rotaryMinHeight = 200;
        state.rotaryDeg = 45;
        state.safetyOk = true;
        state.wizardDone = true;
        state.rotaryAtRest = true;
        state.lightMode = 6;  // Dagobah
        wifiAp.enabled = true;
        strcpy(wifiAp.ssid, "R2Uppity");
        strcpy(wifiAp.ip, "192.168.4.1");
    }

    void readState(PeriscopeStateSnapshot& out) override { out = state; }
    void readParams(PeriscopeParamsSnapshot& out) override { out = params; }
    void readWifiAp(PeriscopeWifiApInfo& out) override { out = wifiAp; }

    bool queueMotionCommand(const char* cmd) override
    {
        strncpy(lastMotion, cmd, sizeof(lastMotion) - 1);
        lastMotion[sizeof(lastMotion) - 1] = '\0';
        motionCount++;
        return true;
    }

    void emergencyStop(bool stopLifter, bool stopRotary) override
    {
        estopCount++;
        lastStopLifter = stopLifter;
        lastStopRotary = stopRotary;
    }

    void requestLightMode(uint8_t mode) override
    {
        lastLightMode = static_cast<int8_t>(mode);
        state.lightMode = mode;
    }

    uint32_t randomU32() override { return randVal; }

    bool applyParam(uint8_t index, int32_t intVal) override
    {
        lastParamIdx = index;
        lastParamVal = intVal;
        switch (index)
        {
            case kParamMotorType: params.motorType = static_cast<uint8_t>(intVal); break;
            case kParamExpertMode: params.expertMode = (intVal != 0); break;
            case kParamLiftMinPwr: params.liftMinPwr = intVal; break;
            case kParamLiftBotPwr: params.liftBotPwr = intVal; break;
            case kParamRotMinPwr: params.rotMinPwr = intVal; break;
            case kParamSafeSpinPct: params.safeSpinPct = intVal; break;
            case kParamDriftPct: params.driftPct = intVal; break;
            case kParamAggression: params.aggression = static_cast<uint8_t>(intVal); break;
            case kParamRotDisabled: params.rotDisabled = (intVal != 0); break;
            case kParamLiftInverted: params.liftInverted = (intVal != 0); break;
            default: return false;
        }
        return true;
    }

    bool saveAllSettings() override
    {
        saveCount++;
        return saveOk;
    }

    bool resetParam(uint8_t index) override
    {
        lastResetIdx = index;
        return true;
    }

    void scheduleReboot() override { rebootCount++; }

    bool setWifiApRuntime(bool enabled) override
    {
        if (!wifiRuntimeOk) return false;
        wifiAp.enabled = enabled;
        if (!enabled)
            wifiAp.ip[0] = '\0';
        else
            strcpy(wifiAp.ip, "192.168.4.1");
        return true;
    }
};

struct Rig
{
    static const BoardDescription kDesc;
    MockBackend backend;
    MockSink sink;
    PeriscopeCommandHandler cmd;
    PeriscopeSystemHandler sys;
    PeriscopeLightHandler light;
    PeriscopeAxisHandler axis;
    PeriscopeTelemHandler telem;
    PeriscopeParamHandler param;
    PeriscopeWifiApHandler wifiAp;
    Board board;
    BoardLink link;

    Rig()
        : sys(backend),
          light(backend),
          axis(backend),
          telem(backend),
          param(backend),
          wifiAp(backend),
          board(kDesc, nullptr, &cmd, 10),
          link(board, sink)
    {
        board.setSystemHandler(&sys);
        board.setLightHandler(&light);
        board.setAxisHandler(&axis);
        board.setTelemHandler(&telem);
        board.setParamHandler(&param);
        board.setWifiApHandler(&wifiAp);
    }

    Reply lastReply()
    {
        TEST_ASSERT_TRUE(sink.sentCount > 0);
        Reply r = {};
        const SentLine& s = sink.sent[sink.sentCount - 1];
        TEST_ASSERT_TRUE_MESSAGE(parseReply(s.text, s.len, r), s.text);
        return r;
    }

    void send(const char* line, uint8_t origin = 0)
    {
        sink.clear();
        link.handle(line, strlen(line), origin);
    }
};

const BoardDescription Rig::kDesc = {
    CAPI_BOARD_ID,
    CAPI_BOARD_NAME,
    CAPI_BOARD_TYPE,
    "3.5.3+g1234567",
    "2026-12-19",
    CAPI_DESCRIPTION,
    kOtaFlag | kWifiApFlag,
    CAPI_COMMAND_PREFIXES,
};

void setUp() {}
void tearDown() {}

static void test_board_link_rollcall_rollover_dedup_and_pacing()
{
    Rig rig;
    rig.sink.now = 0xFFFFFFF0u;
    rig.sink.delay = 0x0080u;  // 128 ms wraps past UINT32_MAX to 0x70

    rig.link.handle("CAPI,*,WHO?,A1", 5);  // mesh first
    rig.link.handle("CAPI,*,WHO?,A1", 0);  // duplicate on USB ignored
    TEST_ASSERT_TRUE(rig.link.herePending());
    TEST_ASSERT_EQUAL_UINT8(2, rig.link.activePath());

    rig.sink.now = 0x0000006Fu;
    rig.link.poll();
    TEST_ASSERT_EQUAL_UINT32(0, rig.sink.sentCount);

    rig.sink.now = 0x00000070u;
    rig.link.poll();
    TEST_ASSERT_EQUAL_UINT32(1, rig.sink.sentCount);
    TEST_ASSERT_EQUAL_UINT8(5, rig.sink.sent[0].origin);
    TEST_ASSERT_FALSE(rig.link.herePending());

    // Inactive USB path cannot run CAPS?.
    rig.send("CAPI,PERI,CAPS?", 0);
    TEST_ASSERT_EQUAL_UINT32(0, rig.sink.sentCount);

    // Pacing on active mesh path.
    rig.sink.allowSend = false;
    rig.send("CAPI,PERI,CAPS?", 5);
    TEST_ASSERT_TRUE(rig.link.replying());
    TEST_ASSERT_EQUAL_UINT32(0, rig.sink.sentCount);

    rig.sink.allowSend = true;
    rig.sink.sendBudget = 2;
    rig.link.poll();
    TEST_ASSERT_TRUE(rig.link.replying());
    TEST_ASSERT_EQUAL_UINT32(2, rig.sink.sentCount);

    rig.sink.sendBudget = -1;
    rig.link.poll();
    TEST_ASSERT_FALSE(rig.link.replying());
    TEST_ASSERT_EQUAL_UINT32(13, rig.sink.sentCount);

    // pathLost clears active path.
    rig.link.pathLost(2);
    TEST_ASSERT_EQUAL_UINT8(BoardLink::kNoPath, rig.link.activePath());
    rig.send("CAPI,PERI,CAPS?", 0);
    TEST_ASSERT_EQUAL_UINT32(13, rig.sink.sentCount);
}

static void test_sys_and_silent_broadcast_stop()
{
    Rig rig;
    // Establish mesh as active path.
    rig.sink.delay = 0;
    rig.send("CAPI,*,WHO?,B1", 3);
    TEST_ASSERT_EQUAL_UINT8(2, rig.link.activePath());

    // Silent broadcast STOP works from ANY path (USB here) and emits zero replies.
    rig.send("CAPI,*,SYS,STOP", 0);
    TEST_ASSERT_EQUAL_UINT32(0, rig.sink.sentCount);
    TEST_ASSERT_EQUAL_UINT32(1, rig.backend.estopCount);
    TEST_ASSERT_TRUE(rig.backend.lastStopLifter);
    TEST_ASSERT_TRUE(rig.backend.lastStopRotary);

    // Unicast SYS verbs on active path.
    rig.send("CAPI,PERI,SYS,STOP", 3);
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_UINT32(2, rig.backend.estopCount);

    rig.send("CAPI,PERI,SYS,SAVE", 3);
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_UINT32(1, rig.backend.saveCount);

    rig.send("CAPI,PERI,SYS,RESET", 3);
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_INT32(kAllItems, rig.backend.lastResetIdx);
    TEST_ASSERT_TRUE(rig.board.dirty());

    rig.send("CAPI,PERI,SYS,REBOOT", 3);
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_UINT32(1, rig.backend.rebootCount);
}

static void test_light_power_mode_and_random()
{
    Rig rig;
    rig.backend.state.lightMode = 4;  // Sith

    // Power off remembers mode 4 and switches to 1 (Off).
    rig.send("CAPI,PERI,LIGHT,POWER,0,0");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_INT8(1, rig.backend.lastLightMode);

    // Power on restores mode 4.
    rig.send("CAPI,PERI,LIGHT,POWER,0,1");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_INT8(4, rig.backend.lastLightMode);

    // Out-of-range mode -> ERR range.
    rig.send("CAPI,PERI,LIGHT,MODE,0,9");
    Reply err = rig.lastReply();
    TEST_ASSERT_EQUAL(ReplyKind::kError, err.kind);
    TEST_ASSERT_EQUAL(ErrorReason::kRange, err.reason);

    // Random mode picks from non-off list {0, 2, 3, 4, 5, 6, 7}; randVal=3 -> index 3 -> mode 4.
    rig.backend.randVal = 3;
    rig.send("CAPI,PERI,LIGHT,MODE,0,R");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_INT8(4, rig.backend.lastLightMode);
}

static void test_axis_moves_interlocks_and_stop()
{
    Rig rig;

    // Wizard incomplete -> interlock.
    rig.backend.state.wizardDone = false;
    rig.send("CAPI,PERI,AXIS,MOVE,0,100");
    TEST_ASSERT_EQUAL(ErrorReason::kInterlock, rig.lastReply().reason);
    rig.backend.state.wizardDone = true;

    // Safety failed -> stopped.
    rig.backend.state.safetyFailed = true;
    rig.send("CAPI,PERI,AXIS,MOVE,0,100");
    TEST_ASSERT_EQUAL(ErrorReason::kStopped, rig.lastReply().reason);
    rig.backend.state.safetyFailed = false;

    // Descent below safe spin height while rotary not at rest -> interlock.
    rig.backend.state.heightTicks = 360;
    rig.backend.state.rotaryMinHeight = 200;
    rig.backend.state.rotaryAtRest = false;
    rig.send("CAPI,PERI,AXIS,MOVE,0,20");
    TEST_ASSERT_EQUAL(ErrorReason::kInterlock, rig.lastReply().reason);

    // Raising while rotary not at rest is allowed.
    rig.send("CAPI,PERI,AXIS,MOVE,0,100,80");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_STRING(":PP100,80", rig.backend.lastMotion);

    // Rotary REL, VEL, HOME.
    rig.send("CAPI,PERI,AXIS,REL,1,-45");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_STRING(":PD-45", rig.backend.lastMotion);

    rig.send("CAPI,PERI,AXIS,VEL,1,-30");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_STRING(":PR-30", rig.backend.lastMotion);

    rig.send("CAPI,PERI,AXIS,HOME,0");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_STRING(":PH", rig.backend.lastMotion);

    rig.send("CAPI,PERI,AXIS,HOME,1");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_STRING(":PA0", rig.backend.lastMotion);

    // Disabled rotary -> managed (flag M).
    rig.backend.state.rotaryDisabled = true;
    rig.send("CAPI,PERI,AXIS,HOME,1");
    TEST_ASSERT_EQUAL(ErrorReason::kManaged, rig.lastReply().reason);

    // STOP on axis 0 stops only lifter.
    rig.send("CAPI,PERI,AXIS,STOP,0");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_TRUE(rig.backend.lastStopLifter);
    TEST_ASSERT_FALSE(rig.backend.lastStopRotary);
}

static void test_telem_fault_and_warning_flags()
{
    Rig rig;
    rig.backend.state.liftFault = true;
    rig.backend.state.safetyOk = false;

    rig.send("CAPI,PERI,TELEM,POLL?,6");
    Reply r6 = {};
    TEST_ASSERT_TRUE(parseReply(rig.sink.sent[0].text, rig.sink.sent[0].len, r6));
    TEST_ASSERT_EQUAL(ReplyKind::kVal, r6.kind);
    TEST_ASSERT_TRUE(r6.telemVal.flags.equals("F"));
    TEST_ASSERT_TRUE(r6.telemVal.value.equals("1"));

    rig.send("CAPI,PERI,TELEM,POLL?,8");
    Reply r8 = {};
    TEST_ASSERT_TRUE(parseReply(rig.sink.sent[0].text, rig.sink.sent[0].len, r8));
    TEST_ASSERT_TRUE(r8.telemVal.flags.equals("W"));
    TEST_ASSERT_TRUE(r8.telemVal.value.equals("pending"));
}

static void test_param_set_save_reset_and_validation()
{
    Rig rig;
    uint16_t startRev = rig.board.configRev();
    TEST_ASSERT_FALSE(rig.board.dirty());

    // Valid enum SET bumps config_rev and sets dirty.
    rig.send("CAPI,PERI,PARAM,SET,0,19:1");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_UINT8(1, rig.backend.params.motorType);
    TEST_ASSERT_TRUE(rig.board.dirty());
    TEST_ASSERT_EQUAL_UINT16(static_cast<uint16_t>(startRev + 1), rig.board.configRev());

    // Invalid enum value -> ERR range.
    rig.send("CAPI,PERI,PARAM,SET,7,extreme");
    TEST_ASSERT_EQUAL(ErrorReason::kRange, rig.lastReply().reason);

    // Out-of-bounds int -> ERR range.
    rig.send("CAPI,PERI,PARAM,SET,6,25");
    TEST_ASSERT_EQUAL(ErrorReason::kRange, rig.lastReply().reason);

    // Valid bool SET.
    rig.send("CAPI,PERI,PARAM,SET,1,1");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_TRUE(rig.backend.params.expertMode);

    // SAVE clears dirty.
    rig.send("CAPI,PERI,PARAM,SAVE");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_FALSE(rig.board.dirty());

    // RESET single param sets dirty.
    rig.send("CAPI,PERI,PARAM,RESET,2");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_EQUAL_INT32(2, rig.backend.lastResetIdx);
    TEST_ASSERT_TRUE(rig.board.dirty());
}

static void test_wifiap_v2_runtime_only()
{
    Rig rig;
    uint16_t startRev = rig.board.configRev();

    rig.send("CAPI,PERI,WIFIAP,STATUS?");
    Reply st = {};
    TEST_ASSERT_TRUE(parseReply(rig.sink.sent[0].text, rig.sink.sent[0].len, st));
    TEST_ASSERT_EQUAL(ReplyKind::kStat, st.kind);
    TEST_ASSERT_EQUAL(WifiApState::kOn, st.wifiAp.state);
    TEST_ASSERT_TRUE(st.wifiAp.ip.equals("192.168.4.1"));

    rig.send("CAPI,PERI,WIFIAP,OFF");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_FALSE(rig.backend.wifiAp.enabled);
    TEST_ASSERT_EQUAL_UINT16(startRev, rig.board.configRev());
    TEST_ASSERT_FALSE(rig.board.dirty());

    rig.send("CAPI,PERI,WIFIAP,ON");
    TEST_ASSERT_EQUAL(ReplyKind::kOk, rig.lastReply().kind);
    TEST_ASSERT_TRUE(rig.backend.wifiAp.enabled);
    TEST_ASSERT_EQUAL_UINT16(startRev, rig.board.configRev());
    TEST_ASSERT_FALSE(rig.board.dirty());
}

static void test_periscope_line_has_estop()
{
    TEST_ASSERT_TRUE(periscopeLineHasEstop(":PX"));
    TEST_ASSERT_TRUE(periscopeLineHasEstop(":PL5:PX"));
    TEST_ASSERT_TRUE(periscopeLineHasEstop(":PX:PH"));
    TEST_ASSERT_TRUE(periscopeLineHasEstop(":PP100:PX:PW2"));

    TEST_ASSERT_FALSE(periscopeLineHasEstop(nullptr));
    TEST_ASSERT_FALSE(periscopeLineHasEstop(""));
    TEST_ASSERT_FALSE(periscopeLineHasEstop(":PP100"));
    TEST_ASSERT_FALSE(periscopeLineHasEstop(":PX1"));
    TEST_ASSERT_FALSE(periscopeLineHasEstop(":PXA"));
    TEST_ASSERT_FALSE(periscopeLineHasEstop("CAPI,PERI,CAPS?"));
    TEST_ASSERT_FALSE(periscopeLineHasEstop("#PCONFIG"));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_board_link_rollcall_rollover_dedup_and_pacing);
    RUN_TEST(test_sys_and_silent_broadcast_stop);
    RUN_TEST(test_light_power_mode_and_random);
    RUN_TEST(test_axis_moves_interlocks_and_stop);
    RUN_TEST(test_telem_fault_and_warning_flags);
    RUN_TEST(test_param_set_save_reset_and_validation);
    RUN_TEST(test_wifiap_v2_runtime_only);
    RUN_TEST(test_periscope_line_has_estop);
    return UNITY_END();
}
