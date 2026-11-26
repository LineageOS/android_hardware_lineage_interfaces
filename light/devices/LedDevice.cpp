/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <devices/LedDevice.h>

#define LOG_TAG "LedDevice"

#include <Utils.h>

#include <android-base/logging.h>
#include <fstream>
#include <thread>

namespace aidl {
namespace android {
namespace hardware {
namespace light {

static const uint32_t kDefaultMaxBrightness = 255;

static const std::string kBaseLedsPath = "/sys/class/leds/";

static const std::string kBrightnessNode = "brightness";
static const std::string kMaxBrightnessNode = "max_brightness";

static const std::string kBreathNodes[] = {
        "breath",
        "blink",
};

static const std::string kBlinkNode = "blink";
static const std::string kStartIdxNode = "start_idx";
static const std::string kDutyPctsNode = "duty_pcts";
static const std::string kPauseLoNode = "pause_lo";
static const std::string kPauseHiNode = "pause_hi";
static const std::string kRampStepMsNode = "ramp_step_ms";

static const std::string kTriggerNode = "trigger";
static const std::string kDelayOffNode = "delay_off";
static const std::string kDelayOnNode = "delay_on";

static constexpr int kRampSteps = 8;
static constexpr int kRampMaxStepDurationMs = 50;

LedDevice::LedDevice(std::string name)
    : mName(name), mIdx(0), mBasePath(kBaseLedsPath + name + "/") {
    if (!readFromFile(mBasePath + kMaxBrightnessNode, mMaxBrightness)) {
        mMaxBrightness = kDefaultMaxBrightness;
    }

    for (const auto& node : kBreathNodes) {
        if (std::ifstream(mBasePath + node).good()) {
            mBreathNode = node;
            break;
        }
    }

    mSupportsTimedUpstream = false;
    std::ifstream triggerNode(mBasePath + kTriggerNode);
    if (triggerNode.good()) {
        std::string line;
        while (std::getline(triggerNode, line)) {
            if (line.find("timer") != std::string::npos) {
                mSupportsTimedUpstream = true;
                break;
            }
        }
    }

    mSupportsTimedQcom = std::ifstream(mBasePath + kBlinkNode).good() &&
                         std::ifstream(mBasePath + kStartIdxNode).good() &&
                         std::ifstream(mBasePath + kDutyPctsNode).good() &&
                         std::ifstream(mBasePath + kPauseLoNode).good() &&
                         std::ifstream(mBasePath + kPauseHiNode).good() &&
                         std::ifstream(mBasePath + kRampStepMsNode).good();
}

bool LedDevice::isOk() const {
    return std::ifstream(mBasePath + kBrightnessNode).good();
}

bool LedDevice::setState(const State& state) {
    LightMode mode = LightMode::STATIC;
    switch (state.effect.type) {
        case Effect::Type::FIXED:
            mode = LightMode::STATIC;
            break;
        case Effect::Type::HARDWARE:
            mode = LightMode::BREATH;
            break;
        case Effect::Type::TIMED:
            mode = LightMode::TIMED_QCOM;
            break;
    }

    uint32_t flashOnMs = 0, flashOffMs = 0;
    if (state.effect.type == Effect::Type::TIMED) {
        flashOnMs = state.effect.timed.onMs;
        flashOffMs = state.effect.timed.offMs;
    }

    switch (mode) {
        case LightMode::TIMED_QCOM:
            if (supportsMode(mode)) {
                break;
            }
            mode = LightMode::TIMED_UPSTREAM;
            FALLTHROUGH_INTENDED;
        case LightMode::TIMED_UPSTREAM:
            if (supportsMode(mode)) {
                break;
            }
            mode = LightMode::BREATH;
            FALLTHROUGH_INTENDED;
        case LightMode::BREATH:
            if (supportsMode(mode)) {
                break;
            }
            mode = LightMode::STATIC;
            FALLTHROUGH_INTENDED;
        case LightMode::STATIC:
            break;
    }

    return setBrightness(state.color.toBrightness(), mode, flashOnMs, flashOffMs);
}

std::string LedDevice::getName() const {
    return mName;
}

bool LedDevice::supportsMode(LightMode mode) const {
    switch (mode) {
        case LightMode::STATIC:
            return true;
        case LightMode::BREATH:
            return !mBreathNode.empty();
        case LightMode::TIMED_UPSTREAM:
            return mSupportsTimedUpstream;
        case LightMode::TIMED_QCOM:
            return mSupportsTimedQcom;
    }

    return false;
}

static std::string getScaledDutyPercent(uint8_t brightness) {
    std::string output;
    for (int i = 0; i < kRampSteps; i++) {
        if (i != 0) {
            output += ",";
        }
        output += std::to_string(i * 100 * brightness / (0xFF * kRampSteps));
    }
    return output;
}

bool LedDevice::setBrightness(uint8_t value, LightMode mode, uint32_t flashOnMs,
                              uint32_t flashOffMs, bool deferBlinkStart) {
    // Disable current blinking
    if (mode != LightMode::TIMED_QCOM && supportsMode(LightMode::TIMED_QCOM)) {
        writeToFile(mBasePath + kBlinkNode, 0);
    }
    if (mode != LightMode::TIMED_UPSTREAM && supportsMode(LightMode::TIMED_UPSTREAM)) {
        writeToFile(mBasePath + kTriggerNode, "none");
    }
    if (mode != LightMode::BREATH && supportsMode(LightMode::BREATH)) {
        writeToFile(mBasePath + kBrightnessNode, 0);
        writeToFile(mBasePath + mBreathNode, 0);
    }
    if (mode != LightMode::STATIC && supportsMode(LightMode::STATIC)) {
        writeToFile(mBasePath + kBrightnessNode, 0);
    }

    switch (mode) {
        case LightMode::TIMED_QCOM: {
            int32_t stepDuration = kRampMaxStepDurationMs;
            int32_t pauseLo = flashOffMs;
            int32_t pauseHi = flashOnMs - (stepDuration * kRampSteps * 2);

            if (pauseHi < 0) {
                stepDuration = flashOnMs / (kRampSteps * 2);
                pauseHi = 0;
            }

            return writeToFile(mBasePath + kStartIdxNode, mIdx * kRampSteps) &&
                   writeToFile(mBasePath + kDutyPctsNode, getScaledDutyPercent(value)) &&
                   writeToFile(mBasePath + kPauseLoNode, pauseLo) &&
                   writeToFile(mBasePath + kPauseHiNode, pauseHi) &&
                   writeToFile(mBasePath + kRampStepMsNode, stepDuration) &&
                   writeToFile(mBasePath + kBlinkNode, value > 0 ? 1 : 0);
            break;
        }
        case LightMode::TIMED_UPSTREAM: {
            bool ok = writeToFile(mBasePath + kTriggerNode, value > 0 ? "timer" : "none");
            if (ok && value > 0) {
                using namespace std::chrono_literals;
                auto retries = 20;
                while (retries--) {
                    std::this_thread::sleep_for(2ms);

                    // The timer toggles from the LED's current state, so park it off first:
                    // delay_on 0 turns it off and stops the blinking.
                    ok = writeToFile(mBasePath + kDelayOnNode, 0);
                    if (ok) break;
                }
                // The kernel takes the blink brightness from the current brightness, and keeps it
                // when the delay_off write turns the LED off again.
                ok = ok &&
                     writeToFile(mBasePath + kBrightnessNode,
                                 scaleBrightness(value, mMaxBrightness)) &&
                     writeToFile(mBasePath + kDelayOffNode, flashOffMs);
                if (ok && !deferBlinkStart) {
                    ok = startBlink(value, flashOnMs);
                }
            }
            return ok;
            break;
        }
        case LightMode::BREATH: {
            return writeToFile(mBasePath + kBrightnessNode,
                               scaleBrightness(value, mMaxBrightness)) &&
                   writeToFile(mBasePath + mBreathNode, value > 0 ? 1 : 0);
            break;
        }
        case LightMode::STATIC: {
            return writeToFile(mBasePath + kBrightnessNode, scaleBrightness(value, mMaxBrightness));
            break;
        }
        default: {
            LOG(ERROR) << "Unknown mode: " << mode;
            return false;
            break;
        }
    }
}

bool LedDevice::startBlink(uint8_t value, uint32_t flashOnMs) {
    return writeToFile(mBasePath + kDelayOnNode, flashOnMs) &&
           writeToFile(mBasePath + kBrightnessNode, scaleBrightness(value, mMaxBrightness));
}

void LedDevice::setIdx(int idx) {
    mIdx = idx;
}

void LedDevice::dump(int fd) const {
    dprintf(fd, "Name: %s", mName.c_str());
    dprintf(fd, ", index: %d", mIdx);
    dprintf(fd, ", is ok: %d", isOk());
    dprintf(fd, ", base path: %s", mBasePath.c_str());
    dprintf(fd, ", max brightness: %u", mMaxBrightness);
    dprintf(fd, ", supports breath: %d", supportsMode(LedDevice::LightMode::BREATH));
    dprintf(fd, ", supports timed upstream: %d",
            supportsMode(LedDevice::LightMode::TIMED_UPSTREAM));
    dprintf(fd, ", supports timed qcom: %d", supportsMode(LedDevice::LightMode::TIMED_QCOM));
    dprintf(fd, ", breath node: %s", mBreathNode.c_str());
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
