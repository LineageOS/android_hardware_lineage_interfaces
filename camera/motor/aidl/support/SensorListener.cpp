/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/SensorListener.h>

#define LOG_TAG "SensorListener"

#include <android-base/logging.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

namespace {
constexpr int kLooperId = 1;
constexpr size_t kMaxEvents = 16;

const ASensor* findSensorByType(ASensorManager* manager, int32_t sensorType) {
    if (manager == nullptr) {
        return nullptr;
    }

    const ASensor* sensor = ASensorManager_getDefaultSensor(manager, sensorType);
    if (sensor != nullptr) {
        return sensor;
    }

    // Fallback to scanning the full sensor list (needed for some wake-up-only vendor sensors)
    ASensorList list = nullptr;
    int count = ASensorManager_getSensorList(manager, &list);
    if (count <= 0 || list == nullptr) {
        return nullptr;
    }

    for (int i = 0; i < count; ++i) {
        if (ASensor_getType(list[i]) == sensorType) {
            return list[i];
        }
    }

    return nullptr;
}

const ASensor* findSensorByStringType(ASensorManager* manager, const std::string& stringType) {
    if (manager == nullptr) {
        return nullptr;
    }

    ASensorList list = nullptr;
    int count = ASensorManager_getSensorList(manager, &list);
    if (count <= 0 || list == nullptr) {
        return nullptr;
    }

    for (int i = 0; i < count; ++i) {
        const char* type = ASensor_getStringType(list[i]);
        if (type != nullptr && stringType == type) {
            return list[i];
        }
    }

    return nullptr;
}

const char* safeStr(const char* s) {
    return s != nullptr ? s : "(null)";
}
}  // namespace

SensorListener::SensorListener(int32_t sensorType, EventCallback callback, int32_t samplingPeriodUs)
    : mSensorType(sensorType),
      mCallback(std::move(callback)),
      mSamplingPeriodUs(samplingPeriodUs),
      mRunning(false) {}

SensorListener::SensorListener(const std::string& sensorStringType, EventCallback callback,
                               int32_t samplingPeriodUs)
    : mSensorStringType(sensorStringType),
      mCallback(std::move(callback)),
      mSamplingPeriodUs(samplingPeriodUs),
      mRunning(false) {}

SensorListener::~SensorListener() {
    stop();
}

void SensorListener::start() {
    std::lock_guard<std::mutex> lock(mMutex);

    if (mRunning) {
        return;
    }

    if (mThread.joinable()) {
        mThread.join();
    }

    {
        std::lock_guard<std::mutex> statsLock(mStatsMutex);
        ++mStats.startCount;
        mStats.lastError.clear();
        mStats.enabled = false;
        mStats.effectivePeriodUs.reset();
    }

    mRunning = true;
    mThread = std::thread(&SensorListener::listenerLoop, this);
}

void SensorListener::stop() {
    std::lock_guard<std::mutex> lock(mMutex);

    {
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mRunning = false;
        if (mLooper != nullptr) {
            ALooper_wake(mLooper);
        }
    }

    if (mThread.joinable() && mThread.get_id() != std::this_thread::get_id()) {
        mThread.join();
    }
}

