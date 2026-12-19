//-----------------------------------------------------------------------------------------------
// PeriscopeCapiTables — identity, light modes, parameter options, and command table for
// the Uppity Spinner periscope CapabilitiesAPI (v0.5.0) responder.
//
// Hardware-free so test/test_capi_tables can verify every constant, option, and command
// entry against the CapabilitiesAPI v0.5.0 spec limits (docs/model.md).
//-----------------------------------------------------------------------------------------------
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "capabilities/board.h"

#define CAPI_BOARD_ID         "PERI"
#define CAPI_BOARD_NAME       "Uppity Spinner"
#define CAPI_BOARD_TYPE       "ESP32"
#define CAPI_DESCRIPTION      "Periscope lifter, rotary head, and light kit controller."
// Space-separated command prefixes reported in CAPS,PREFIX discovery lines.
// Longest-prefix matching routes :P* here (beating ASTRO's ':') and #P* here
// (without clashing with ASTRO's '#AP' or BODY's 'BD:').
#define CAPI_COMMAND_PREFIXES ":P #P"

// Named modes for the ABC parallel light kit (indices 0..7 match kLightKit_*).
static const char* const kPeriscopeLightModes[] = {
    "Full Cycle",    // 0
    "Off",           // 1
    "Obi Wan",       // 2
    "Yoda",          // 3
    "Sith",          // 4
    "Search Light",  // 5
    "Dagobah",       // 6
    "Sparkle",       // 7
};
static const uint8_t kPeriscopeLightModeCount =
    static_cast<uint8_t>(sizeof(kPeriscopeLightModes) / sizeof(kPeriscopeLightModes[0]));

// Enum options for PARAM v1 parameters.
static const char* const kPeriscopeMotorOptions[] = {
    "6.3:1",
    "19:1",
    "ia_parts",
};
static const uint8_t kPeriscopeMotorOptionCount =
    static_cast<uint8_t>(sizeof(kPeriscopeMotorOptions) / sizeof(kPeriscopeMotorOptions[0]));

static const char* const kPeriscopeAggressionOptions[] = {
    "gentle",
    "medium",
    "aggressive",
};
static const uint8_t kPeriscopeAggressionOptionCount =
    static_cast<uint8_t>(sizeof(kPeriscopeAggressionOptions) / sizeof(kPeriscopeAggressionOptions[0]));

struct PeriscopeCapiArg
{
    const char* name;
    capabilities::ArgType type;
    const char* flags;
    bool hasMin;
    int32_t min;
    bool hasMax;
    int32_t max;
    const char* defaultValue;
    const char* detail;
};

struct PeriscopeCapiCommand
{
    const char* command;
    const char* group;
    const char* flags;
    const char* description;
    const PeriscopeCapiArg* args;
    uint8_t argCount;
};

// Argument descriptor arrays for template commands (CMD,ARG).
static const PeriscopeCapiArg kArgsLiftHeight[] = {
    { "height", capabilities::ArgType::kInt, "", true, 0, true, 100, "100", "%" },
};
static const PeriscopeCapiArg kArgsRotAbs[] = {
    { "deg", capabilities::ArgType::kInt, "", true, 0, true, 359, "0", "deg" },
};
static const PeriscopeCapiArg kArgsRotRel[] = {
    { "deg", capabilities::ArgType::kInt, "", true, -360, true, 360, "90", "deg" },
};
static const PeriscopeCapiArg kArgsRotVel[] = {
    { "speed", capabilities::ArgType::kInt, "", true, -100, true, 100, "30", "%" },
};
static const PeriscopeCapiArg kArgsSeq[] = {
    { "seq", capabilities::ArgType::kInt, "", true, 0, true, 99, "1", "" },
};
static const PeriscopeCapiArg kArgsWait[] = {
    { "sec", capabilities::ArgType::kInt, "", true, 1, true, 60, "5", "s" },
};
static const PeriscopeCapiArg kArgsLightMode[] = {
    { "mode", capabilities::ArgType::kInt, "", true, 0, true, 7, "6", "" },
};
static const PeriscopeCapiArg kArgsAggression[] = {
    { "level", capabilities::ArgType::kInt, "", true, 0, true, 2, "1", "" },
};

