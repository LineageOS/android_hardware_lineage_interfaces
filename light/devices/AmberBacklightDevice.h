/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <devices/LedDevice.h>
#include <models/IDevice.h>

namespace aidl {
namespace android {
namespace hardware {
namespace light {

/**
 * A backlight made of a white and an amber LED device.
 * The brightness is split between both, so that their sum always matches the requested one.
 */
class AmberBacklightDevice : public IDevice {
  public:
    AmberBacklightDevice() = delete;

    /**
     * Constructor.
     *
     * @param white The white LED device
     * @param amber The amber LED device
     */
    AmberBacklightDevice(LedDevice white, LedDevice amber);

    bool isOk() const override;
    bool setState(const State& state) override;
    void dump(int fd) const override;

    /**
     * Set how much of the brightness comes from the amber LEDs.
     *
     * @param rate The amber rate, from 0 (white only) to 255 (amber only)
     * @return bool true if the rate was applied successfully, false otherwise
     */
    bool setAmberRate(uint8_t rate);

    /**
     * Get the name of the backlight device.
     *
     * @return std::string The names of both LED devices
     */
    std::string getName() const;

  private:
    LedDevice mWhite;
    LedDevice mAmber;
    uint8_t mBrightness;
    uint8_t mAmberRate;

    bool apply();
};

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