void SensorListener::dump(int fd, const char** args, uint32_t numArgs) const {
    Stats stats;
    const bool running = mRunning.load();
    {
        std::lock_guard<std::mutex> lock(mStatsMutex);
        stats = mStats;
    }

    dprintf(fd, "    SensorListener:\n");
    if (mSensorType.has_value()) {
        dprintf(fd, "      requested type: %d\n", *mSensorType);
    } else if (mSensorStringType.has_value()) {
        dprintf(fd, "      requested string type: %s\n", mSensorStringType->c_str());
    }
    dprintf(fd, "      requested sampling period: %d us\n", mSamplingPeriodUs);
    dprintf(fd, "      running: %s (starts: %llu)\n", running ? "true" : "false",
            static_cast<unsigned long long>(stats.startCount));
    dprintf(fd, "      enabled: %s\n", stats.enabled ? "true" : "false");
    if (stats.effectivePeriodUs.has_value()) {
        dprintf(fd, "      effective event rate: %d us\n", *stats.effectivePeriodUs);
    }
    if (!stats.lastError.empty()) {
        dprintf(fd, "      last error: %s\n", stats.lastError.c_str());
    }

    bool sensorFound = stats.resolvedSensor.has_value();
    if (stats.resolvedSensor.has_value()) {
        const auto& s = *stats.resolvedSensor;
        dprintf(fd, "      resolved sensor:\n");
        dprintf(fd, "        name: %s\n", s.name.c_str());
        dprintf(fd, "        vendor: %s\n", s.vendor.c_str());
        dprintf(fd, "        type: %d\n", s.type);
        dprintf(fd, "        string type: %s\n", s.stringType.c_str());
        dprintf(fd, "        reporting mode: %s (%d)\n", reportingModeToString(s.reportingMode),
                s.reportingMode);
        dprintf(fd, "        min delay: %d us\n", s.minDelayUs);
        dprintf(fd, "        wake-up: %s\n", s.isWakeUp ? "true" : "false");
    } else {
        // Probe availability on demand so dump is informative even before first start()
        ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
        const ASensor* sensor = findSensor(manager);
        if (sensor != nullptr) {
            sensorFound = true;
            dprintf(fd, "      resolved sensor (probed):\n");
            dprintf(fd, "        name: %s\n", safeStr(ASensor_getName(sensor)));
            dprintf(fd, "        vendor: %s\n", safeStr(ASensor_getVendor(sensor)));
            dprintf(fd, "        type: %d\n", ASensor_getType(sensor));
            dprintf(fd, "        string type: %s\n", safeStr(ASensor_getStringType(sensor)));
            const int32_t mode = ASensor_getReportingMode(sensor);
            dprintf(fd, "        reporting mode: %s (%d)\n", reportingModeToString(mode), mode);
            dprintf(fd, "        min delay: %d us\n", ASensor_getMinDelay(sensor));
            dprintf(fd, "        wake-up: %s\n", ASensor_isWakeUpSensor(sensor) ? "true" : "false");
        } else {
            dprintf(fd, "      resolved sensor: (not found)\n");
        }
    }

    dprintf(fd, "      poll wakeups: %llu (last ident: %d)\n",
            static_cast<unsigned long long>(stats.pollWakeups), stats.lastPollIdent);
    dprintf(fd, "      events received: %llu\n",
            static_cast<unsigned long long>(stats.eventCount));
    if (stats.lastEvent.has_value()) {
        const auto& ev = *stats.lastEvent;
        dprintf(fd, "      last event: ts=%lld ns type=%d data=[%.4f, %.4f, %.4f, %.4f]\n",
                static_cast<long long>(ev.timestampNs), ev.type, ev.data[0], ev.data[1], ev.data[2],
                ev.data[3]);
    }

    bool dumpSensors = !sensorFound;
    if (!dumpSensors && args != nullptr) {
        for (uint32_t i = 0; i < numArgs; ++i) {
            if (args[i] != nullptr && std::strcmp(args[i], "sensors") == 0) {
                dumpSensors = true;
                break;
            }
        }
    }
    if (dumpSensors) {
        dumpAvailableSensors(fd);
    }
}

bool SensorListener::isSensorAvailable(int32_t sensorType) {
    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    return findSensorByType(manager, sensorType) != nullptr;
}

bool SensorListener::isSensorAvailable(const std::string& sensorStringType) {
    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    return findSensorByStringType(manager, sensorStringType) != nullptr;
}

const ASensor* SensorListener::findSensor(ASensorManager* manager) const {
    if (manager == nullptr) {
        return nullptr;
    }

    if (mSensorType.has_value()) {
        return findSensorByType(manager, *mSensorType);
    }

    if (mSensorStringType.has_value()) {
        return findSensorByStringType(manager, *mSensorStringType);
    }

    return nullptr;
}

const char* SensorListener::reportingModeToString(int32_t mode) {
    switch (mode) {
        case AREPORTING_MODE_CONTINUOUS:
            return "CONTINUOUS";
        case AREPORTING_MODE_ON_CHANGE:
            return "ON_CHANGE";
        case AREPORTING_MODE_ONE_SHOT:
            return "ONE_SHOT";
        case AREPORTING_MODE_SPECIAL_TRIGGER:
            return "SPECIAL_TRIGGER";
        default:
            return "UNKNOWN";
    }
}

void SensorListener::dumpAvailableSensors(int fd) {
    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    if (manager == nullptr) {
        dprintf(fd, "      available sensors: (ASensorManager unavailable)\n");
        return;
    }

    ASensorList list = nullptr;
    int count = ASensorManager_getSensorList(manager, &list);
    if (count < 0 || list == nullptr) {
        dprintf(fd, "      available sensors: (getSensorList failed: %d)\n", count);
        return;
    }

    dprintf(fd, "      available sensors (%d):\n", count);
    for (int i = 0; i < count; ++i) {
        const ASensor* s = list[i];
        if (s == nullptr) {
            continue;
        }
        const int32_t mode = ASensor_getReportingMode(s);
        dprintf(fd, "        [%d] type=%d stringType=\"%s\" name=\"%s\" mode=%s wakeUp=%s\n", i,
                ASensor_getType(s), safeStr(ASensor_getStringType(s)), safeStr(ASensor_getName(s)),
                reportingModeToString(mode), ASensor_isWakeUpSensor(s) ? "true" : "false");
    }
}

