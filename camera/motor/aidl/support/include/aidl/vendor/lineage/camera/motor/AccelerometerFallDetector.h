/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/SensorListener.h>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Observes the device's accelerometer via libsensorndkbridge and detects free-fall events when
 * the total acceleration magnitude stays below a threshold for a minimum continuous duration.
 *
 * Once a fall is reported, no further callbacks are invoked until stop() and start() are called
 * again.
 */
class AccelerometerFallDetector {
  public:
    using FallCallback = std::function<void()>;

    // Default acceleration magnitude threshold (m/s^2) below which the device is considered
    // to be in free fall (Earth gravity is ~9.81 m/s^2).
    static constexpr float kDefaultThresholdMps2 = 2.5f;

    // Default continuous duration below the threshold before triggering a fall event.
    static constexpr std::chrono::milliseconds kDefaultMinDuration{100};

    AccelerometerFallDetector() = delete;
    AccelerometerFallDetector(const AccelerometerFallDetector&) = delete;

    /**
     * Create an accelerometer-based free-fall observer.
     *
     * @param callback Callback invoked when a device fall is detected
     * @param thresholdMps2 Acceleration magnitude threshold in m/s^2
     * @param minDuration Minimum continuous duration below thresholdMps2 to trigger a fall
     * @param samplingPeriodUs Desired accelerometer sampling period in microseconds
     */
    explicit AccelerometerFallDetector(
            FallCallback callback, float thresholdMps2 = kDefaultThresholdMps2,
            std::chrono::milliseconds minDuration = kDefaultMinDuration,
            int32_t samplingPeriodUs = SensorListener::kDefaultSamplingPeriodUs);

    ~AccelerometerFallDetector();

    void start();
    void stop();

    void dump(int fd, const char** args = nullptr, uint32_t numArgs = 0) const;

  private:
    void onAccelerometerEvent(const ASensorEvent& event);

    FallCallback mCallback;
    float mThresholdMps2;
    float mThresholdSq;
    int64_t mMinDurationNs;

    mutable std::mutex mStateMutex;
    std::optional<int64_t> mFallStartTimestampNs;
    std::optional<float> mLastAccelMagnitudeMps2;
    bool mTriggered = false;
    uint64_t mTriggerCount = 0;
    std::optional<int64_t> mLastTriggerTimestampNs;

    SensorListener mSensorListener;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
