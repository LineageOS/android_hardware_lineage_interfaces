/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/SensorListener.h>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Detects device free-fall events using either a dedicated vendor free-fall sensor or
 * software-based threshold detection on the standard accelerometer via libsensorndkbridge.
 *
 * Once a fall is reported, no further callbacks are invoked until stop() and start() are called
 * again.
 */
class FallDetector {
  public:
    using FallCallback = std::function<void()>;

    // Default acceleration magnitude threshold (m/s^2) below which the device is considered
    // to be in free fall (Earth gravity is ~9.81 m/s^2).
    static constexpr float kDefaultAccelThresholdMps2 = 2.5f;

    // Default continuous duration below the threshold before triggering a fall event.
    static constexpr std::chrono::milliseconds kDefaultAccelMinDuration{100};

    FallDetector() = delete;
    FallDetector(const FallDetector&) = delete;

    /**
     * Create a software-based fall detector using ASENSOR_TYPE_ACCELEROMETER.
     *
     * @param callback Callback invoked when a device fall is detected
     * @param thresholdMps2 Acceleration magnitude threshold in m/s^2
     * @param minDuration Minimum continuous duration below thresholdMps2 to trigger a fall
     */
    explicit FallDetector(FallCallback callback, float thresholdMps2 = kDefaultAccelThresholdMps2,
                          std::chrono::milliseconds minDuration = kDefaultAccelMinDuration);

    /**
     * Create a fall detector backed by a dedicated free-fall sensor identified by integer type.
     * Triggers when an event is received with data[0] != 0.
     *
     * @param sensorType Vendor free-fall sensor type ID
     * @param callback Callback invoked when a device fall is detected
     */
    FallDetector(int32_t sensorType, FallCallback callback);

    /**
     * Create a fall detector backed by a dedicated free-fall sensor identified by string type.
     * Triggers when an event is received with data[0] != 0.
     *
     * @param sensorStringType Vendor free-fall sensor string type (e.g. "xiaomi.sensor.free_fall")
     * @param callback Callback invoked when a device fall is detected
     */
    FallDetector(const std::string& sensorStringType, FallCallback callback);

    ~FallDetector();

    void start();
    void stop();

    void dump(int fd, const char** args = nullptr, uint32_t numArgs = 0) const;

  private:
    void onAccelerometerEvent(const ASensorEvent& event);
    void onDedicatedSensorEvent(const ASensorEvent& event);

    FallCallback mCallback;
    bool mUseAccelerometer = false;
    float mThresholdMps2 = 0.0f;
    float mThresholdSq = 0.0f;
    int64_t mMinDurationNs = 0;

    mutable std::mutex mStateMutex;
    std::optional<int64_t> mFallStartTimestampNs;
    std::optional<float> mLastAccelMagnitudeMps2;
    bool mTriggered = false;
    uint64_t mTriggerCount = 0;
    std::optional<int64_t> mLastTriggerTimestampNs;

    std::unique_ptr<SensorListener> mSensorListener;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
