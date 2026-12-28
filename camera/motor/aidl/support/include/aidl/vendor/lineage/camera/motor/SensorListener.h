/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android/looper.h>
#include <android/sensor.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Listens to Android sensor events via libsensorndkbridge on a dedicated thread.
 */
class SensorListener {
  public:
    using EventCallback = std::function<void(const ASensorEvent&)>;

    static constexpr int32_t kDefaultSamplingPeriodUs = 20000;

    SensorListener() = delete;
    SensorListener(const SensorListener&) = delete;

    /**
     * Listen to the default sensor of the given integer type (e.g. ASENSOR_TYPE_ACCELEROMETER
     * or a vendor-defined sensor type).
     *
     * @param sensorType Sensor type ID
     * @param callback Callback invoked on the listener thread for each received event
     * @param samplingPeriodUs Desired sampling period in microseconds (0 to skip setEventRate)
     */
    SensorListener(int32_t sensorType, EventCallback callback,
                   int32_t samplingPeriodUs = kDefaultSamplingPeriodUs);

    /**
     * Listen to the first sensor matching the given string type (e.g. "xiaomi.sensor.free_fall").
     *
     * @param sensorStringType Sensor string type
     * @param callback Callback invoked on the listener thread for each received event
     * @param samplingPeriodUs Desired sampling period in microseconds (0 to skip setEventRate)
     */
    SensorListener(const std::string& sensorStringType, EventCallback callback,
                   int32_t samplingPeriodUs = kDefaultSamplingPeriodUs);

    ~SensorListener();

    void start();
    void stop();

    static bool isSensorAvailable(int32_t sensorType);
    static bool isSensorAvailable(const std::string& sensorStringType);

  private:
    const ASensor* findSensor(ASensorManager* manager) const;
    void listenerLoop();

    std::optional<int32_t> mSensorType;
    std::optional<std::string> mSensorStringType;
    EventCallback mCallback;
    int32_t mSamplingPeriodUs;

    std::atomic<bool> mRunning;
    std::mutex mMutex;
    std::mutex mLooperMutex;
    ALooper* mLooper = nullptr;
    std::thread mThread;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
