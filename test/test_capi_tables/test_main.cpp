// Validates PeriscopeCapiTables.h and PeriscopeCapiLogic.h against CapabilitiesAPI v0.5.0
// field and wire limits, ensuring every reply line parses back with a valid checksum.
#include <unity.h>
#include <string.h>

#include "PeriscopeCapiLogic.h"
#include "PeriscopeCapiTables.h"
#include "capabilities/board.h"
#include "capabilities/reply.h"
#include "capabilities/text.h"

using namespace capabilities;

class StubBackend : public PeriscopeCapiBackend
{
public:
    PeriscopeStateSnapshot state = {};
    PeriscopeParamsSnapshot params = {};
    PeriscopeWifiApInfo wifiAp = {};

    StubBackend()
    {
        state.heightPct = 50;
        state.heightTicks = 225;
        state.lifterDistance = 450;
        state.rotaryMinHeight = 200;
        state.rotaryDeg = 90;
        state.safetyOk = true;
        state.wizardDone = true;
        state.lightMode = 6;
        wifiAp.enabled = true;
        strcpy(wifiAp.ssid, "R2Uppity-AABB");
        strcpy(wifiAp.ip, "192.168.4.1");
    }

    void readState(PeriscopeStateSnapshot& out) override { out = state; }
    void readParams(PeriscopeParamsSnapshot& out) override { out = params; }
    void readWifiAp(PeriscopeWifiApInfo& out) override { out = wifiAp; }
    bool queueMotionCommand(const char*) override { return true; }
    void emergencyStop(bool, bool) override {}
    void requestLightMode(uint8_t) override {}
    uint32_t randomU32() override { return 0; }
    bool applyParam(uint8_t, int32_t) override { return true; }
    bool saveAllSettings() override { return true; }
    bool resetParam(uint8_t) override { return true; }
    void scheduleReboot() override {}
    bool setWifiApRuntime(bool) override { return true; }
};

void setUp() {}
void tearDown() {}

static void test_identity_and_tables_are_valid()
{
    TEST_ASSERT_TRUE(isValidBoardId(Span::of(CAPI_BOARD_ID)));
    TEST_ASSERT_TRUE(isValidText(Span::of(CAPI_BOARD_NAME), 1, kMaxNameLength));
    TEST_ASSERT_TRUE(isValidText(Span::of(CAPI_BOARD_TYPE), 1, kMaxBoardTypeLength));
    TEST_ASSERT_TRUE(isPrintable(CAPI_DESCRIPTION, strlen(CAPI_DESCRIPTION)));
    TEST_ASSERT_TRUE(strlen(CAPI_DESCRIPTION) <= kMaxDescriptionLength);

    // Light mode labels
    TEST_ASSERT_EQUAL_UINT8(8, kPeriscopeLightModeCount);
    for (uint8_t i = 0; i < kPeriscopeLightModeCount; i++)
        TEST_ASSERT_TRUE_MESSAGE(isValidLabel(Span::of(kPeriscopeLightModes[i])), kPeriscopeLightModes[i]);

    // Param enum options
    for (uint8_t i = 0; i < kPeriscopeMotorOptionCount; i++)
        TEST_ASSERT_TRUE(isValidText(Span::of(kPeriscopeMotorOptions[i]), 1, kMaxParamValueLength));
    for (uint8_t i = 0; i < kPeriscopeAggressionOptionCount; i++)
        TEST_ASSERT_TRUE(isValidText(Span::of(kPeriscopeAggressionOptions[i]), 1, kMaxParamValueLength));
}

static void test_command_prefixes_are_valid()
{
    const char* p = CAPI_COMMAND_PREFIXES;
    uint8_t count = 0;
    bool sawColonP = false;
    bool sawHashP = false;
    while (*p)
    {
        const char* end = strchr(p, ' ');
        size_t len = end ? static_cast<size_t>(end - p) : strlen(p);
        Span prefix = Span::of(p, len);
        TEST_ASSERT_TRUE(isValidPrefix(prefix));
        if (prefix.equals(":P")) sawColonP = true;
        if (prefix.equals("#P")) sawHashP = true;
        count++;
        p += len;
        if (*p == ' ') p++;
    }
    TEST_ASSERT_EQUAL_UINT8(2, count);
    TEST_ASSERT_TRUE(count <= kMaxPrefixes);
    TEST_ASSERT_TRUE(sawColonP);
    TEST_ASSERT_TRUE(sawHashP);
}

