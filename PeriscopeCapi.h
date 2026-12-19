//-----------------------------------------------------------------------------------------------
// PeriscopeCapi — ESP32 glue wiring CapabilitiesAPI v0.5.0 (BoardLink + SYS, LIGHT, AXIS,
// TELEM, PARAM, WIFIAP v2, CMD with groups/flags/args) and WCB ESP-NOW mesh (WCB_Client)
// into R2UppitySpinnerV3.ino.
//
// Runs capiPoll() and WCB_Client::update() on Core 0 (eventLoopTask) so discovery, telemetry,
// parameters, and replies stay responsive even while Core 1 is blocked in seekToPosition(),
// rotateHome(), or calibrate().
//
// Serial2 (COMMAND_SERIAL) is receive-only on the stock Uppity Spinner PCB (PIN_TXD2 = 0),
// so CAPI lines arriving there are ignored as required by the spec.
//-----------------------------------------------------------------------------------------------
#pragma once

#include <Arduino.h>
#include <CapabilitiesAPI.h>
#include <capabilities/board_link.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <string.h>

#if defined(USE_WIFI) || defined(USE_WCB_MESH)
#include <esp_wifi.h>
#endif

#include "PeriscopeCapiLogic.h"
#include "PeriscopeCapiTables.h"

#ifndef CAPI_FIRMWARE
#if __has_include("capi_build_version.h")
#include "capi_build_version.h"
#endif
#ifndef CAPI_FIRMWARE_SUFFIX
#define CAPI_FIRMWARE_SUFFIX ""
#endif
#ifndef CAPI_FIRMWARE_DATE
#define CAPI_FIRMWARE_DATE ""
#endif
#define CAPI_FIRMWARE FIRMWARE_VERSION CAPI_FIRMWARE_SUFFIX
#endif

static_assert(sizeof(CAPI_FIRMWARE) - 1 <= capabilities::kMaxFirmwareLength,
              "CAPI_FIRMWARE exceeds CapabilitiesAPI 32-character limit");

#ifdef USE_WCB_MESH
#include <WCB_Client.h>

#if __has_include("wcb_secrets.h")
#include "wcb_secrets.h"
#define PERISCOPE_HAS_WCB_SECRETS 1
#else
#define PERISCOPE_HAS_WCB_SECRETS 0
#define WCB_MESH_OCT2      0x00
#define WCB_MESH_OCT3      0x00
#define WCB_MESH_PASSWORD  ""
#define WCB_MESH_QUANTITY  0
#define WCB_MESH_DEVICE_ID 0
#define WCB_MESH_CHANNEL   1
#endif

#ifndef WCB_MESH_CHANNEL
#define WCB_MESH_CHANNEL 1
#endif

static WCB_Client sWcbMesh(WCB_MESH_OCT2, WCB_MESH_OCT3, WCB_MESH_PASSWORD,
                           WCB_MESH_QUANTITY, WCB_MESH_DEVICE_ID);
static volatile bool sWcbMeshReady = false;
static uint32_t sLastMeshCapiSendMs = 0;
static const uint32_t kMeshCapiSendSpacingMs = 10;

struct MeshCapiLine
{
    uint8_t sender;
    uint8_t len;
    char line[capabilities::kRequestBufferSize];
};

static QueueHandle_t sMeshCapiQueue = nullptr;
static const UBaseType_t kMeshCapiQueueDepth = 8;
#else
#ifndef WCB_MESH_CHANNEL
#define WCB_MESH_CHANNEL 1
#endif
static bool wcbMeshIsReady() { return false; }
#endif  // USE_WCB_MESH

// Command queue shared between incoming non-CAPI WCB mesh commands and Core 0 AXIS moves.
struct MeshCmdLine
{
    char line[COMMAND_BUFFER_SIZE];
};
static QueueHandle_t sMeshCmdQueue = nullptr;
static const UBaseType_t kMeshCmdQueueDepth = 4;

// Pending Core 1 actions requested from Core 0 CAPI handlers (avoids I2C races on PCF8574).
static volatile int8_t sCapiPendingLightMode = -1;
static volatile int8_t sCapiOptimisticLightMode = -1;
static volatile bool sCapiPendingStopLifter = false;
static volatile bool sCapiPendingStopRotary = false;

