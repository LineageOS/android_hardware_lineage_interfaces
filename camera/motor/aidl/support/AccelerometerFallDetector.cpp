/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/AccelerometerFallDetector.h>

#define LOG_TAG "AccelerometerFallDetector"

#include <android-base/logging.h>
#include <cmath>
#include <cstdio>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

AccelerometerFallDetector::AccelerometerFallDetector(FallCallback callback, float thresholdMps2,
                                                     std::chrono::milliseconds minDuration,
                                                     int32_t samplingPeriodUs)
    : mCallback(std::move(callback)),
      mThresholdMps2(thresholdMps2),
      mThresholdSq(thresholdMps2 * thresholdMps2),
      mMinDurationNs(std::chrono::duration_cast<std::chrono::nanoseconds>(minDuration).count()),
      mSensorListener(
              ASENSOR_TYPE_ACCELEROMETER,
              [this](const ASensorEvent& event) { onAccelerometerEvent(event); },
              samplingPeriodUs) {}

AccelerometerFallDetector::~AccelerometerFallDetector() {
    stop();
}

void AccelerometerFallDetector::start() {
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mFallStartTimestampNs.reset();
        mTriggered = false;
    }

    mSensorListener.start();
}

void AccelerometerFallDetector::stop() {
    mSensorListener.stop();

    std::lock_guard<std::mutex> lock(mStateMutex);
    mFallStartTimestampNs.reset();
    mTriggered = false;
}

void AccelerometerFallDetector::dump(int fd, const char** args, uint32_t numArgs) const {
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

    dprintf(fd, "  AccelerometerFallDetector:\n");
    dprintf(fd, "    threshold: %.3f m/s^2\n", mThresholdMps2);
    dprintf(fd, "    min duration: %lld ms\n", static_cast<long long>(mMinDurationNs / 1000000LL));
    if (lastAccelMagnitudeMps2.has_value()) {
        dprintf(fd, "    last accel magnitude: %.3f m/s^2\n", *lastAccelMagnitudeMps2);
    }
    if (fallStartTimestampNs.has_value()) {
        dprintf(fd, "    fall start timestamp: %lld ns\n",
                static_cast<long long>(*fallStartTimestampNs));
    }
    dprintf(fd, "    triggered: %s (total triggers: %llu)\n", triggered ? "true" : "false",
            static_cast<unsigned long long>(triggerCount));
    if (lastTriggerTimestampNs.has_value()) {
        dprintf(fd, "    last trigger timestamp: %lld ns\n",
                static_cast<long long>(*lastTriggerTimestampNs));
    }

    mSensorListener.dump(fd, args, numArgs);
}

void AccelerometerFallDetector::onAccelerometerEvent(const ASensorEvent& event) {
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

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
