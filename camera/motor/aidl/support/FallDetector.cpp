/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/FallDetector.h>

#define LOG_TAG "FallDetector"

#include <android-base/logging.h>
#include <cmath>
#include <cstdio>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

FallDetector::FallDetector(FallCallback callback, float thresholdMps2,
                           std::chrono::milliseconds minDuration)
    : mCallback(std::move(callback)),
      mUseAccelerometer(true),
      mThresholdMps2(thresholdMps2),
      mThresholdSq(thresholdMps2 * thresholdMps2),
      mMinDurationNs(std::chrono::duration_cast<std::chrono::nanoseconds>(minDuration).count()),
      mSensorListener(std::make_unique<SensorListener>(
              ASENSOR_TYPE_ACCELEROMETER,
              [this](const ASensorEvent& event) { onAccelerometerEvent(event); })) {}

FallDetector::FallDetector(int32_t sensorType, FallCallback callback)
    : mCallback(std::move(callback)),
      mUseAccelerometer(false),
      mSensorListener(std::make_unique<SensorListener>(
              sensorType, [this](const ASensorEvent& event) { onDedicatedSensorEvent(event); },
              0 /* samplingPeriodUs */)) {}

FallDetector::FallDetector(const std::string& sensorStringType, FallCallback callback)
    : mCallback(std::move(callback)),
      mUseAccelerometer(false),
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

void FallDetector::dump(int fd, const char** args, uint32_t numArgs) const {
    std::optional<int64_t> fallStartTimestampNs;
    std::optional<float> lastAccelMagnitudeMps2;
    bool triggered;
    uint64_t triggerCount;
    std::optional<int64_t> lastTriggerTimestampNs;
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        fallStartTimestampNs = mFallStartTimestampNs;
        lastAccelMagnitudeMps2 = mLastAccelMagnitudeMps2;
        triggered = mTriggered;
        triggerCount = mTriggerCount;
        lastTriggerTimestampNs = mLastTriggerTimestampNs;
    }

    dprintf(fd, "  FallDetector:\n");
    dprintf(fd, "    mode: %s\n", mUseAccelerometer ? "accelerometer" : "dedicated sensor");
    if (mUseAccelerometer) {
        dprintf(fd, "    threshold: %.3f m/s^2\n", mThresholdMps2);
        dprintf(fd, "    min duration: %lld ms\n",
                static_cast<long long>(mMinDurationNs / 1000000LL));
        if (lastAccelMagnitudeMps2.has_value()) {
            dprintf(fd, "    last accel magnitude: %.3f m/s^2\n", *lastAccelMagnitudeMps2);
        }
        if (fallStartTimestampNs.has_value()) {
            dprintf(fd, "    fall start timestamp: %lld ns\n",
                    static_cast<long long>(*fallStartTimestampNs));
        }
    }
    dprintf(fd, "    triggered: %s (total triggers: %llu)\n", triggered ? "true" : "false",
            static_cast<unsigned long long>(triggerCount));
    if (lastTriggerTimestampNs.has_value()) {
        dprintf(fd, "    last trigger timestamp: %lld ns\n",
                static_cast<long long>(*lastTriggerTimestampNs));
    }

    if (mSensorListener != nullptr) {
        mSensorListener->dump(fd, args, numArgs);
    }
}

void FallDetector::onAccelerometerEvent(const ASensorEvent& event) {
    bool trigger = false;
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        const float x = event.acceleration.x;
        const float y = event.acceleration.y;
        const float z = event.acceleration.z;
        const float magSq = x * x + y * y + z * z;
        mLastAccelMagnitudeMps2 = std::sqrt(magSq);

        if (mTriggered) {
            return;
        }

        if (magSq < mThresholdSq) {
            if (!mFallStartTimestampNs.has_value()) {
                mFallStartTimestampNs = event.timestamp;
            } else if ((event.timestamp - *mFallStartTimestampNs) >= mMinDurationNs) {
                mTriggered = true;
                ++mTriggerCount;
                mLastTriggerTimestampNs = event.timestamp;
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
            ++mTriggerCount;
            mLastTriggerTimestampNs = event.timestamp;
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