// Non-blocking Core 0 timers.
static bool sCapiAbortClearPending = false;
static uint32_t sCapiAbortClearAtMs = 0;
static const uint32_t kCapiAbortHoldMs = 60;

static bool sCapiRebootPending = false;
static uint32_t sCapiRebootAtMs = 0;
static const uint32_t kCapiRebootDelayMs = 250;

// Saved boot SoftAP credentials so runtime WIFIAP,ON restores the configured AP.
static char sCapiBootApSsid[capabilities::kMaxWifiApSsidLength + 1] = {};
static char sCapiBootApPass[65] = {};

static void capiSetBootApCredentials(const String& ssid, const String& pass)
{
    strncpy(sCapiBootApSsid, ssid.c_str(), sizeof(sCapiBootApSsid) - 1);
    sCapiBootApSsid[sizeof(sCapiBootApSsid) - 1] = '\0';
    strncpy(sCapiBootApPass, pass.c_str(), sizeof(sCapiBootApPass) - 1);
    sCapiBootApPass[sizeof(sCapiBootApPass) - 1] = '\0';
}

static bool capiEnqueueMotionCommand(const char* cmd)
{
    if (cmd == nullptr || sMeshCmdQueue == nullptr)
        return false;
    MeshCmdLine item;
    strncpy(item.line, cmd, sizeof(item.line) - 1);
    item.line[sizeof(item.line) - 1] = '\0';
    return xQueueSend(sMeshCmdQueue, &item, 0) == pdTRUE;
}

static bool wcbMeshTakeCommand(char* out, size_t outSize)
{
    if (sMeshCmdQueue == nullptr || out == nullptr || outSize == 0)
        return false;
    MeshCmdLine item;
    if (xQueueReceive(sMeshCmdQueue, &item, 0) != pdTRUE)
        return false;
    strncpy(out, item.line, outSize - 1);
    out[outSize - 1] = '\0';
    return true;
}

#ifdef USE_WCB_MESH
// Runs on the WiFi task (ESP-NOW RX callback). Never calls Serial or blocks.
static void onMeshCommand(uint8_t senderID, const char* command)
{
    if (command == nullptr)
        return;

    size_t n = strlen(command);
    while (n > 0 && (command[n - 1] == '\r' || command[n - 1] == '\n'))
        n--;
    if (n == 0)
        return;

    if (capabilities::BoardLink::isCapi(command, n))
    {
        if (sMeshCapiQueue == nullptr || n > capabilities::kMaxRequestLength)
            return;
        MeshCapiLine item;
        item.sender = senderID;
        item.len = static_cast<uint8_t>(n);
        memcpy(item.line, command, n);
        item.line[n] = '\0';
        xQueueSend(sMeshCapiQueue, &item, 0);
        return;
    }

    if (n >= COMMAND_BUFFER_SIZE)
        n = COMMAND_BUFFER_SIZE - 1;
    MeshCmdLine cmd;
    memcpy(cmd.line, command, n);
    cmd.line[n] = '\0';
    if (periscopeLineHasEstop(cmd.line))
        sWebAbort = true;
    if (sMeshCmdQueue != nullptr)
        xQueueSend(sMeshCmdQueue, &cmd, 0);
}

static void wcbMeshBegin()
{
    if (WCB_MESH_QUANTITY == 0 || WCB_MESH_DEVICE_ID == 0)
    {
        Serial.println(F("WCB mesh: disabled (copy wcb_secrets.h.example to wcb_secrets.h)"));
        return;
    }

    sMeshCapiQueue = xQueueCreate(kMeshCapiQueueDepth, sizeof(MeshCapiLine));
    sWcbMesh.onCommand(onMeshCommand);
    sWcbMesh.setMeshChannel(WCB_MESH_CHANNEL);
    // Advertise identity via WDP so floor WCBs and controllers auto-join this peer
    // when WCB_MESH_DEVICE_ID is above WCB_MESH_QUANTITY.
    sWcbMesh.setIdentity("UppitySpinner", FIRMWARE_VERSION);
    if (!sWcbMesh.begin())
    {
        Serial.println(F("WCB mesh: begin() failed — CAPI stays on USB Serial only"));
        return;
    }
    // Keep modem sleep disabled even in WIFI_STA mode (SoftAP off at boot).
    esp_wifi_set_ps(WIFI_PS_NONE);
    sWcbMeshReady = true;
    Serial.printf("WCB mesh: active (device ID %d, channel %d)\n",
                  WCB_MESH_DEVICE_ID, WCB_MESH_CHANNEL);
}

