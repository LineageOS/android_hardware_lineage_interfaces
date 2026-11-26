/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <devices/RgbLedDevice.h>

#define LOG_TAG "RgbLedDevice"

#include <Utils.h>

#include <android-base/logging.h>

#include <algorithm>
#include <utility>

namespace aidl {
namespace android {
namespace hardware {
namespace light {

RgbLedDevice::RgbLedDevice(LedDevice red, LedDevice green, LedDevice blue, std::string rgbSyncNode)
    : mRed(red), mGreen(green), mBlue(blue), mRgbSyncNode(rgbSyncNode), mRoles(Role::NONE) {
    if (mRed.isOk()) {
        mRoles |= Role::RED;
    }
    if (mGreen.isOk()) {
        mRoles |= Role::GREEN;
    }
    if (mBlue.isOk()) {
        mRoles |= Role::BLUE;
    }
    mRed.setIdx(0);
    mGreen.setIdx(1);
    mBlue.setIdx(2);
}

bool RgbLedDevice::isOk() const {
    return mRoles != Role::NONE;
}

bool RgbLedDevice::setState(const State& state) {
    bool rc = true;

    if (mRoles == Role::NONE) {
        LOG(ERROR) << "No LEDs found";
        return false;
    }

    LedDevice::LightMode mode = LedDevice::LightMode::STATIC;
    switch (state.effect.type) {
        case Effect::Type::FIXED:
            mode = LedDevice::LightMode::STATIC;
            break;
        case Effect::Type::HARDWARE:
            mode = LedDevice::LightMode::BREATH;
            break;
        case Effect::Type::TIMED:
            mode = LedDevice::LightMode::TIMED_QCOM;
            break;
    }

    uint32_t flashOnMs = 0, flashOffMs = 0;
    if (state.effect.type == Effect::Type::TIMED) {
        flashOnMs = state.effect.timed.onMs;
        flashOffMs = state.effect.timed.offMs;
    }

    switch (mode) {
        case LedDevice::LightMode::TIMED_QCOM:
            if (supportsMode(mode)) {
                break;
            }
            mode = LedDevice::LightMode::TIMED_UPSTREAM;
            FALLTHROUGH_INTENDED;
        case LedDevice::LightMode::TIMED_UPSTREAM:
            if (supportsMode(mode)) {
                break;
            }
            mode = LedDevice::LightMode::BREATH;
            FALLTHROUGH_INTENDED;
        case LedDevice::LightMode::BREATH:
            if (supportsMode(mode)) {
                break;
            }
            mode = LedDevice::LightMode::STATIC;
            FALLTHROUGH_INTENDED;
        case LedDevice::LightMode::STATIC:
            break;
    }

    if (mode == LedDevice::LightMode::TIMED_QCOM && supportsRgbSync()) {
        rc &= writeToFile(mRgbSyncNode, 0);
    }

    uint8_t red = 0, green = 0, blue = 0;
    if (mRoles == Role::ALL) {
        Color color = state.color;
#ifdef SNAP_RGB_TO_PURE
        if (uint8_t mx = std::max({color.red, color.green, color.blue})) {
            color.red = color.red * 2 >= mx ? 0xFF : 0;
            color.green = color.green * 2 >= mx ? 0xFF : 0;
            color.blue = color.blue * 2 >= mx ? 0xFF : 0;
        }
#endif
        red = color.red;
        green = color.green;
        blue = color.blue;
    } else if (mRoles == Role::RED) {
        // Check if we have only one LED
        red = state.color.toBrightness();
    } else if (mRoles == Role::GREEN) {
        green = state.color.toBrightness();
    } else if (mRoles == Role::BLUE) {
        blue = state.color.toBrightness();
    } else {
        // We only have two LEDs, blend the missing color in the other two
        if ((mRoles & Role::RED) == Role::NONE) {
            blue = (state.color.blue + state.color.red) / 2;
            green = (state.color.green + state.color.red) / 2;
        } else if ((mRoles & Role::GREEN) == Role::NONE) {
            red = (state.color.red + state.color.green) / 2;
            blue = (state.color.blue + state.color.green) / 2;
        } else if ((mRoles & Role::BLUE) == Role::NONE) {
            red = (state.color.red + state.color.blue) / 2;
            green = (state.color.green + state.color.blue) / 2;
        }
    }

    // With the timer trigger every LED blinks on its own timer: prepare all of them first and
    // start them back to back, so that they stay in phase and show the mixed color.
    const bool deferStart = mode == LedDevice::LightMode::TIMED_UPSTREAM;
    const std::pair<LedDevice*, uint8_t> leds[] = {{&mRed, red}, {&mGreen, green}, {&mBlue, blue}};
    for (const auto& [led, value] : leds) {
        if (led->isOk()) {
            rc &= led->setBrightness(value, mode, flashOnMs, flashOffMs, deferStart);
        }
    }
    if (deferStart) {
        for (const auto& [led, value] : leds) {
            if (led->isOk() && value > 0) {
                rc &= led->startBlink(value, flashOnMs);
            }
        }
    }

    if (mode == LedDevice::LightMode::TIMED_QCOM && supportsRgbSync()) {
        rc &= writeToFile(mRgbSyncNode, 1);
    }

    return rc;
}

void RgbLedDevice::dump(int fd) const {
    dprintf(fd, "Is ok: %d", isOk());
    dprintf(fd, ", supports breath: %d", supportsMode(LedDevice::LightMode::BREATH));
    dprintf(fd, ", supports timed upstream: %d",
            supportsMode(LedDevice::LightMode::TIMED_UPSTREAM));
    dprintf(fd, ", supports timed qcom: %d", supportsMode(LedDevice::LightMode::TIMED_QCOM));
    dprintf(fd, ", supports RGB sync: %d", supportsRgbSync());
    dprintf(fd, ", roles:");
    if (mRoles != Role::NONE) {
        if (mRoles & Role::RED) {
            dprintf(fd, "\nRed: ");
            mRed.dump(fd);
        }
        if (mRoles & Role::GREEN) {
            dprintf(fd, "\nGreen: ");
            mGreen.dump(fd);
        }
        if (mRoles & Role::BLUE) {
            dprintf(fd, "\nBlue: ");
            mBlue.dump(fd);
        }
    } else {
        dprintf(fd, " None");
    }
}

bool RgbLedDevice::supportsMode(LedDevice::LightMode mode) const {
    return (!mRed.isOk() || mRed.supportsMode(mode)) &&
           (!mGreen.isOk() || mGreen.supportsMode(mode)) &&
           (!mBlue.isOk() || mBlue.supportsMode(mode));
}

bool RgbLedDevice::supportsRgbSync() const {
    return std::ifstream(mRgbSyncNode).good();
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
