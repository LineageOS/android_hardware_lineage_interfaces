/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/BnCameraMotor.h>
#include <aidl/vendor/lineage/camera/motor/Motor.h>
#include <android/binder_ibinder.h>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Base ICameraMotor class with helper methods. Thread-safe!
 */
class CameraMotor : public BnCameraMotor, private Motor::EventListener {
  public:
    CameraMotor();
    CameraMotor(const CameraMotor&) = delete;
    ~CameraMotor() override;

    ::ndk::ScopedAStatus setCallback(
            const std::shared_ptr<ICameraMotorCallback>& callback) override;
    ::ndk::ScopedAStatus onCameraOpened(const std::string& cameraId, CameraFacing facing) override;
    ::ndk::ScopedAStatus onCameraClosed(const std::string& cameraId) override;
    ::ndk::ScopedAStatus retry(const std::string& cameraId) override;
    ::ndk::ScopedAStatus calibrate(const std::string& cameraId) override;

    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;

  protected:
    /**
     * Register a motor managed by this service and start its worker thread.
     *
     * @param motor The motor to add
     */
    void addMotor(const std::shared_ptr<Motor>& motor);

    /**
     * Unregister a motor managed by this service and stop its worker thread.
     *
     * @param motor The motor to remove
     */
    void removeMotor(const std::shared_ptr<Motor>& motor);

    /**
     * Notify the framework that a motor error occurred.
     *
     * @param cameraId The Android Camera2 API camera ID
     * @param error The error that occurred
     */
    void notifyError(const std::string& cameraId, MotorError error);

    /**
     * Notify the framework that a motor requires calibration.
     *
     * If no callback is currently registered, the notification is cached and delivered as soon as
     * a callback is registered via setCallback().
     *
     * @param cameraId The Android Camera2 API camera ID
     */
    void notifyCalibrationNeeded(const std::string& cameraId);

    /**
     * Clear any cached calibration-needed notification for the given camera ID.
     *
     * @param cameraId The Android Camera2 API camera ID
     */
    void clearPendingCalibrationNeeded(const std::string& cameraId);

    /**
     * Notify the framework that a popup camera was quickly retracted due to a device fall.
     *
     * @param cameraId The Android Camera2 API camera ID
     */
    void notifyFallRetracted(const std::string& cameraId);

  private:
    // Motor::EventListener
    void onMotorError(const std::string& cameraId, MotorError error) override;
    void onMotorCalibrationNeeded(const std::string& cameraId) override;
    void onMotorFallRetracted(const std::string& cameraId) override;

    std::vector<std::shared_ptr<Motor>> findControllingMotors(const std::string& cameraId) const;
    std::vector<std::shared_ptr<Motor>> findMatchingMotors(const std::string& cameraId,
                                                           CameraFacing facing) const;

    static void onCallbackDied(void* cookie);
    void handleCallbackDied();

    mutable std::mutex mMutex;

    std::vector<std::shared_ptr<Motor>> mMotors;
    std::shared_ptr<ICameraMotorCallback> mCallback;
    std::set<std::string> mPendingCalibrationNeeded;

    AIBinder_DeathRecipient* mDeathRecipient;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
