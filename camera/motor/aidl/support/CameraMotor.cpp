/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/CameraMotor.h>

#define LOG_TAG "CameraMotor"

#include <android-base/logging.h>
#include <algorithm>
#include <cstdio>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

CameraMotor::CameraMotor()
    : mDeathRecipient(AIBinder_DeathRecipient_new(&CameraMotor::onCallbackDied)) {}

CameraMotor::~CameraMotor() {
    std::vector<std::shared_ptr<Motor>> motors;
    std::shared_ptr<ICameraMotorCallback> callback;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        motors.swap(mMotors);
        callback.swap(mCallback);
    }

    for (const auto& motor : motors) {
        motor->stop();
        motor->setEventListener(nullptr);
    }

    if (callback != nullptr && mDeathRecipient != nullptr) {
        AIBinder_unlinkToDeath(callback->asBinder().get(), mDeathRecipient, this);
    }

    if (mDeathRecipient != nullptr) {
        AIBinder_DeathRecipient_delete(mDeathRecipient);
        mDeathRecipient = nullptr;
    }
}

::ndk::ScopedAStatus CameraMotor::setCallback(
        const std::shared_ptr<ICameraMotorCallback>& callback) {
    bool sendPendingCalibration = false;
    {
        std::lock_guard<std::mutex> lock(mMutex);

        if (mCallback != nullptr && mDeathRecipient != nullptr) {
            AIBinder_unlinkToDeath(mCallback->asBinder().get(), mDeathRecipient, this);
        }

        mCallback = callback;

        if (mCallback != nullptr) {
            if (mDeathRecipient != nullptr) {
                binder_status_t status =
                        AIBinder_linkToDeath(mCallback->asBinder().get(), mDeathRecipient, this);
                if (status != STATUS_OK) {
                    LOG(WARNING) << "Failed to link callback to death: " << status;
                }
            }
            sendPendingCalibration = mPendingCalibrationNeeded;
            mPendingCalibrationNeeded = false;
        }
    }

    // Invoke Binder IPC outside the lock
    if (callback != nullptr && sendPendingCalibration) {
        auto status = callback->onCalibrationNeeded();
        if (!status.isOk()) {
            LOG(WARNING) << "Failed to deliver pending calibration notification: "
                         << status.getDescription();
            std::lock_guard<std::mutex> lock(mMutex);
            mPendingCalibrationNeeded = true;
        }
    }

    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus CameraMotor::onCameraOpened(const std::string& cameraId, CameraFacing facing) {
    for (const auto& motor : findMatchingMotors(cameraId, facing)) {
        motor->onCameraOpened(cameraId, facing);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus CameraMotor::onCameraClosed(const std::string& cameraId) {
    for (const auto& motor : findControllingMotors(cameraId)) {
        motor->onCameraClosed(cameraId);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus CameraMotor::retry() {
    for (const auto& motor : getMotors()) {
        motor->retry();
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus CameraMotor::calibrate() {
    std::vector<std::shared_ptr<Motor>> motors = getMotors();
    if (motors.empty()) {
        return ::ndk::ScopedAStatus::ok();
    }

    bool anySucceeded = false;
    bool allUnsupported = true;
    ::ndk::ScopedAStatus firstError = ::ndk::ScopedAStatus::ok();

    for (const auto& motor : motors) {
        ::ndk::ScopedAStatus status = motor->calibrate();
        if (status.isOk()) {
            anySucceeded = true;
            allUnsupported = false;
        } else if (status.getExceptionCode() != EX_UNSUPPORTED_OPERATION) {
            allUnsupported = false;
            if (firstError.isOk()) {
                firstError = std::move(status);
            }
        }
    }

    if (!firstError.isOk()) {
        return firstError;
    }
    if (!anySucceeded && allUnsupported) {
        return ::ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    clearPendingCalibrationNeeded();
    return ::ndk::ScopedAStatus::ok();
}

binder_status_t CameraMotor::dump(int fd, const char** args, uint32_t numArgs) {
    std::vector<std::shared_ptr<Motor>> motors;
    bool hasCallback = false;
    bool pendingCalibration = false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        motors = mMotors;
        hasCallback = (mCallback != nullptr);
        pendingCalibration = mPendingCalibrationNeeded;
    }

    dprintf(fd, "CameraMotor:\n");
    dprintf(fd, "  callback registered: %s\n", hasCallback ? "true" : "false");
    dprintf(fd, "  pending calibration notification: %s\n",
            pendingCalibration ? "true" : "false");

    for (const auto& motor : motors) {
        motor->dump(fd, args, numArgs);
    }

    return STATUS_OK;
}

void CameraMotor::addMotor(const std::shared_ptr<Motor>& motor) {
    if (motor == nullptr) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (std::find(mMotors.begin(), mMotors.end(), motor) != mMotors.end()) {
            return;
        }
        mMotors.push_back(motor);
    }

    motor->setEventListener(this);
    motor->start();
}

void CameraMotor::removeMotor(const std::shared_ptr<Motor>& motor) {
    if (motor == nullptr) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        auto it = std::remove(mMotors.begin(), mMotors.end(), motor);
        if (it == mMotors.end()) {
            return;
        }
        mMotors.erase(it, mMotors.end());
    }

    motor->stop();
    motor->setEventListener(nullptr);
}

void CameraMotor::notifyError(MotorError error) {
    std::shared_ptr<ICameraMotorCallback> callback;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        callback = mCallback;
    }

    if (callback != nullptr) {
        auto status = callback->onError(error);
        if (!status.isOk()) {
            LOG(WARNING) << "Failed to notify error: " << status.getDescription();
        }
    }
}

void CameraMotor::notifyCalibrationNeeded() {
    std::shared_ptr<ICameraMotorCallback> callback;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        callback = mCallback;
        if (callback == nullptr) {
            mPendingCalibrationNeeded = true;
        }
    }

    if (callback != nullptr) {
        auto status = callback->onCalibrationNeeded();
        if (!status.isOk()) {
            LOG(WARNING) << "Failed to notify calibration needed: " << status.getDescription();
            std::lock_guard<std::mutex> lock(mMutex);
            mPendingCalibrationNeeded = true;
        }
    }
}

void CameraMotor::clearPendingCalibrationNeeded() {
    std::lock_guard<std::mutex> lock(mMutex);
    mPendingCalibrationNeeded = false;
}

void CameraMotor::onMotorError(MotorError error) {
    notifyError(error);
}

void CameraMotor::onMotorCalibrationNeeded() {
    notifyCalibrationNeeded();
}

std::vector<std::shared_ptr<Motor>> CameraMotor::getMotors() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mMotors;
}

std::vector<std::shared_ptr<Motor>> CameraMotor::findControllingMotors(
        const std::string& cameraId) const {
    std::vector<std::shared_ptr<Motor>> motors = getMotors();
    std::vector<std::shared_ptr<Motor>> matching;
    for (const auto& motor : motors) {
        if (motor->controlsCamera(cameraId)) {
            matching.push_back(motor);
        }
    }
    return matching;
}

std::vector<std::shared_ptr<Motor>> CameraMotor::findMatchingMotors(const std::string& cameraId,
                                                                    CameraFacing facing) const {
    std::vector<std::shared_ptr<Motor>> motors = getMotors();
    std::vector<std::shared_ptr<Motor>> matching;
    for (const auto& motor : motors) {
        if (motor->matchesCamera(cameraId, facing)) {
            matching.push_back(motor);
        }
    }
    return matching;
}

void CameraMotor::onCallbackDied(void* cookie) {
    auto* self = static_cast<CameraMotor*>(cookie);
    if (self != nullptr) {
        self->handleCallbackDied();
    }
}

void CameraMotor::handleCallbackDied() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mCallback != nullptr && !AIBinder_isAlive(mCallback->asBinder().get())) {
        LOG(INFO) << "ICameraMotorCallback died, clearing callback";
        mCallback.reset();
    }
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
