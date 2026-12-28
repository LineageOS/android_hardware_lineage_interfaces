/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/CameraFacing.h>
#include <aidl/vendor/lineage/camera/motor/ICameraMotor.h>

#include <memory>
#include <mutex>
#include <string>

namespace android {
namespace hardware {
namespace camera {
namespace device {
namespace implementation {

class CameraMotorClient {
  public:
    static CameraMotorClient& getInstance();

    CameraMotorClient(const CameraMotorClient&) = delete;
    CameraMotorClient& operator=(const CameraMotorClient&) = delete;

    void onCameraOpened(const std::string& cameraId,
                        ::aidl::vendor::lineage::camera::motor::CameraFacing facing);
    void onCameraClosed(const std::string& cameraId);

  private:
    CameraMotorClient();

    std::shared_ptr<::aidl::vendor::lineage::camera::motor::ICameraMotor> getMotorLocked();

    const bool mDeclared;
    std::mutex mMutex;
    std::shared_ptr<::aidl::vendor::lineage::camera::motor::ICameraMotor> mMotor;
};

}  // namespace implementation
}  // namespace device
}  // namespace camera
}  // namespace hardware
}  // namespace android
