/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android/looper.h>
#include <android/sensor.h>
#include <array>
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
 *
 * Note: Services using SensorListener (or AccelerometerFallDetector) must configure and start a
 * Binder thread pool in main() (e.g. ABinderProcess_setThreadPoolMaxThreadCount(2);
 * ABinderProcess_startThreadPool();) so libsensorndkbridge can receive sensor event callbacks.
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

    void dump(int fd, const char** args = nullptr, uint32_t numArgs = 0) const;

    static bool isSensorAvailable(int32_t sensorType);
    static bool isSensorAvailable(const std::string& sensorStringType);

  private:
    struct SensorInfo {
        std::string name;
        std::string vendor;
        int32_t type = 0;
        std::string stringType;
        int32_t reportingMode = 0;
        int32_t minDelayUs = 0;
        bool isWakeUp = false;
    };

    struct LastEvent {
        int64_t timestampNs = 0;
        int32_t type = 0;
        std::array<float, 4> data{};
    };

    struct Stats {
        uint64_t startCount = 0;
        uint64_t pollWakeups = 0;
        int lastPollIdent = 0;
        uint64_t eventCount = 0;
        bool enabled = false;
        std::optional<int32_t> effectivePeriodUs;
        std::optional<SensorInfo> resolvedSensor;
        std::optional<LastEvent> lastEvent;
        std::string lastError;
    };

    const ASensor* findSensor(ASensorManager* manager) const;
    void listenerLoop();

    static const char* reportingModeToString(int32_t mode);
    static void dumpAvailableSensors(int fd);

    std::optional<int32_t> mSensorType;
    std::optional<std::string> mSensorStringType;
    EventCallback mCallback;
    int32_t mSamplingPeriodUs;

    std::atomic<bool> mRunning;
    std::mutex mMutex;
    std::mutex mLooperMutex;
    ALooper* mLooper = nullptr;
    std::thread mThread;

    mutable std::mutex mStatsMutex;
    Stats mStats;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
