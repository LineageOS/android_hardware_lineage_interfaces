/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Lights.h>

#define LOG_TAG "Lights"

#include <Utils.h>

#include <android-base/logging.h>

namespace aidl {
namespace android {
namespace hardware {
namespace light {

#define AutoHwLight(light) {.id = static_cast<int32_t>(light), .ordinal = 0, .type = light}

Lights::Lights() {
    if (mDevices.hasBacklightDevices()) {
        mLights.push_back(AutoHwLight(LightType::BACKLIGHT));
    }

    if (mDevices.hasButtonDevices()) {
        mLights.push_back(AutoHwLight(LightType::BUTTONS));
    }

    if (mDevices.hasKeyboardDevices()) {
        mLights.push_back(AutoHwLight(LightType::KEYBOARD));
    }

    if (mDevices.hasNotificationDevices()) {
        mLights.push_back(AutoHwLight(LightType::BATTERY));
        mLights.push_back(AutoHwLight(LightType::NOTIFICATIONS));
        mLights.push_back(AutoHwLight(LightType::ATTENTION));
        mLights.push_back(AutoHwLight(LightType::MICROPHONE));
        mLights.push_back(AutoHwLight(LightType::CAMERA));
    }
}

ndk::ScopedAStatus Lights::setLightState(int32_t id, const HwLightState& hwLightState) {
    State state = fromAidl(hwLightState);

    LightType type = static_cast<LightType>(id);
    switch (type) {
        case LightType::BACKLIGHT:
            if (mDevices.hasBacklightDevices()) {
                mDevices.setBacklightState(state);
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::KEYBOARD:
            if (mDevices.hasKeyboardDevices()) {
                mDevices.setKeyboardState(state);
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::BUTTONS:
            if (mDevices.hasButtonDevices()) {
                mDevices.setButtonsState(state);
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::BATTERY:
            if (mDevices.hasNotificationDevices()) {
                mLastBatteryState = state;
                updateNotificationColor();
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::NOTIFICATIONS:
            if (mDevices.hasNotificationDevices()) {
                mLastNotificationsState = state;
                updateNotificationColor();
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::ATTENTION:
            if (mDevices.hasNotificationDevices()) {
                mLastAttentionState = state;
                updateNotificationColor();
            } else {
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            }
            break;
        case LightType::MICROPHONE:
            mLastMicrophoneState = state;
            updateNotificationColor();
            break;
        case LightType::CAMERA:
            mLastCameraState = state;
            updateNotificationColor();
            break;
        default:
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
            break;
    }

    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Lights::getLights(std::vector<HwLight>* _aidl_return) {
    for (const auto& light : mLights) {
        _aidl_return->push_back(light);
    }

    return ndk::ScopedAStatus::ok();
}

binder_status_t Lights::dump(int fd, const char** /*args*/, uint32_t /*numArgs*/) {
    dprintf(fd, "Lights AIDL:\n");
    dprintf(fd, "\n");

    dprintf(fd, "Lights:\n");
    for (const auto& light : mLights) {
        dprintf(fd, "- %d: LightType::%s\n", light.id, toString(light.type).c_str());
    }
    dprintf(fd, "\n");

    dprintf(fd, "Devices:\n");
    mDevices.dump(fd);
    dprintf(fd, "\n");

    return STATUS_OK;
}

void Lights::setBacklightAmberRate(uint8_t rate) {
    mDevices.setBacklightAmberRate(rate);
}

void Lights::updateNotificationColor() {
    std::lock_guard<std::mutex> lock(mLedMutex);

    const State state = mLastCameraState.isLit()          ? mLastCameraState
                        : mLastMicrophoneState.isLit()    ? mLastMicrophoneState
                        : mLastNotificationsState.isLit() ? mLastNotificationsState
                        : mLastAttentionState.isLit()     ? mLastAttentionState
                        : mLastBatteryState.isLit()       ? mLastBatteryState
                                                          : State();

    mDevices.setNotificationState(state);

    return;
}

}  // namespace light
}  // namespace hardware
}  // namespace android
}  // namespace aidl