static void wcbMeshUpdate()
{
    if (sWcbMeshReady)
        sWcbMesh.update();
}

static bool wcbMeshIsReady() { return sWcbMeshReady; }
#else
static void wcbMeshBegin() {}
static void wcbMeshUpdate() {}
#endif  // USE_WCB_MESH

// SPSC ring buffer filled by the USB UART RX callback and drained on Core 0 by capiPoll().
static SerialFifo sUsbCapiFifo;
static capabilities::LineReader sUsbCapiReader;

static void capiFeedUsb(char ch)
{
    sUsbCapiFifo.push(ch);
}

// =============================================================================
// Firmware backend bridging PeriscopeCapiLogic.h to R2UppitySpinnerV3.ino
// =============================================================================

class PeriscopeFirmwareBackend : public PeriscopeCapiBackend
{
public:
    void readState(PeriscopeStateSnapshot& out) override
    {
        out.heightPct = lifter.getLifterHeightPercent();
        out.heightTicks = lifter.getLifterPosition();
        out.lifterDistance = static_cast<int32_t>(sSettings.getLifterDistance());
        out.rotaryMinHeight = sLifterParameters.fRotaryMinHeight;
        out.rotaryDeg = lifter.rotaryMotorCurrentPosition();
        out.limitTop = lifter.lifterTopLimit();
        out.limitBot = lifter.lifterBottomLimit();
        out.limitRotHome = lifter.rotaryHomeLimit();
        out.liftFault = lifter.lifterMotorFault();
        out.rotFault = lifter.rotaryMotorFault();
        out.safetyOk = sSafetyManeuver;
        out.safetyFailed = sSafetyManeuverFailed;
        out.wizardDone = wizardComplete();
        out.calibrating = sCalibrating;
        out.holding = lifter.fLifterHolding;
        out.moveMode = lifter.fMoveMode;
        out.processing = sProcessing;
        out.rotarySpinning = lifter.isRotarySpinning();
        out.rotaryAtRest = lifter.isRotaryAtRest();
        out.rotaryDisabled = sSettings.fDisableRotary;
        int8_t optLight = sCapiOptimisticLightMode;
        int rawLight = (optLight >= 0) ? optLight : lifter.getLightShow();
        out.lightMode = (rawLight >= 0 && rawLight < kPeriscopeLightModeCount)
            ? static_cast<uint8_t>(rawLight)
            : PeriscopeLightHandler::kOffMode;
    }

    void readParams(PeriscopeParamsSnapshot& out) override
    {
        int dist = max(1, static_cast<int>(sSettings.getLifterDistance()));
        out.motorType = static_cast<uint8_t>(sLifterParameters.fMotorType);
        out.expertMode = sLifterParameters.fExpertMode;
        out.liftMinPwr = sLifterParameters.fLifterMinPower;
        out.liftBotPwr = sLifterParameters.fLifterMinSeekBotPower;
        out.rotMinPwr = sLifterParameters.fRotaryMinPower;
        out.safeSpinPct = sLifterParameters.fRotaryMinHeight * 100 / dist;
        out.driftPct = sLifterParameters.fDriftCorrectionPct;
        out.aggression = static_cast<uint8_t>(sLifterParameters.fAggressiveness);
        out.rotDisabled = sSettings.fDisableRotary;
        out.liftInverted = sSettings.fLifterInverted;
    }

