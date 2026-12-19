//-----------------------------------------------------------------------------------------------
// PeriscopeCapiLogic — hardware-free CapabilitiesAPI v0.5.0 handlers for the Uppity Spinner
// periscope (SYS v1, LIGHT v1, AXIS v1, TELEM v1, PARAM v1, WIFIAP v2).
//
// All handlers talk to an abstract PeriscopeCapiBackend so every validation path, safety
// interlock, formatting rule, and edge case can be unit-tested natively without Arduino.
//-----------------------------------------------------------------------------------------------
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "PeriscopeCapiTables.h"
#include "capabilities/board.h"
#include "capabilities/text.h"

// Scans a trimmed command line for a complete ":PX" ESTOP token:
// exact ":PX", trailing ":PX", or ":PX:" inside a chain, without matching ":PX1".
inline bool periscopeLineHasEstop(const char* line)
{
    if (line == nullptr)
        return false;
    const char* p = line;
    while ((p = strstr(p, ":PX")) != nullptr)
    {
        char next = p[3];
        if (next == '\0' || next == ':')
            return true;
        p += 3;
    }
    return false;
}

struct PeriscopeStateSnapshot
{
    int32_t heightPct = 0;
    int32_t heightTicks = 0;
    int32_t lifterDistance = 0;
    int32_t rotaryMinHeight = 0;
    int32_t rotaryDeg = 0;
    bool limitTop = false;
    bool limitBot = false;
    bool limitRotHome = false;
    bool liftFault = false;
    bool rotFault = false;
    bool safetyOk = false;
    bool safetyFailed = false;
    bool wizardDone = false;
    bool calibrating = false;
    bool holding = false;
    bool moveMode = false;
    bool processing = false;
    bool rotarySpinning = false;
    bool rotaryAtRest = false;
    bool rotaryDisabled = false;
    uint8_t lightMode = 1;  // 0..7 (1 = Off)
};

struct PeriscopeParamsSnapshot
{
    uint8_t motorType = 0;     // 0=6.3:1, 1=19:1, 2=IA-Parts
    bool expertMode = false;
    int32_t liftMinPwr = 65;
    int32_t liftBotPwr = 40;
    int32_t rotMinPwr = 40;
    int32_t safeSpinPct = 50;
    int32_t driftPct = 0;
    uint8_t aggression = 1;    // 0=gentle, 1=medium, 2=aggressive
    bool rotDisabled = false;
    bool liftInverted = false;
};

struct PeriscopeWifiApInfo
{
    bool enabled = false;
    char ssid[capabilities::kMaxWifiApSsidLength + 1] = {};
    char ip[capabilities::kMaxWifiApIpLength + 1] = {};
};

enum PeriscopeParamIndex : uint8_t
{
    kParamMotorType = 0,
    kParamExpertMode = 1,
    kParamLiftMinPwr = 2,
    kParamLiftBotPwr = 3,
    kParamRotMinPwr = 4,
    kParamSafeSpinPct = 5,
    kParamDriftPct = 6,
    kParamAggression = 7,
    kParamRotDisabled = 8,
    kParamLiftInverted = 9,
    kPeriscopeParamCount = 10,
};

class PeriscopeCapiBackend
{
public:
    virtual void readState(PeriscopeStateSnapshot& out) = 0;
    virtual void readParams(PeriscopeParamsSnapshot& out) = 0;
    virtual void readWifiAp(PeriscopeWifiApInfo& out) = 0;
    virtual bool queueMotionCommand(const char* cmd) = 0;
    virtual void emergencyStop(bool stopLifter, bool stopRotary) = 0;
    virtual void requestLightMode(uint8_t mode) = 0;
    virtual uint32_t randomU32() = 0;
    virtual bool applyParam(uint8_t index, int32_t intVal) = 0;
    virtual bool saveAllSettings() = 0;
    virtual bool resetParam(uint8_t index) = 0;
    virtual void scheduleReboot() = 0;
    virtual bool setWifiApRuntime(bool enabled) = 0;

protected:
    ~PeriscopeCapiBackend() {}
};

// =============================================================================
// SYS v1
// =============================================================================

class PeriscopeSystemHandler : public capabilities::SystemHandler
{
public:
    explicit PeriscopeSystemHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    capabilities::Result stopBoard() override
    {
        backend_.emergencyStop(true, true);
        return capabilities::Result::success();
    }