static void test_command_entries_groups_flags_and_args_are_valid()
{
    TEST_ASSERT_EQUAL(40u, kPeriscopeCapiCommandCount);
    TEST_ASSERT_TRUE(kPeriscopeCapiCommandCount <= 64u);
    TEST_ASSERT_TRUE(kPeriscopeCapiCommandCount <= kMaxIndex + 1);

    for (size_t i = 0; i < kPeriscopeCapiCommandCount; i++)
    {
        const PeriscopeCapiCommand& c = kPeriscopeCapiCommands[i];
        Span cmd = Span::of(c.command);
        Span grp = Span::of(c.group);
        Span flg = Span::of(c.flags);
        Span desc = Span::of(c.description);

        TEST_ASSERT_TRUE_MESSAGE(isValidText(cmd, 1, kMaxCommandLength), c.command);
        TEST_ASSERT_TRUE_MESSAGE(isValidGroup(grp), c.group);
        TEST_ASSERT_TRUE_MESSAGE(isValidFlags(flg), c.flags);
        TEST_ASSERT_TRUE_MESSAGE(isPrintable(desc.data, desc.size) && desc.size <= kMaxDescriptionLength,
                                 c.description);

        // Template flag T matches argCount > 0.
        TEST_ASSERT_EQUAL_MESSAGE(flg.contains('T'), c.argCount > 0, c.command);
        for (uint8_t a = 0; a < c.argCount; a++)
        {
            const PeriscopeCapiArg& arg = c.args[a];
            TEST_ASSERT_TRUE_MESSAGE(isValidKey(Span::of(arg.name)), arg.name);
            TEST_ASSERT_TRUE(isValidFlags(Span::of(arg.flags)));
            TEST_ASSERT_TRUE(isValidText(Span::of(arg.defaultValue), 0, kMaxArgDefaultLength));
            TEST_ASSERT_TRUE(isValidText(Span::of(arg.detail), 0, kMaxArgDetailLength));
        }

        for (size_t j = i + 1; j < kPeriscopeCapiCommandCount; j++)
            TEST_ASSERT_TRUE_MESSAGE(strcmp(c.command, kPeriscopeCapiCommands[j].command) != 0,
                                     c.command);
    }
}

static uint8_t checkFullReply(Board& board, const char* req, bool expectRollCall)
{
    char out[kReplyBufferSize];
    uint8_t lines = 0;
    size_t reqLen = strlen(req);
    for (uint8_t idx = 0;; idx++)
    {
        Answer a = board.answer(req, reqLen, idx, out, sizeof(out));
        TEST_ASSERT_TRUE_MESSAGE(a.length > 0, req);
        TEST_ASSERT_TRUE_MESSAGE(a.length <= kMaxReplyLength, req);
        TEST_ASSERT_EQUAL(expectRollCall && idx == 0, a.rollCall);

        Reply reply = {};
        TEST_ASSERT_TRUE_MESSAGE(parseReply(out, a.length, reply), out);
        TEST_ASSERT_TRUE_MESSAGE(reply.board.equals(CAPI_BOARD_ID), out);

        lines++;
        if (!a.more || idx == 255)
            break;
    }
    return lines;
}