    void readWifiAp(PeriscopeWifiApInfo& out) override
    {
        out.enabled = false;
        out.ssid[0] = '\0';
        out.ip[0] = '\0';
#ifdef USE_WIFI
        wifi_mode_t mode = WiFi.getMode();
        out.enabled = (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA);
        String ssid = out.enabled ? WiFi.softAPSSID() : String(sCapiBootApSsid);
        strncpy(out.ssid, ssid.c_str(), sizeof(out.ssid) - 1);
        out.ssid[sizeof(out.ssid) - 1] = '\0';
        if (out.enabled)
        {
            String ip = WiFi.softAPIP().toString();
            strncpy(out.ip, ip.c_str(), sizeof(out.ip) - 1);
            out.ip[sizeof(out.ip) - 1] = '\0';
        }
#endif
    }

    bool queueMotionCommand(const char* cmd) override
    {
        return capiEnqueueMotionCommand(cmd);
    }

    void emergencyStop(bool stopLifter, bool stopRotary) override
    {
        sWebAbort = true;
        sCalibrating = false;
        lifter.moveModeEnd();
#ifdef USE_WIFI_WEB
        sRescueOverrideExpiry = 0;
        if (stopLifter) sLifterJogExpiry = 0;
        if (stopRotary) sRotaryJogExpiry = 0;
#endif
        if (stopLifter) sCapiPendingStopLifter = true;
        if (stopRotary) sCapiPendingStopRotary = true;
        sCapiAbortClearPending = true;
        sCapiAbortClearAtMs = millis() + kCapiAbortHoldMs;
    }

    void requestLightMode(uint8_t mode) override
    {
        sCapiOptimisticLightMode = static_cast<int8_t>(mode);
        sCapiPendingLightMode = static_cast<int8_t>(mode);
    }

    uint32_t randomU32() override { return esp_random(); }

    bool applyParam(uint8_t index, int32_t intVal) override
    {
        switch (index)
        {
            case kParamMotorType:
                sLifterParameters.fMotorType = intVal;
                setMotorProfile(intVal);
                applyMotorProfileDefaults();
                return true;
            case kParamExpertMode:
                sLifterParameters.fExpertMode = (intVal != 0);
                return true;
            case kParamLiftMinPwr:
                sLifterParameters.fLifterMinPower = intVal;
                return true;
            case kParamLiftBotPwr:
                sLifterParameters.fLifterMinSeekBotPower = intVal;
                return true;
            case kParamRotMinPwr:
                sLifterParameters.fRotaryMinPower = intVal;
                return true;
            case kParamSafeSpinPct:
            {
                int dist = max(1, static_cast<int>(sSettings.getLifterDistance()));
                sLifterParameters.fRotaryMinHeight = intVal * dist / 100;
                return true;
            }
            case kParamDriftPct:
                sLifterParameters.fDriftCorrectionPct = intVal;
                return true;
            case kParamAggression:
                sLifterParameters.fAggressiveness = intVal;
                return true;
            case kParamRotDisabled:
                sSettings.fDisableRotary = (intVal != 0);
                return true;
            case kParamLiftInverted:
                sSettings.fLifterInverted = (intVal != 0);
                return true;
            default:
                return false;
        }
    }

    bool saveAllSettings() override
    {
        sLifterParameters.save();
        sUpdateSettings = true;  // sSettings.write() runs safely on Core 1 in loop()
        return true;
    }

    bool resetParam(uint8_t index) override
    {
        if (index == capabilities::kAllItems)
        {
            sLifterParameters.fMotorType = MOTOR_GREG_6_3_1;
            setMotorProfile(MOTOR_GREG_6_3_1);
            applyMotorProfileDefaults();
            sLifterParameters.fRotaryMinPower = DEFAULT_ROTARY_MINIMUM_POWER;
            sLifterParameters.fRotaryMinHeight = static_cast<int>(sSettings.getLifterDistance()) / 2;
            sLifterParameters.fDriftCorrectionPct = DEFAULT_DRIFT_CORRECTION_PCT;
            sLifterParameters.fAggressiveness = 1;
            sLifterParameters.fExpertMode = false;
            sSettings.fDisableRotary = false;
            sSettings.fLifterInverted = false;
            return true;
        }
        switch (index)
        {
            case kParamMotorType:
                return applyParam(kParamMotorType, MOTOR_GREG_6_3_1);
            case kParamExpertMode:
                return applyParam(kParamExpertMode, 0);
            case kParamLiftMinPwr:
                return applyParam(kParamLiftMinPwr, sMotor->fDefaultMinPower);
            case kParamLiftBotPwr:
                return applyParam(kParamLiftBotPwr, sMotor->fDefaultSeekBotPower);
            case kParamRotMinPwr:
                return applyParam(kParamRotMinPwr, DEFAULT_ROTARY_MINIMUM_POWER);
            case kParamSafeSpinPct:
                return applyParam(kParamSafeSpinPct, 50);
            case kParamDriftPct:
                return applyParam(kParamDriftPct, DEFAULT_DRIFT_CORRECTION_PCT);
            case kParamAggression:
                return applyParam(kParamAggression, 1);
            case kParamRotDisabled:
                return applyParam(kParamRotDisabled, 0);
            case kParamLiftInverted:
                return applyParam(kParamLiftInverted, 0);
            default:
                return false;
        }
    }

