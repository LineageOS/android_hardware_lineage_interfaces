/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <Lights.h>

#include <aidl/vendor/lineage/livedisplay/BnColorBalance.h>

#include <memory>

namespace aidl {
namespace vendor {
namespace lineage {
namespace livedisplay {

using ::aidl::android::hardware::light::Lights;

/**
 * Lets LiveDisplay warm up the backlight. Negative values add amber light, while positive ones have
 * no effect, as the LEDs can't get any cooler than white.
 */
class ColorBalance : public BnColorBalance {
  public:
    explicit ColorBalance(std::shared_ptr<Lights> lights);

    ndk::ScopedAStatus getColorBalanceRange(Range* _aidl_return) override;
    ndk::ScopedAStatus getColorBalance(int32_t* _aidl_return) override;
    ndk::ScopedAStatus setColorBalance(int32_t value) override;

  private:
    std::shared_ptr<Lights> mLights;
    int32_t mColorBalance;
};

}  // namespace livedisplay
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