    capabilities::Result saveBoard() override
    {
        return backend_.saveAllSettings()
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kStorage);
    }

    capabilities::Result resetBoard() override
    {
        return backend_.resetParam(capabilities::kAllItems)
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kStorage);
    }

    capabilities::Result rebootBoard() override
    {
        backend_.scheduleReboot();
        return capabilities::Result::success();
    }

private:
    PeriscopeCapiBackend& backend_;
};

// =============================================================================
// LIGHT v1 — 1 zone: ABC parallel light kit (modes 0..7, 1 = Off)
// =============================================================================

class PeriscopeLightHandler : public capabilities::LightHandler
{
public:
    static const uint8_t kOffMode = 1;
    static const uint8_t kDefaultOnMode = 6;  // Dagobah

    explicit PeriscopeLightHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    uint8_t lightCount() override { return 1; }

    void lightRecord(uint8_t index, capabilities::LightRecord& record) override
    {
        (void)index;
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        uint8_t mode = st.lightMode < kPeriscopeLightModeCount ? st.lightMode : kOffMode;
        record.group = capabilities::Span::of("Head/Periscope");
        record.flags = capabilities::Span::of("PMR");
        record.state = (mode == kOffMode)
            ? capabilities::LightState::kOff
            : capabilities::LightState::kOn;
        record.hasBrightness = false;
        record.brightness = 0;
        record.hasColor = false;
        record.color = 0;
        record.hasMode = true;
        record.mode = mode;
        record.modeCount = kPeriscopeLightModeCount;
        record.label = capabilities::Span::of("Periscope Lights");
    }

    capabilities::Span lightModeName(uint8_t index, uint8_t modeIndex) override
    {
        (void)index;
        if (modeIndex >= kPeriscopeLightModeCount)
            return capabilities::Span();
        return capabilities::Span::of(kPeriscopeLightModes[modeIndex]);
    }

    capabilities::Result setLightPower(uint8_t index, bool on) override
    {
        (void)index;
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        uint8_t cur = st.lightMode < kPeriscopeLightModeCount ? st.lightMode : kOffMode;
        if (!on)
        {
            if (cur != kOffMode)
                lastNonOffMode_ = cur;
            backend_.requestLightMode(kOffMode);
        }
        else if (cur == kOffMode)
        {
            backend_.requestLightMode(lastNonOffMode_);
        }
        return capabilities::Result::success();
    }

    capabilities::Result setLightMode(uint8_t index, uint8_t modeIndex, bool random) override
    {
        (void)index;
        static const uint8_t kNonOffModes[] = { 0, 2, 3, 4, 5, 6, 7 };
        uint8_t chosen = modeIndex;
        if (random)
        {
            chosen = kNonOffModes[backend_.randomU32() % 7u];
        }
        else if (chosen >= kPeriscopeLightModeCount)
        {
            return capabilities::Result::failure(capabilities::ErrorReason::kRange);
        }
        if (chosen != kOffMode)
            lastNonOffMode_ = chosen;
        backend_.requestLightMode(chosen);
        return capabilities::Result::success();
    }

private:
    PeriscopeCapiBackend& backend_;
    uint8_t lastNonOffMode_ = kDefaultOnMode;
};

// =============================================================================
// AXIS v1 — 2 axes: 0 = Lifter (%), 1 = Rotary (deg)
// =============================================================================

class PeriscopeAxisHandler : public capabilities::AxisHandler
{
public:
    static const uint8_t kAxisLifter = 0;
    static const uint8_t kAxisRotary = 1;

    explicit PeriscopeAxisHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    uint8_t axisCount() override { return 2; }