void SensorListener::listenerLoop() {
    auto recordError = [this](const std::string& msg) {
        LOG(ERROR) << msg;
        std::lock_guard<std::mutex> statsLock(mStatsMutex);
        mStats.lastError = msg;
    };

    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    if (manager == nullptr) {
        recordError("Failed to acquire ASensorManager");
        mRunning = false;
        return;
    }

    const ASensor* sensor = findSensor(manager);
    if (sensor == nullptr) {
        if (mSensorType.has_value()) {
            recordError("Sensor not found for type " + std::to_string(*mSensorType));
        } else if (mSensorStringType.has_value()) {
            recordError("Sensor not found for string type " + *mSensorStringType);
        } else {
            recordError("Sensor not configured");
        }
        mRunning = false;
        return;
    }

    {
        SensorInfo info;
        info.name = safeStr(ASensor_getName(sensor));
        info.vendor = safeStr(ASensor_getVendor(sensor));
        info.type = ASensor_getType(sensor);
        info.stringType = safeStr(ASensor_getStringType(sensor));
        info.reportingMode = ASensor_getReportingMode(sensor);
        info.minDelayUs = ASensor_getMinDelay(sensor);
        info.isWakeUp = ASensor_isWakeUpSensor(sensor);

        std::lock_guard<std::mutex> statsLock(mStatsMutex);
        mStats.resolvedSensor = std::move(info);
    }

    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (looper == nullptr) {
        recordError("Failed to prepare ALooper");
        mRunning = false;
        return;
    }

    {
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        if (!mRunning) {
            return;
        }
        mLooper = looper;
    }

    ASensorEventQueue* queue =
            ASensorManager_createEventQueue(manager, looper, kLooperId, nullptr, nullptr);
    if (queue == nullptr) {
        recordError("Failed to create ASensorEventQueue");
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
        mRunning = false;
        return;
    }

    int enableRc = ASensorEventQueue_enableSensor(queue, sensor);
    if (enableRc < 0) {
        recordError("ASensorEventQueue_enableSensor failed: " + std::to_string(enableRc));
        ASensorManager_destroyEventQueue(manager, queue);
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
        mRunning = false;
        return;
    }

    {
        std::lock_guard<std::mutex> statsLock(mStatsMutex);
        mStats.enabled = true;
    }

    if (mSamplingPeriodUs > 0 && ASensor_getReportingMode(sensor) != AREPORTING_MODE_ONE_SHOT) {
        const int32_t minDelay = ASensor_getMinDelay(sensor);
        const int32_t periodUs =
                minDelay > 0 ? std::max(mSamplingPeriodUs, minDelay) : mSamplingPeriodUs;
        int rateRc = ASensorEventQueue_setEventRate(queue, sensor, periodUs);
        if (rateRc < 0) {
            LOG(WARNING) << "Failed to set sensor event rate to " << periodUs
                         << " us (rc=" << rateRc << ")";
        } else {
            std::lock_guard<std::mutex> statsLock(mStatsMutex);
            mStats.effectivePeriodUs = periodUs;
        }
    }

    ASensorEvent events[kMaxEvents];
    while (mRunning) {
        int ident = ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
        {
            std::lock_guard<std::mutex> statsLock(mStatsMutex);
            ++mStats.pollWakeups;
            mStats.lastPollIdent = ident;
        }

        if (ident == ALOOPER_POLL_ERROR) {
            recordError("ALooper_pollOnce failed");
            break;
        }
        if (ident == kLooperId || ident == ALOOPER_POLL_CALLBACK) {
            ssize_t count;
            while (mRunning &&
                   (count = ASensorEventQueue_getEvents(queue, events, kMaxEvents)) > 0) {
                {
                    const ASensorEvent& last = events[count - 1];
                    LastEvent le;
                    le.timestampNs = last.timestamp;
                    le.type = last.type;
                    le.data = {last.data[0], last.data[1], last.data[2], last.data[3]};

                    std::lock_guard<std::mutex> statsLock(mStatsMutex);
                    mStats.eventCount += static_cast<uint64_t>(count);
                    mStats.lastEvent = le;
                }

                for (ssize_t i = 0; i < count && mRunning; ++i) {
                    if (mCallback) {
                        mCallback(events[i]);
                    }
                }
            }
        }
    }

    ASensorEventQueue_disableSensor(queue, sensor);
    ASensorManager_destroyEventQueue(manager, queue);

    {
        std::lock_guard<std::mutex> statsLock(mStatsMutex);
        mStats.enabled = false;
    }

    {
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
    }
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
