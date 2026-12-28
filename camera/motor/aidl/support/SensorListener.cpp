/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/SensorListener.h>

#define LOG_TAG "SensorListener"

#include <android-base/logging.h>
#include <algorithm>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

namespace {
constexpr int kLooperId = 1;
constexpr size_t kMaxEvents = 16;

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

bool SensorListener::isSensorAvailable(int32_t sensorType) {
    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    if (manager == nullptr) {
        return false;
    }
    return ASensorManager_getDefaultSensor(manager, sensorType) != nullptr;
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
        return ASensorManager_getDefaultSensor(manager, *mSensorType);
    }

    if (mSensorStringType.has_value()) {
        return findSensorByStringType(manager, *mSensorStringType);
    }

    return nullptr;
}

void SensorListener::listenerLoop() {
    ASensorManager* manager = ASensorManager_getInstanceForPackage(nullptr);
    if (manager == nullptr) {
        LOG(ERROR) << "Failed to acquire ASensorManager";
        mRunning = false;
        return;
    }

    const ASensor* sensor = findSensor(manager);
    if (sensor == nullptr) {
        if (mSensorType.has_value()) {
            LOG(ERROR) << "Sensor not found for type " << *mSensorType;
        } else if (mSensorStringType.has_value()) {
            LOG(ERROR) << "Sensor not found for string type " << *mSensorStringType;
        }
        mRunning = false;
        return;
    }

    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (looper == nullptr) {
        LOG(ERROR) << "Failed to prepare ALooper";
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
        LOG(ERROR) << "Failed to create ASensorEventQueue";
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
        mRunning = false;
        return;
    }

    if (ASensorEventQueue_enableSensor(queue, sensor) < 0) {
        LOG(ERROR) << "Failed to enable sensor";
        ASensorManager_destroyEventQueue(manager, queue);
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
        mRunning = false;
        return;
    }

    if (mSamplingPeriodUs > 0 && ASensor_getReportingMode(sensor) != AREPORTING_MODE_ONE_SHOT) {
        const int32_t minDelay = ASensor_getMinDelay(sensor);
        const int32_t periodUs =
                minDelay > 0 ? std::max(mSamplingPeriodUs, minDelay) : mSamplingPeriodUs;
        if (ASensorEventQueue_setEventRate(queue, sensor, periodUs) < 0) {
            LOG(WARNING) << "Failed to set sensor event rate to " << periodUs << " us";
        }
    }

    ASensorEvent events[kMaxEvents];
    while (mRunning) {
        int ident = ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
        if (ident == ALOOPER_POLL_ERROR) {
            LOG(ERROR) << "ALooper_pollOnce failed";
            break;
        }
        if (ident == kLooperId) {
            ssize_t count;
            while (mRunning &&
                   (count = ASensorEventQueue_getEvents(queue, events, kMaxEvents)) > 0) {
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
        std::lock_guard<std::mutex> looperLock(mLooperMutex);
        mLooper = nullptr;
    }
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
