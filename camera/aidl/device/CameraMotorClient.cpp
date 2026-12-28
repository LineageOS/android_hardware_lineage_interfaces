/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "CamMotorClient"

#include "CameraMotorClient.h"

#include <android/binder_ibinder.h>
#include <android/binder_manager.h>
#include <log/log.h>

namespace android {
namespace hardware {
namespace camera {
namespace device {
namespace implementation {

using ::aidl::vendor::lineage::camera::motor::CameraFacing;
using ::aidl::vendor::lineage::camera::motor::ICameraMotor;

namespace {
std::string getMotorServiceName() {
    return std::string(ICameraMotor::descriptor) + "/default";
}
}  // namespace

CameraMotorClient& CameraMotorClient::getInstance() {
    static CameraMotorClient instance;
    return instance;
}

CameraMotorClient::CameraMotorClient()
    : mDeclared(AServiceManager_isDeclared(getMotorServiceName().c_str())) {
    if (!mDeclared) {
        ALOGD("Camera motor HAL is not declared");
    }
}

std::shared_ptr<ICameraMotor> CameraMotorClient::getMotorLocked() {
    if (!mDeclared) {
        return nullptr;
    }

    if (mMotor != nullptr && AIBinder_isAlive(mMotor->asBinder().get())) {
        return mMotor;
    }
    mMotor.reset();

    ndk::SpAIBinder binder(AServiceManager_checkService(getMotorServiceName().c_str()));
    if (binder.get() == nullptr) {
        ALOGW("%s: Camera motor HAL service is not available", __FUNCTION__);
        return nullptr;
    }

    mMotor = ICameraMotor::fromBinder(binder);
    if (mMotor == nullptr) {
        ALOGE("%s: Failed to obtain ICameraMotor interface", __FUNCTION__);
    }
    return mMotor;
}

void CameraMotorClient::onCameraOpened(const std::string& cameraId, CameraFacing facing) {
    if (!mDeclared) {
        return;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        std::shared_ptr<ICameraMotor> motor;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            motor = getMotorLocked();
        }
        if (motor == nullptr) {
            return;
        }

        auto status = motor->onCameraOpened(cameraId, facing);
        if (status.isOk()) {
            return;
        }

        ALOGW("%s: Failed to notify camera %s opened: %s", __FUNCTION__, cameraId.c_str(),
              status.getDescription().c_str());

        std::lock_guard<std::mutex> lock(mMutex);
        if (mMotor == motor) {
            mMotor.reset();
        }
    }
}

void CameraMotorClient::onCameraClosed(const std::string& cameraId) {
    if (!mDeclared) {
        return;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        std::shared_ptr<ICameraMotor> motor;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            motor = getMotorLocked();
        }
        if (motor == nullptr) {
            return;
        }

        auto status = motor->onCameraClosed(cameraId);
        if (status.isOk()) {
            return;
        }

        ALOGW("%s: Failed to notify camera %s closed: %s", __FUNCTION__, cameraId.c_str(),
              status.getDescription().c_str());

        std::lock_guard<std::mutex> lock(mMutex);
        if (mMotor == motor) {
            mMotor.reset();
        }
    }
}

}  // namespace implementation
}  // namespace device
}  // namespace camera
}  // namespace hardware
}  // namespace android