    void scheduleReboot() override
    {
        sCapiRebootPending = true;
        sCapiRebootAtMs = millis() + kCapiRebootDelayMs;
    }

    bool setWifiApRuntime(bool enabled) override
    {
#ifdef USE_WIFI
        if (!enabled)
        {
            wifiAccess.setEnabled(false);
            wifiActive = false;
            WiFi.softAPdisconnect(false);
            WiFi.mode(WIFI_STA);
            esp_wifi_set_ps(WIFI_PS_NONE);
            return true;
        }
        if (sCapiBootApSsid[0] == '\0')
            return false;
        // Leave wifiAccess.setEnabled() false so Core 1's animate() cannot race Core 0 here.
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP(sCapiBootApSsid, sCapiBootApPass, WCB_MESH_CHANNEL);
        wifi_config_t ap_config;
        if (esp_wifi_get_config(WIFI_IF_AP, &ap_config) == ESP_OK)
        {
            ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
            ap_config.ap.pmf_cfg.required = false;
            esp_wifi_set_config(WIFI_IF_AP, &ap_config);
        }
        esp_wifi_set_ps(WIFI_PS_NONE);
#ifdef USE_WIFI_WEB
        webServer.wifiConnected(wifiAccess);  // idempotent (guarded by fStarted)
#endif
        wifiActive = true;
        return true;
#else
        (void)enabled;
        return false;
#endif
    }
};

class PeriscopeFirmwareCapiSink : public capabilities::BoardLinkSink
{
public:
    uint32_t nowMs() override { return millis(); }

    uint16_t rollCallDelay() override
    {
        return static_cast<uint16_t>(esp_random() % (capabilities::BoardLink::kMaxRollCallDelayMs + 1));
    }

    bool canSend(uint8_t origin) override
    {
        if (origin == 0)
            return Serial.availableForWrite() >= static_cast<int>(capabilities::kReplyBufferSize + 2);
#ifdef USE_WCB_MESH
        return sWcbMeshReady &&
               static_cast<uint32_t>(millis() - sLastMeshCapiSendMs) >= kMeshCapiSendSpacingMs;
#else
        return false;
#endif
    }

    void send(uint8_t origin, const char* line, size_t size) override
    {
        if (origin == 0)
        {
            if (size > capabilities::kMaxReplyLength)
                return;
            char buf[capabilities::kReplyBufferSize + 2];
            memcpy(buf, line, size);
            buf[size] = '\r';
            buf[size + 1] = '\n';
            Serial.write(reinterpret_cast<const uint8_t*>(buf), size + 2);
            return;
        }
#ifdef USE_WCB_MESH
        sLastMeshCapiSendMs = millis();
        if (!sWcbMeshReady || size > capabilities::kMaxReplyLength)
            return;
        char buf[capabilities::kReplyBufferSize];
        memcpy(buf, line, size);
        buf[size] = '\0';
        sWcbMesh.send(origin, buf);
#endif
    }
};

