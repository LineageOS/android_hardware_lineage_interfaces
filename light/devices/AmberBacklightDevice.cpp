/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <devices/AmberBacklightDevice.h>

#include <algorithm>

namespace aidl {
namespace android {
namespace hardware {
namespace light {

AmberBacklightDevice::AmberBacklightDevice(LedDevice white, LedDevice amber)
    : mWhite(white), mAmber(amber) {}

bool AmberBacklightDevice::isOk() const {
    return mWhite.isOk() && mAmber.isOk();
}

bool AmberBacklightDevice::setState(const State& state) {
    const auto [low, high] =
            std::minmax({state.color.red, state.color.green, state.color.blue});

    uint8_t white = 0;
    uint8_t amber = 0;
    if (high > 0) {
        // Level 1 keeps the LEDs powered without visible light
        white = std::max<uint8_t>(low, 1);
        amber = std::max<uint8_t>(high - white, 1);
    }

    const bool whiteOk = mWhite.setBrightness(white);
    const bool amberOk = mAmber.setBrightness(amber);
    return whiteOk && amberOk;
}

std::string AmberBacklightDevice::getName() const {
    return mWhite.getName() + ", " + mAmber.getName();
}

void AmberBacklightDevice::dump(int fd) const {
    dprintf(fd, "White: ");
    mWhite.dump(fd);
    dprintf(fd, ", amber: ");
    mAmber.dump(fd);
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
