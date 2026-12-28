/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/FallDetector.h>

#define LOG_TAG "FallDetector"

#include <android-base/logging.h>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

FallDetector::FallDetector(FallCallback callback, float thresholdMps2,
                           std::chrono::milliseconds minDuration)
    : mCallback(std::move(callback)),
      mThresholdSq(thresholdMps2 * thresholdMps2),
      mMinDurationNs(std::chrono::duration_cast<std::chrono::nanoseconds>(minDuration).count()),
      mSensorListener(std::make_unique<SensorListener>(
              ASENSOR_TYPE_ACCELEROMETER,
              [this](const ASensorEvent& event) { onAccelerometerEvent(event); })) {}

FallDetector::FallDetector(int32_t sensorType, FallCallback callback)
    : mCallback(std::move(callback)),
      mSensorListener(std::make_unique<SensorListener>(
              sensorType, [this](const ASensorEvent& event) { onDedicatedSensorEvent(event); },
              0 /* samplingPeriodUs */)) {}

FallDetector::FallDetector(const std::string& sensorStringType, FallCallback callback)
    : mCallback(std::move(callback)),
      mSensorListener(std::make_unique<SensorListener>(
              sensorStringType,
              [this](const ASensorEvent& event) { onDedicatedSensorEvent(event); },
              0 /* samplingPeriodUs */)) {}

FallDetector::~FallDetector() {
    stop();
}

void FallDetector::start() {
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mFallStartTimestampNs.reset();
        mTriggered = false;
    }

    if (mSensorListener != nullptr) {
        mSensorListener->start();
    }
}

void FallDetector::stop() {
    if (mSensorListener != nullptr) {
        mSensorListener->stop();
    }

    std::lock_guard<std::mutex> lock(mStateMutex);
    mFallStartTimestampNs.reset();
    mTriggered = false;
}

void FallDetector::onAccelerometerEvent(const ASensorEvent& event) {
    bool trigger = false;
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        if (mTriggered) {
            return;
        }

        const float x = event.acceleration.x;
        const float y = event.acceleration.y;
        const float z = event.acceleration.z;
        const float magSq = x * x + y * y + z * z;

        if (magSq < mThresholdSq) {
            if (!mFallStartTimestampNs.has_value()) {
                mFallStartTimestampNs = event.timestamp;
            } else if ((event.timestamp - *mFallStartTimestampNs) >= mMinDurationNs) {
                mTriggered = true;
                trigger = true;
            }
        } else {
            mFallStartTimestampNs.reset();
        }
    }

    if (trigger && mCallback) {
        LOG(INFO) << "Device fall detected (accelerometer)";
        mCallback();
    }
}

void FallDetector::onDedicatedSensorEvent(const ASensorEvent& event) {
    bool trigger = false;
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        if (mTriggered) {
            return;
        }

        if (event.data[0] != 0.0f) {
            mTriggered = true;
            trigger = true;
        }
    }

    if (trigger && mCallback) {
        LOG(INFO) << "Device fall detected (dedicated sensor)";
        mCallback();
    }
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