static void test_all_v050_board_replies_parse_and_fit_limits()
{
    static const BoardDescription desc = {
        CAPI_BOARD_ID,
        CAPI_BOARD_NAME,
        CAPI_BOARD_TYPE,
        "3.5.3+gabc1234",
        "2026-12-19",
        CAPI_DESCRIPTION,
        kOtaFlag | kWifiApFlag,
        CAPI_COMMAND_PREFIXES,
    };
    StubBackend backend;
    PeriscopeCommandHandler cmd;
    PeriscopeSystemHandler sys(backend);
    PeriscopeLightHandler light(backend);
    PeriscopeAxisHandler axis(backend);
    PeriscopeTelemHandler telem(backend);
    PeriscopeParamHandler param(backend);
    PeriscopeWifiApHandler wifiAp(backend);

    Board board(desc, nullptr, &cmd, 42);
    board.setSystemHandler(&sys);
    board.setLightHandler(&light);
    board.setAxisHandler(&axis);
    board.setTelemHandler(&telem);
    board.setParamHandler(&param);
    board.setWifiApHandler(&wifiAp);

    // WHO?
    TEST_ASSERT_EQUAL_UINT8(1, checkFullReply(board, "CAPI,*,WHO?,1", true));

    // CAPS?: HDR + DESC + CMD + SYS + LIGHT + AXIS + TELEM + PARAM + WIFIAP(v2) + OTA + 2 PREFIX + END = 13
    // Verify no duplicate CAP,WIFIAP,1 flag line.
    uint8_t wifiApCaps = 0;
    char out[kReplyBufferSize];
    uint8_t capsLines = 0;
    for (uint8_t idx = 0;; idx++)
    {
        Answer a = board.answer("CAPI,PERI,CAPS?", 15, idx, out, sizeof(out));
        TEST_ASSERT_TRUE(a.length > 0 && a.length <= kMaxReplyLength);
        Reply r = {};
        TEST_ASSERT_TRUE_MESSAGE(parseReply(out, a.length, r), out);
        if (r.kind == ReplyKind::kCapability && r.entry.name.equals("WIFIAP"))
        {
            wifiApCaps++;
            TEST_ASSERT_EQUAL_UINT8(2, r.entry.version);
        }
        capsLines++;
        if (!a.more) break;
    }
    TEST_ASSERT_EQUAL_UINT8(13, capsLines);
    TEST_ASSERT_EQUAL_UINT8(1, wifiApCaps);

    // CMD,LIST?: count each command's REC + args + DESC + final END.
    size_t expectedCmdLines = 1;
    for (size_t i = 0; i < kPeriscopeCapiCommandCount; i++)
        expectedCmdLines += 1 + kPeriscopeCapiCommands[i].argCount + 1;
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expectedCmdLines),
                            checkFullReply(board, "CAPI,PERI,CMD,LIST?", false));

    TEST_ASSERT_EQUAL_UINT8(2, checkFullReply(board, "CAPI,PERI,LIGHT,LIST?", false));
    TEST_ASSERT_EQUAL_UINT8(9, checkFullReply(board, "CAPI,PERI,LIGHT,MODES?,0", false));
    TEST_ASSERT_EQUAL_UINT8(3, checkFullReply(board, "CAPI,PERI,AXIS,LIST?", false));
    TEST_ASSERT_EQUAL_UINT8(12, checkFullReply(board, "CAPI,PERI,TELEM,LIST?", false));
    TEST_ASSERT_EQUAL_UINT8(12, checkFullReply(board, "CAPI,PERI,TELEM,POLL?", false));
    TEST_ASSERT_EQUAL_UINT8(11, checkFullReply(board, "CAPI,PERI,PARAM,LIST?", false));
    TEST_ASSERT_EQUAL_UINT8(4, checkFullReply(board, "CAPI,PERI,PARAM,OPTS?,0", false));
    TEST_ASSERT_EQUAL_UINT8(4, checkFullReply(board, "CAPI,PERI,PARAM,OPTS?,7", false));
    TEST_ASSERT_EQUAL_UINT8(2, checkFullReply(board, "CAPI,PERI,WIFIAP,STATUS?", false));

    // Unsupported capability (SERVO) -> ERR unknown
    const char* servoReq = "CAPI,PERI,SERVO,LIST?";
    Answer badCap = board.answer(servoReq, strlen(servoReq), 0, out, sizeof(out));
    TEST_ASSERT_FALSE(badCap.more);
    Reply r = {};
    TEST_ASSERT_TRUE(parseReply(out, badCap.length, r));
    TEST_ASSERT_EQUAL(ReplyKind::kError, r.kind);
    TEST_ASSERT_EQUAL(ErrorReason::kUnknown, r.reason);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_identity_and_tables_are_valid);
    RUN_TEST(test_command_prefixes_are_valid);
    RUN_TEST(test_command_entries_groups_flags_and_args_are_valid);
    RUN_TEST(test_all_v050_board_replies_parse_and_fit_limits);
    return UNITY_END();
}