// 40 grouped commands exposed via CMD,LIST? (well under Amidala's 64-command cap).
// Flags: A = admin/config, D = destructive/confirm, T = template with CMD,ARG entries.
// Note: CAPI CMD,REC forbids commas inside `command`, so ":PP{height},{speed}" is
// handled via AXIS,MOVE,0,<target>,<speed> (and remains routable via the :P prefix).
static const PeriscopeCapiCommand kPeriscopeCapiCommands[] = {
    // Periscope/Lifter (7)
    { ":PH",                 "Periscope/Lifter", "",   "Home: raise to safe height, home rotary, lights off, lower", nullptr, 0 },
    { ":PX",                 "Periscope/Lifter", "",   "Emergency stop: abort any active motion immediately", nullptr, 0 },
    { ":PP100",              "Periscope/Lifter", "",   "Raise lifter to 100%", nullptr, 0 },
    { ":PP50",               "Periscope/Lifter", "",   "Move lifter to 50%", nullptr, 0 },
    { ":PP0",                "Periscope/Lifter", "",   "Lower lifter to 0%", nullptr, 0 },
    { ":PPR",                "Periscope/Lifter", "",   "Move lifter to a random height", nullptr, 0 },
    { ":PP{height}",         "Periscope/Lifter", "T",  "Move lifter to height %", kArgsLiftHeight, 1 },

    // Periscope/Rotary (12)
    { ":PA0",                "Periscope/Rotary", "",   "Rotate head to 0 deg (home)", nullptr, 0 },
    { ":PA90",               "Periscope/Rotary", "",   "Rotate head to 90 deg", nullptr, 0 },
    { ":PA180",              "Periscope/Rotary", "",   "Rotate head to 180 deg", nullptr, 0 },
    { ":PA270",              "Periscope/Rotary", "",   "Rotate head to 270 deg", nullptr, 0 },
    { ":PAR",                "Periscope/Rotary", "",   "Rotate head to a random angle", nullptr, 0 },
    { ":PA{deg}",            "Periscope/Rotary", "T",  "Rotate head to absolute angle (0-359 deg)", kArgsRotAbs, 1 },
    { ":PD{deg}",            "Periscope/Rotary", "T",  "Rotate head by relative degrees (+ CCW, - CW)", kArgsRotRel, 1 },
    { ":PDR",                "Periscope/Rotary", "",   "Rotate head by a random relative angle", nullptr, 0 },
    { ":PR30",               "Periscope/Rotary", "",   "Spin continuously CCW at 30%", nullptr, 0 },
    { ":PR-30",              "Periscope/Rotary", "",   "Spin continuously CW at 30%", nullptr, 0 },
    { ":PR0",                "Periscope/Rotary", "",   "Stop continuous spin and home rotary", nullptr, 0 },
    { ":PR{speed}",          "Periscope/Rotary", "T",  "Spin continuously at speed (-100..100%)", kArgsRotVel, 1 },

    // Periscope/Auto (6)
    { ":PM",                 "Periscope/Auto",   "",   "Start safe random auto-move (default aggressiveness)", nullptr, 0 },
    { ":PMG",                "Periscope/Auto",   "",   "Start random auto-move (gentle)", nullptr, 0 },
    { ":PMM",                "Periscope/Auto",   "",   "Start random auto-move (medium)", nullptr, 0 },
    { ":PMA",                "Periscope/Auto",   "",   "Start random auto-move (aggressive)", nullptr, 0 },
    { ":PS{seq}",            "Periscope/Auto",   "T",  "Play stored sequence", kArgsSeq, 1 },
    { ":PW{sec}",            "Periscope/Auto",   "T",  "Wait seconds inside a command chain", kArgsWait, 1 },

    // Periscope/Lights (6)
    { ":PL{mode}",           "Periscope/Lights", "T",  "Set light kit mode (0-7)", kArgsLightMode, 1 },
    { ":PLR",                "Periscope/Lights", "",   "Light kit: random non-off mode", nullptr, 0 },
    { ":PL1",                "Periscope/Lights", "",   "Light kit mode 1: Off", nullptr, 0 },
    { ":PL5",                "Periscope/Lights", "",   "Light kit mode 5: Search Light", nullptr, 0 },
    { ":PL6",                "Periscope/Lights", "",   "Light kit mode 6: Dagobah", nullptr, 0 },
    { ":PL7",                "Periscope/Lights", "",   "Light kit mode 7: Sparkle", nullptr, 0 },

    // Periscope/Admin (9)
    { "#PSC",                "Periscope/Admin",  "AD", "Run lifter calibration", nullptr, 0 },
    { "#PCONFIG",            "Periscope/Admin",  "A",  "Print full configuration", nullptr, 0 },
    { "#PSTATUS",            "Periscope/Admin",  "A",  "Print WiFi and status info", nullptr, 0 },
    { "#PAGGRESSION{level}", "Periscope/Admin",  "AT", "Set default random aggressiveness (0=Gentle, 1=Medium, 2=Aggressive)", kArgsAggression, 1 },
    { "#PWIFI0",             "Periscope/Admin",  "A",  "Disable WiFi and reboot", nullptr, 0 },
    { "#PWIFI1",             "Periscope/Admin",  "A",  "Enable WiFi and reboot", nullptr, 0 },
    { "#PRESTART",           "Periscope/Admin",  "AD", "Reboot periscope controller", nullptr, 0 },
    { "#PZERO",              "Periscope/Admin",  "AD", "Clear all stored sequences", nullptr, 0 },
    { "#PFACTORY",           "Periscope/Admin",  "AD", "Factory reset all preferences and sequences", nullptr, 0 },
};

