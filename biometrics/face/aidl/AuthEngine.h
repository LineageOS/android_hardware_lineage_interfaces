/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/biometrics/face/AcquiredInfo.h>
#include <aidl/android/hardware/biometrics/face/EnrollmentStage.h>
#include <aidl/android/hardware/biometrics/face/Error.h>

#include <optional>
#include <string>

namespace aidl::android::hardware::biometrics::face {

struct Frame {
    const uint8_t* nv21;
    int width;
    int height;
};

class AuthEngine {
  public:
    static constexpr int kEnrollFrames = 10;

    struct Result {
        AcquiredInfo info = AcquiredInfo::UNKNOWN;
        EnrollmentStage stage = EnrollmentStage::HOLD_STILL_IN_CENTER;
        int remaining = -1;
        bool done = false;
        bool compared = false;
        std::optional<Error> error = std::nullopt;
    };

    virtual ~AuthEngine() = default;

    virtual bool init(const std::string& directory) = 0;
    virtual void deinit() = 0;

    // Around each enrollment or authentication, while the camera starts and after it is over.
    virtual void start() = 0;
    virtual void stop() = 0;

    // The rotation is clockwise, in degrees, and turns the frames upright.
    virtual std::optional<Error> beginEnroll(int rotation, bool diversePoses) = 0;
    virtual Result enroll(const Frame& frame) = 0;
    virtual std::optional<Error> beginAuthenticate(int rotation, bool requireAttention) = 0;
    virtual Result authenticate(const Frame& frame) = 0;
    virtual bool removeTemplate() = 0;
};

}  // namespace aidl::android::hardware::biometrics::face
