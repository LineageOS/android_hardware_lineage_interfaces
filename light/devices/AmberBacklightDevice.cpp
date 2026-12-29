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

static constexpr int kMaxRate = 255;

AmberBacklightDevice::AmberBacklightDevice(LedDevice white, LedDevice amber)
    : mWhite(white), mAmber(amber), mBrightness(0), mAmberRate(0) {}

bool AmberBacklightDevice::isOk() const {
    return mWhite.isOk() && mAmber.isOk();
}

bool AmberBacklightDevice::setState(const State& state) {
    mBrightness = state.color.toBrightness();
    return apply();
}

bool AmberBacklightDevice::setAmberRate(uint8_t rate) {
    mAmberRate = rate;
    return mBrightness == 0 || apply();
}

bool AmberBacklightDevice::apply() {
    uint8_t white = 0;
    uint8_t amber = 0;
    if (mBrightness > 0) {
        // Level 1 keeps the LEDs powered without visible light
        white = std::max(mBrightness * (kMaxRate - mAmberRate) / kMaxRate, 1);
        amber = std::max(mBrightness - white, 1);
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
    dprintf(fd, ", amber rate: %u", mAmberRate);
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