    void axisRecord(uint8_t index, capabilities::AxisRecord& record) override
    {
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        record.group = capabilities::Span::of("Head/Periscope");

        if (index == kAxisLifter)
        {
            record.flags = capabilities::Span::of("H");
            record.unit = capabilities::AxisUnit::kPercent;
            record.min = 0;
            record.max = 100;
            record.hasPos = st.safetyOk && !st.safetyFailed;
            record.pos = st.heightPct;
            if (st.liftFault || st.safetyFailed)
                record.state = capabilities::AxisState::kFault;
            else if (!st.wizardDone)
                record.state = capabilities::AxisState::kUnhomed;
            else if (st.calibrating || st.moveMode || st.processing)
                record.state = capabilities::AxisState::kMoving;
            else if (st.holding)
                record.state = capabilities::AxisState::kHeld;
            else
                record.state = capabilities::AxisState::kIdle;
            record.label = capabilities::Span::of("Periscope Lifter");
            return;
        }

        // Axis 1: Rotary
        record.flags = capabilities::Span::of(st.rotaryDisabled ? "M" : "HRVW");
        record.unit = capabilities::AxisUnit::kDegrees;
        record.min = 0;
        record.max = 359;
        record.hasPos = !st.rotaryDisabled && st.safetyOk && !st.safetyFailed;
        record.pos = st.rotaryDeg;
        if (st.rotFault || st.safetyFailed)
            record.state = capabilities::AxisState::kFault;
        else if (!st.wizardDone || !st.safetyOk)
            record.state = capabilities::AxisState::kUnhomed;
        else if (st.rotarySpinning)
            record.state = capabilities::AxisState::kSpinning;
        else
            record.state = capabilities::AxisState::kIdle;
        record.label = capabilities::Span::of("Periscope Rotary");
    }

    capabilities::Result moveAxis(uint8_t index, int32_t target, bool hasSpeed,
                                  uint8_t speed) override
    {
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        if (!st.wizardDone)
            return capabilities::Result::failure(capabilities::ErrorReason::kInterlock);
        if (st.safetyFailed)
            return capabilities::Result::failure(capabilities::ErrorReason::kStopped);

        char cmd[32];
        if (index == kAxisLifter)
        {
            if (st.lifterDistance > 0 && !st.rotaryDisabled && !st.rotaryAtRest &&
                st.heightTicks > st.rotaryMinHeight)
            {
                int64_t targetTicks =
                    (static_cast<int64_t>(target) * st.lifterDistance) / 100;
                if (targetTicks <= st.rotaryMinHeight)
                    return capabilities::Result::failure(capabilities::ErrorReason::kInterlock);
            }
            if (hasSpeed)
                snprintf(cmd, sizeof(cmd), ":PP%ld,%u", static_cast<long>(target),
                         static_cast<unsigned>(speed));
            else
                snprintf(cmd, sizeof(cmd), ":PP%ld", static_cast<long>(target));
            return enqueue(cmd);
        }

        if (hasSpeed)
            snprintf(cmd, sizeof(cmd), ":PA%ld,%u", static_cast<long>(target),
                     static_cast<unsigned>(speed));
        else
            snprintf(cmd, sizeof(cmd), ":PA%ld", static_cast<long>(target));
        return enqueue(cmd);
    }

    capabilities::Result moveAxisRel(uint8_t index, int32_t delta, bool hasSpeed,
                                     uint8_t speed) override
    {
        (void)index;
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        if (!st.wizardDone)
            return capabilities::Result::failure(capabilities::ErrorReason::kInterlock);
        if (st.safetyFailed)
            return capabilities::Result::failure(capabilities::ErrorReason::kStopped);

        char cmd[32];
        if (hasSpeed)
            snprintf(cmd, sizeof(cmd), ":PD%ld,%u", static_cast<long>(delta),
                     static_cast<unsigned>(speed));
        else
            snprintf(cmd, sizeof(cmd), ":PD%ld", static_cast<long>(delta));
        return enqueue(cmd);
    }

    capabilities::Result setAxisVelocity(uint8_t index, int8_t speed) override
    {
        (void)index;
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        if (!st.wizardDone)
            return capabilities::Result::failure(capabilities::ErrorReason::kInterlock);
        if (st.safetyFailed)
            return capabilities::Result::failure(capabilities::ErrorReason::kStopped);

        char cmd[24];
        snprintf(cmd, sizeof(cmd), ":PR%d", static_cast<int>(speed));
        return enqueue(cmd);
    }

    capabilities::Result homeAxis(uint8_t index) override
    {
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        if (!st.wizardDone)
            return capabilities::Result::failure(capabilities::ErrorReason::kInterlock);
        if (index == kAxisRotary)
        {
            if (st.rotaryDisabled)
                return capabilities::Result::failure(capabilities::ErrorReason::kManaged);
            return enqueue(":PA0");
        }
        return enqueue(":PH");
    }

