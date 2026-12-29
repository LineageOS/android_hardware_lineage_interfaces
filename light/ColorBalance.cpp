/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ColorBalance.h"

#include <algorithm>

namespace aidl {
namespace vendor {
namespace lineage {
namespace livedisplay {

static constexpr int32_t kMaxBalance = 255;

ColorBalance::ColorBalance(std::shared_ptr<Lights> lights) : mLights(lights), mColorBalance(0) {}

ndk::ScopedAStatus ColorBalance::getColorBalanceRange(Range* _aidl_return) {
    _aidl_return->min = -kMaxBalance;
    _aidl_return->max = kMaxBalance;
    _aidl_return->step = 1;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ColorBalance::getColorBalance(int32_t* _aidl_return) {
    *_aidl_return = mColorBalance;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ColorBalance::setColorBalance(int32_t value) {
    if (value < -kMaxBalance || value > kMaxBalance) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    mColorBalance = value;
    mLights->setBacklightAmberRate(std::max(-value, 0));
    return ndk::ScopedAStatus::ok();
}

}  // namespace livedisplay
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