static PeriscopeFirmwareBackend sCapiBackend;
static PeriscopeCommandHandler sPeriscopeCommands;
static PeriscopeSystemHandler sCapiSystem(sCapiBackend);
static PeriscopeLightHandler sCapiLights(sCapiBackend);
static PeriscopeAxisHandler sCapiAxes(sCapiBackend);
static PeriscopeTelemHandler sCapiTelem(sCapiBackend);
static PeriscopeParamHandler sCapiParams(sCapiBackend);
#ifdef USE_WIFI
static PeriscopeWifiApHandler sCapiWifiAp(sCapiBackend);
#endif
static PeriscopeFirmwareCapiSink sCapiSink;
static capabilities::BoardLink* sCapiLink = nullptr;

static void capiSetup()
{
    if (sMeshCmdQueue == nullptr)
        sMeshCmdQueue = xQueueCreate(kMeshCmdQueueDepth, sizeof(MeshCmdLine));

    static const uint8_t kFlags =
#ifdef USE_OTA
        capabilities::kOtaFlag |
#endif
#ifdef USE_WIFI
        capabilities::kWifiApFlag |
#endif
        0;
    static const capabilities::BoardDescription kDescription = {
        CAPI_BOARD_ID,
        CAPI_BOARD_NAME,
        CAPI_BOARD_TYPE,
        CAPI_FIRMWARE,
        CAPI_FIRMWARE_DATE,
        CAPI_DESCRIPTION,
        kFlags,
        CAPI_COMMAND_PREFIXES,
    };
    // config_rev isn't stored across reboots, so start at a random value (docs/model.md).
    static capabilities::Board sBoard(kDescription, nullptr, &sPeriscopeCommands,
                                      static_cast<uint16_t>(esp_random() & 0xFFFF));
    sBoard.setSystemHandler(&sCapiSystem);
    sBoard.setLightHandler(&sCapiLights);
    sBoard.setAxisHandler(&sCapiAxes);
    sBoard.setTelemHandler(&sCapiTelem);
    sBoard.setParamHandler(&sCapiParams);
#ifdef USE_WIFI
    sBoard.setWifiApHandler(&sCapiWifiAp);
#endif
    static capabilities::BoardLink sLink(sBoard, sCapiSink);
    sCapiLink = &sLink;
    Serial.printf("CAPI: board=%s firmware=%s date=%s\n",
                  CAPI_BOARD_ID, CAPI_FIRMWARE, CAPI_FIRMWARE_DATE);
}

// Called from loop() on Core 1 so I2C writes (PCF8574 light kit / motor stop) stay on one core.
static void capiServiceCore1()
{
    int8_t lightMode = sCapiPendingLightMode;
    if (lightMode >= 0)
    {
        sCapiPendingLightMode = -1;
        lifter.setLightShow(lightMode);
        sCapiOptimisticLightMode = -1;
    }
    if (sCapiPendingStopLifter)
    {
        sCapiPendingStopLifter = false;
        lifter.lifterMotorStop();
    }
    if (sCapiPendingStopRotary)
    {
        sCapiPendingStopRotary = false;
        lifter.rotaryMotorStop();
    }
}

// Called from eventLoopTask() on Core 0.
static void capiPoll()
{
    wcbMeshUpdate();

    uint32_t now = millis();
    if (sCapiAbortClearPending && static_cast<int32_t>(now - sCapiAbortClearAtMs) >= 0)
    {
        sCapiAbortClearPending = false;
        sWebAbort = false;
    }

    if (sCapiLink != nullptr)
    {
#ifdef USE_WCB_MESH
        if (sMeshCapiQueue != nullptr)
        {
            MeshCapiLine item;
            while (xQueueReceive(sMeshCapiQueue, &item, 0) == pdTRUE)
                sCapiLink->handle(item.line, item.len, item.sender);
        }
#endif

        while (sUsbCapiFifo.available())
        {
            int ch = sUsbCapiFifo.read();
            if (ch < 0)
                break;
            if (sUsbCapiReader.feed(static_cast<char>(ch)))
                sCapiLink->handle(sUsbCapiReader.line(), sUsbCapiReader.size(), 0);
        }

        sCapiLink->poll();
    }

    if (sCapiRebootPending && static_cast<int32_t>(now - sCapiRebootAtMs) >= 0 &&
        (sCapiLink == nullptr || !sCapiLink->replying()))
    {
        sCapiRebootPending = false;
        reboot();
    }
}