    capabilities::Result stopAxis(uint8_t index) override
    {
        bool stopLifter = (index == kAxisLifter || index == capabilities::kAllItems);
        bool stopRotary = (index == kAxisRotary || index == capabilities::kAllItems);
        backend_.emergencyStop(stopLifter, stopRotary);
        return capabilities::Result::success();
    }

private:
    capabilities::Result enqueue(const char* cmd)
    {
        return backend_.queueMotionCommand(cmd)
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kStopped);
    }

    PeriscopeCapiBackend& backend_;
};

// =============================================================================
// TELEM v1 — 11 read-only live status/fault channels
// =============================================================================

class PeriscopeTelemHandler : public capabilities::TelemHandler
{
public:
    static const uint8_t kChannelCount = 11;

    explicit PeriscopeTelemHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    uint8_t telemCount() override { return kChannelCount; }

    void telemRecord(uint8_t index, capabilities::TelemRecord& record) override
    {
        PeriscopeStateSnapshot st;
        backend_.readState(st);
        record.unit = capabilities::Span::of("");
        record.flags = capabilities::Span::of("");

        switch (index)
        {
            case 0:
                setMeta(record, "Head/Periscope", "height", capabilities::TelemType::kInt, "%", "Lifter Height");
                record.value = fmtInt(st.heightPct);
                break;
            case 1:
                setMeta(record, "Head/Periscope", "height_ticks", capabilities::TelemType::kInt, "ticks", "Lifter Encoder");
                record.value = fmtInt(st.heightTicks);
                break;
            case 2:
                setMeta(record, "Head/Periscope", "rotary_deg", capabilities::TelemType::kInt, "deg", "Rotary Angle");
                record.value = fmtInt(st.rotaryDeg);
                break;
            case 3:
                setMeta(record, "Head/Switches", "limit_top", capabilities::TelemType::kBool, "", "Top Limit");
                record.value = capabilities::Span::of(st.limitTop ? "1" : "0");
                break;
            case 4:
                setMeta(record, "Head/Switches", "limit_bot", capabilities::TelemType::kBool, "", "Bottom Limit");
                record.value = capabilities::Span::of(st.limitBot ? "1" : "0");
                break;
            case 5:
                setMeta(record, "Head/Switches", "limit_rot", capabilities::TelemType::kBool, "", "Rotary Home Limit");
                record.value = capabilities::Span::of(st.limitRotHome ? "1" : "0");
                break;
            case 6:
                setMeta(record, "Head/Motors", "lift_fault", capabilities::TelemType::kBool, "", "Lifter Fault");
                record.flags = capabilities::Span::of(st.liftFault ? "F" : "");
                record.value = capabilities::Span::of(st.liftFault ? "1" : "0");
                break;
            case 7:
                setMeta(record, "Head/Motors", "rot_fault", capabilities::TelemType::kBool, "", "Rotary Fault");
                record.flags = capabilities::Span::of(st.rotFault ? "F" : "");
                record.value = capabilities::Span::of(st.rotFault ? "1" : "0");
                break;
            case 8:
                setMeta(record, "Head/Safety", "safety", capabilities::TelemType::kStr, "", "Safety State");
                if (st.safetyFailed)
                {
                    record.flags = capabilities::Span::of("F");
                    record.value = capabilities::Span::of("fault");
                }
                else if (!st.wizardDone)
                {
                    record.flags = capabilities::Span::of("W");
                    record.value = capabilities::Span::of("wizard");
                }
                else if (st.safetyOk)
                {
                    record.value = capabilities::Span::of("ok");
                }
                else
                {
                    record.flags = capabilities::Span::of("W");
                    record.value = capabilities::Span::of("pending");
                }
                break;
            case 9:
                setMeta(record, "Head/Periscope", "holding", capabilities::TelemType::kBool, "", "Position Hold");
                record.value = capabilities::Span::of(st.holding ? "1" : "0");
                break;
            case 10:
            default:
                setMeta(record, "Head/Periscope", "random_mode", capabilities::TelemType::kBool, "", "Random Mode");
                record.value = capabilities::Span::of(st.moveMode ? "1" : "0");
                break;
        }
    }

private:
    static void setMeta(capabilities::TelemRecord& r, const char* group, const char* key,
                        capabilities::TelemType type, const char* unit, const char* label)
    {
        r.group = capabilities::Span::of(group);
        r.key = capabilities::Span::of(key);
        r.type = type;
        r.unit = capabilities::Span::of(unit);
        r.label = capabilities::Span::of(label);
    }