static const size_t kPeriscopeCapiCommandCount =
    sizeof(kPeriscopeCapiCommands) / sizeof(kPeriscopeCapiCommands[0]);

class PeriscopeCommandHandler : public capabilities::CommandHandler
{
public:
    uint8_t commandCount() override { return static_cast<uint8_t>(kPeriscopeCapiCommandCount); }

    void commandRecord(uint8_t index, capabilities::CommandRecord& record,
                       capabilities::Span& description) override
    {
        const PeriscopeCapiCommand& c = kPeriscopeCapiCommands[index];
        record.index = index;
        record.hasDuration = false;
        record.durationMs = 0;
        record.command = capabilities::Span::of(c.command);
        record.group = capabilities::Span::of(c.group);
        record.flags = capabilities::Span::of(c.flags);
        description = capabilities::Span::of(c.description);
    }

    uint8_t commandArgCount(uint8_t index) override
    {
        return index < kPeriscopeCapiCommandCount ? kPeriscopeCapiCommands[index].argCount : 0;
    }

    void commandArg(uint8_t index, uint8_t argIndex, capabilities::CommandArgRecord& arg) override
    {
        if (index >= kPeriscopeCapiCommandCount)
            return;
        const PeriscopeCapiCommand& c = kPeriscopeCapiCommands[index];
        if (argIndex >= c.argCount || c.args == nullptr)
            return;
        const PeriscopeCapiArg& a = c.args[argIndex];
        arg.name = capabilities::Span::of(a.name);
        arg.type = a.type;
        arg.flags = capabilities::Span::of(a.flags);
        arg.hasMin = a.hasMin;
        arg.min = a.min;
        arg.hasMax = a.hasMax;
        arg.max = a.max;
        arg.defaultValue = capabilities::Span::of(a.defaultValue);
        arg.detail = capabilities::Span::of(a.detail);
    }
};
