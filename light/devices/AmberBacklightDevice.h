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
 * The part of the color that is shared by all channels is shown by the white LEDs, the rest by the
 * amber ones, so that their sum always matches the requested brightness.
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
     * Get the name of the backlight device.
     *
     * @return std::string The names of both LED devices
     */
    std::string getName() const;

  private:
    LedDevice mWhite;
    LedDevice mAmber;
};

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