    capabilities::Span fmtInt(int32_t v)
    {
        snprintf(valBuf_, sizeof(valBuf_), "%ld", static_cast<long>(v));
        return capabilities::Span::of(valBuf_);
    }

    PeriscopeCapiBackend& backend_;
    char valBuf_[capabilities::kMaxTelemValueLength + 1] = {};
};

// =============================================================================
// PARAM v1 — 10 typed remote configuration parameters
// =============================================================================

class PeriscopeParamHandler : public capabilities::ParamHandler
{
public:
    explicit PeriscopeParamHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    uint8_t paramCount() override { return kPeriscopeParamCount; }

    void paramRecord(uint8_t index, capabilities::ParamRecord& record) override
    {
        PeriscopeParamsSnapshot p;
        backend_.readParams(p);
        record.hasMin = false;
        record.min = 0;
        record.hasMax = false;
        record.max = 0;
        record.optCount = 0;
        record.flags = capabilities::Span::of("");

        switch (index)
        {
            case kParamMotorType:
                setMeta(record, "Motor", "motor_type", capabilities::ParamType::kEnum, "AB", "Motor Profile");
                record.optCount = kPeriscopeMotorOptionCount;
                record.value = capabilities::Span::of(
                    p.motorType < kPeriscopeMotorOptionCount ? kPeriscopeMotorOptions[p.motorType] : kPeriscopeMotorOptions[0]);
                break;
            case kParamExpertMode:
                setMeta(record, "Motor", "expert_mode", capabilities::ParamType::kBool, "A", "Expert Mode 19:1");
                record.value = capabilities::Span::of(p.expertMode ? "1" : "0");
                break;
            case kParamLiftMinPwr:
                setIntMeta(record, "Motor", "lift_min_pwr", "", 0, 100, "Lifter Min Power");
                record.value = fmtInt(p.liftMinPwr);
                break;
            case kParamLiftBotPwr:
                setIntMeta(record, "Motor", "lift_bot_pwr", "", 0, 100, "Seek Bottom Power");
                record.value = fmtInt(p.liftBotPwr);
                break;
            case kParamRotMinPwr:
                setIntMeta(record, "Motor", "rot_min_pwr", "", 0, 100, "Rotary Min Power");
                record.value = fmtInt(p.rotMinPwr);
                break;
            case kParamSafeSpinPct:
                setIntMeta(record, "Safety", "safe_spin_pct", "", 0, 100, "Safe Spin Height");
                record.value = fmtInt(p.safeSpinPct);
                break;
            case kParamDriftPct:
                setIntMeta(record, "Safety", "drift_pct", "", 0, 20, "Drift Correction");
                record.value = fmtInt(p.driftPct);
                break;
            case kParamAggression:
                setMeta(record, "Auto", "aggression", capabilities::ParamType::kEnum, "", "Random Aggression");
                record.optCount = kPeriscopeAggressionOptionCount;
                record.value = capabilities::Span::of(
                    p.aggression < kPeriscopeAggressionOptionCount ? kPeriscopeAggressionOptions[p.aggression] : kPeriscopeAggressionOptions[1]);
                break;
            case kParamRotDisabled:
                setMeta(record, "Safety", "rot_disabled", capabilities::ParamType::kBool, "AB", "Disable Rotary");
                record.value = capabilities::Span::of(p.rotDisabled ? "1" : "0");
                break;
            case kParamLiftInverted:
            default:
                setMeta(record, "Motor", "lift_inverted", capabilities::ParamType::kBool, "AB", "Invert Lifter");
                record.value = capabilities::Span::of(p.liftInverted ? "1" : "0");
                break;
        }
    }

    capabilities::Span paramOption(uint8_t index, uint8_t optIndex) override
    {
        if (index == kParamMotorType && optIndex < kPeriscopeMotorOptionCount)
            return capabilities::Span::of(kPeriscopeMotorOptions[optIndex]);
        if (index == kParamAggression && optIndex < kPeriscopeAggressionOptionCount)
            return capabilities::Span::of(kPeriscopeAggressionOptions[optIndex]);
        return capabilities::Span();
    }

