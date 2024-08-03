/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "MockAccessories.h"

#define LOG_TAG "MockAccessories"

#include <android-base/logging.h>
#include "DummyAccessory.h"

namespace aidl {
namespace vendor {
namespace lineage {
namespace accessories {

MockAccessories::MockAccessories() {
    addAccessory(::ndk::SharedRefBase::make<DummyAccessory>((AccessoryInfo){
            .id = "keyboard:internal:1",
            .type = AccessoryType::KEYBOARD,
            .supportsToggling = true,
            .status = AccessoryStatus::ENABLED,
            .displayName = "Dummy Keyboard",
            .firmwareVersion = "1.0.0",
            .batteryInfo =
                    (BatteryInfo){
                            .status = BatteryStatus::NOT_CHARGING,
                            .levelPercentage = 100,
                    },
    }));

    addAccessory(::ndk::SharedRefBase::make<DummyAccessory>((AccessoryInfo){
            .id = "pen:internal:1",
            .type = AccessoryType::ACTIVE_PEN,
            .supportsToggling = true,
            .status = AccessoryStatus::ENABLED,
            .displayName = "Dummy Active Pen",
            .firmwareVersion = "1.0.0",
            .batteryInfo =
                    (BatteryInfo){
                            .status = BatteryStatus::NOT_CHARGING,
                            .levelPercentage = 100,
                    },
    }));
}

}  // namespace accessories
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