    capabilities::Result setParam(uint8_t index, capabilities::Span value) override
    {
        int32_t intVal = 0;
        switch (index)
        {
            case kParamMotorType:
                if (!findOption(kPeriscopeMotorOptions, kPeriscopeMotorOptionCount, value, intVal))
                    return capabilities::Result::failure(capabilities::ErrorReason::kRange);
                break;
            case kParamAggression:
                if (!findOption(kPeriscopeAggressionOptions, kPeriscopeAggressionOptionCount, value, intVal))
                    return capabilities::Result::failure(capabilities::ErrorReason::kRange);
                break;
            case kParamExpertMode:
            case kParamRotDisabled:
            case kParamLiftInverted:
                if (value.equals("0"))
                    intVal = 0;
                else if (value.equals("1"))
                    intVal = 1;
                else
                    return capabilities::Result::failure(capabilities::ErrorReason::kRange);
                break;
            case kParamDriftPct:
                if (capabilities::parseSignedDecimal(value, 0, 20, intVal) != capabilities::NumberStatus::kOk)
                    return capabilities::Result::failure(capabilities::ErrorReason::kRange);
                break;
            case kParamLiftMinPwr:
            case kParamLiftBotPwr:
            case kParamRotMinPwr:
            case kParamSafeSpinPct:
                if (capabilities::parseSignedDecimal(value, 0, 100, intVal) != capabilities::NumberStatus::kOk)
                    return capabilities::Result::failure(capabilities::ErrorReason::kRange);
                break;
            default:
                return capabilities::Result::failure(capabilities::ErrorReason::kIndex);
        }
        return backend_.applyParam(index, intVal)
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kStorage);
    }

    capabilities::Result saveParams() override
    {
        return backend_.saveAllSettings()
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kStorage);
    }

    capabilities::Result resetParams(uint8_t index) override
    {
        return backend_.resetParam(index)
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kIndex);
    }

private:
    static void setMeta(capabilities::ParamRecord& r, const char* group, const char* key,
                        capabilities::ParamType type, const char* flags, const char* label)
    {
        r.group = capabilities::Span::of(group);
        r.key = capabilities::Span::of(key);
        r.type = type;
        r.flags = capabilities::Span::of(flags);
        r.label = capabilities::Span::of(label);
    }

    static void setIntMeta(capabilities::ParamRecord& r, const char* group, const char* key,
                           const char* flags, int32_t minV, int32_t maxV, const char* label)
    {
        setMeta(r, group, key, capabilities::ParamType::kInt, flags, label);
        r.hasMin = true;
        r.min = minV;
        r.hasMax = true;
        r.max = maxV;
    }

    static bool findOption(const char* const* opts, uint8_t count, capabilities::Span val,
                           int32_t& outIndex)
    {
        for (uint8_t i = 0; i < count; i++)
        {
            if (val.equals(opts[i]))
            {
                outIndex = static_cast<int32_t>(i);
                return true;
            }
        }
        return false;
    }

    capabilities::Span fmtInt(int32_t v)
    {
        snprintf(valBuf_, sizeof(valBuf_), "%ld", static_cast<long>(v));
        return capabilities::Span::of(valBuf_);
    }

    PeriscopeCapiBackend& backend_;
    char valBuf_[capabilities::kMaxParamValueLength + 1] = {};
};

// =============================================================================
// WIFIAP v2 — runtime status and ON/OFF control (non-persistent)
// =============================================================================

class PeriscopeWifiApHandler : public capabilities::WifiApHandler
{
public:
    explicit PeriscopeWifiApHandler(PeriscopeCapiBackend& backend) : backend_(backend) {}

    void wifiApStatus(capabilities::WifiApStatus& status) override
    {
        backend_.readWifiAp(info_);
        status.state = info_.enabled
            ? capabilities::WifiApState::kOn
            : capabilities::WifiApState::kOff;
        status.ssid = capabilities::Span::of(info_.ssid);
        status.ip = capabilities::Span::of(info_.ip);
    }

    capabilities::Result setWifiApEnabled(bool enabled) override
    {
        return backend_.setWifiApRuntime(enabled)
            ? capabilities::Result::success()
            : capabilities::Result::failure(capabilities::ErrorReason::kReadonly);
    }

private:
    PeriscopeCapiBackend& backend_;
    PeriscopeWifiApInfo info_;
};
