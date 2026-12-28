/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/Motor.h>

#define LOG_TAG "Motor"

#include <android-base/logging.h>
#include <cstdio>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

Motor::Motor(CameraFilter filter, std::chrono::milliseconds closeDebounce)
    : Motor(std::vector<CameraFilter>{std::move(filter)}, closeDebounce) {}

Motor::Motor(std::vector<CameraFilter> filters, std::chrono::milliseconds closeDebounce)
    : mCloseDebounce(closeDebounce) {
    for (auto& filter : filters) {
        if (!filter.isEmpty()) {
            addStaticCameraIdsLocked(filter);
            mFilters.push_back(std::move(filter));
        }
    }
    if (mFilters.empty()) {
        LOG(WARNING) << "Motor created with no active camera filters";
    }
}

Motor::Motor(std::vector<std::string> cameraIds, std::chrono::milliseconds closeDebounce)
    : mCloseDebounce(closeDebounce) {
    // Preserve caller-provided ordering for primaryCameraId()
    for (const auto& id : cameraIds) {
        if (mCameraIdSet.insert(id).second) {
            mCameraIds.push_back(id);
        }
    }
    CameraFilter filter = CameraFilter::byIds(cameraIds);
    if (!filter.isEmpty()) {
        mFilters.push_back(std::move(filter));
    } else {
        LOG(WARNING) << "Motor created with empty camera ID list";
    }
}

Motor::Motor(CameraFacing facing, std::chrono::milliseconds closeDebounce)
    : Motor(CameraFilter::byFacing(facing), closeDebounce) {}

Motor::~Motor() {
    stop();
}

void Motor::addFilter(CameraFilter filter) {
    if (filter.isEmpty()) {
        return;
    }

    std::lock_guard<std::mutex> lock(mMutex);
    addStaticCameraIdsLocked(filter);
    mFilters.push_back(std::move(filter));
}

std::vector<CameraFilter> Motor::getFilters() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mFilters;
}

std::vector<std::string> Motor::getCameraIds() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mCameraIds;
}

bool Motor::controlsCamera(const std::string& cameraId) const {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mCameraIdSet.find(cameraId) != mCameraIdSet.end()) {
        return true;
    }
    return cameraId.empty() && mCameraIds.empty() && !mFilters.empty();
}

bool Motor::matchesCamera(const std::string& cameraId, CameraFacing facing) const {
    std::lock_guard<std::mutex> lock(mMutex);
    return matchesCameraLocked(cameraId, facing);
}

void Motor::setEventListener(EventListener* listener) {
    const std::string cameraId = primaryCameraId();
    std::lock_guard<std::mutex> lock(mListenerMutex);
    mListener = listener;
    if (mListener != nullptr && mPendingCalibrationNeeded) {
        mPendingCalibrationNeeded = false;
        mListener->onMotorCalibrationNeeded(cameraId);
    }
}

void Motor::start() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mRunning) {
        return;
    }

    if (mWorkerThread.joinable()) {
        mWorkerThread.join();
    }

    mStop = false;
    mRunning = true;
    mWorkerThread = std::thread(&Motor::workerLoop, this);
}

void Motor::stop() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mRunning && !mWorkerThread.joinable()) {
            return;
        }
        mStop = true;
        mRunning = false;
    }

    mCv.notify_all();
    mStateCv.notify_all();

    if (mWorkerThread.joinable() && mWorkerThread.get_id() != std::this_thread::get_id()) {
        mWorkerThread.join();
    }
}

void Motor::onCameraOpened(const std::string& cameraId, CameraFacing facing) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!matchesCameraLocked(cameraId, facing)) {
            return;
        }
        if (mCameraIdSet.insert(cameraId).second) {
            mCameraIds.push_back(cameraId);
        }
        mOpenCameras[cameraId] = facing;
        mRetractPending = false;
        mErrorBlocked = false;
    }

    mCv.notify_one();
}

void Motor::onCameraClosed(const std::string& cameraId) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mOpenCameras.erase(cameraId) == 0) {
            return;
        }
        if (mOpenCameras.empty()) {
            mFallRetracted = false;
            mErrorBlocked = false;
            if (mCloseDebounce > std::chrono::milliseconds::zero() &&
                (mState == State::EXTENDED || mState == State::EXTENDING)) {
                mRetractPending = true;
                mRetractDeadline = std::chrono::steady_clock::now() + mCloseDebounce;
            } else {
                mRetractPending = false;
            }
        }
    }

    mCv.notify_one();
}

void Motor::retry() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mFallRetracted = false;
        mPendingFallRetract = false;
        mErrorBlocked = false;
        mRetractPending = false;
    }

    mCv.notify_one();
}

::ndk::ScopedAStatus Motor::calibrate() {
    State previousState;
    {
        std::unique_lock<std::mutex> lock(mMutex);
        if (mCalibrating) {
            return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }

        mCalibrating = true;
        mRetractPending = false;
        mPendingFallRetract = false;
        mCv.notify_one();

        mStateCv.wait(lock, [this]() {
            return mStop || (mState != State::EXTENDING && mState != State::RETRACTING);
        });

        if (mStop) {
            mCalibrating = false;
            mCv.notify_one();
            return ::ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }

        previousState = mState;
        mState = State::CALIBRATING;
    }

    ::ndk::ScopedAStatus status = onCalibrate();

    bool notifyRetractedHook = false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mCalibrating = false;

        const binder_exception_t ex = status.getExceptionCode();
        if (ex == EX_UNSUPPORTED_OPERATION || ex == EX_ILLEGAL_STATE) {
            mState = previousState;
        } else {
            mState = State::RETRACTED;
            mErrorBlocked = !status.isOk();
            mFallRetracted = false;
            notifyRetractedHook = (previousState == State::EXTENDED);
        }
    }

    if (status.isOk()) {
        std::lock_guard<std::mutex> listenerLock(mListenerMutex);
        mPendingCalibrationNeeded = false;
    }

    if (notifyRetractedHook) {
        onRetracted();
    }

    mCv.notify_one();
    mStateCv.notify_all();
    return status;
}

void Motor::dump(int fd, const char** /*args*/, uint32_t /*numArgs*/) const {
    std::vector<CameraFilter> filters;
    std::vector<std::string> cameraIds;
    State state;
    std::map<std::string, CameraFacing> openCameras;
    bool fallRetracted;
    bool errorBlocked;
    bool retractPending;
    bool calibrating;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        filters = mFilters;
        cameraIds = mCameraIds;
        state = mState;
        openCameras = mOpenCameras;
        fallRetracted = mFallRetracted;
        errorBlocked = mErrorBlocked;
        retractPending = mRetractPending;
        calibrating = mCalibrating;
    }

    dprintf(fd, "  Motor:\n");
    dprintf(fd, "    filters:\n");
    if (filters.empty()) {
        dprintf(fd, "      (none)\n");
    } else {
        for (const auto& filter : filters) {
            dprintf(fd, "      %s\n", filter.toString().c_str());
        }
    }
    dprintf(fd, "    camera IDs:");
    if (cameraIds.empty()) {
        dprintf(fd, " (none)");
    } else {
        for (const auto& id : cameraIds) {
            dprintf(fd, " %s", id.c_str());
        }
    }
    dprintf(fd, "\n");
    dprintf(fd, "    state: %s\n", stateToString(state));
    dprintf(fd, "    close debounce: %lld ms\n", static_cast<long long>(mCloseDebounce.count()));
    dprintf(fd, "    open cameras:");
    if (openCameras.empty()) {
        dprintf(fd, " (none)");
    } else {
        for (const auto& [id, facing] : openCameras) {
            dprintf(fd, " %s(%s)", id.c_str(), toString(facing).c_str());
        }
    }
    dprintf(fd, "\n");
    dprintf(fd, "    fall retracted: %s\n", fallRetracted ? "true" : "false");
    dprintf(fd, "    error blocked: %s\n", errorBlocked ? "true" : "false");
    dprintf(fd, "    retract pending: %s\n", retractPending ? "true" : "false");
    dprintf(fd, "    calibrating: %s\n", calibrating ? "true" : "false");
}

::ndk::ScopedAStatus Motor::onCalibrate() {
    return ::ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

void Motor::handleFallDetected() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mState != State::EXTENDED && mState != State::EXTENDING) {
            return;
        }
        mFallRetracted = true;
        mPendingFallRetract = true;
        mRetractPending = false;
        mErrorBlocked = false;
    }

    mCv.notify_one();
}

void Motor::handleForcedRetract() {
    bool wasExtended = false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mState == State::EXTENDED) {
            wasExtended = true;
            mState = State::RETRACTED;
        }
        mRetractPending = false;
        mErrorBlocked = !mOpenCameras.empty();
    }

    if (wasExtended) {
        onRetracted();
    }

    notifyError(MotorError::FORCED_RETRACT);
    mStateCv.notify_all();
}

void Motor::notifyError(MotorError error) {
    const std::string cameraId = primaryCameraId();
    std::lock_guard<std::mutex> lock(mListenerMutex);
    if (mListener != nullptr) {
        mListener->onMotorError(cameraId, error);
    }
}

void Motor::notifyCalibrationNeeded() {
    const std::string cameraId = primaryCameraId();
    std::lock_guard<std::mutex> lock(mListenerMutex);
    if (mListener != nullptr) {
        mListener->onMotorCalibrationNeeded(cameraId);
    } else {
        mPendingCalibrationNeeded = true;
    }
}

void Motor::notifyFallRetracted() {
    const std::string cameraId = primaryCameraId();
    std::lock_guard<std::mutex> lock(mListenerMutex);
    if (mListener != nullptr) {
        mListener->onMotorFallRetracted(cameraId);
    }
}

Motor::State Motor::getState() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mState;
}

bool Motor::hasOpenCameras() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return !mOpenCameras.empty();
}

std::map<std::string, CameraFacing> Motor::getOpenCameras() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mOpenCameras;
}

const char* Motor::stateToString(State state) {
    switch (state) {
        case State::RETRACTED:
            return "RETRACTED";
        case State::EXTENDING:
            return "EXTENDING";
        case State::EXTENDED:
            return "EXTENDED";
        case State::RETRACTING:
            return "RETRACTING";
        case State::CALIBRATING:
            return "CALIBRATING";
    }
    return "UNKNOWN";
}

bool Motor::matchesCameraLocked(const std::string& cameraId, CameraFacing facing) const {
    for (const auto& filter : mFilters) {
        if (filter.matches(cameraId, facing)) {
            return true;
        }
    }
    return false;
}

void Motor::addStaticCameraIdsLocked(const CameraFilter& filter) {
    for (const auto& id : filter.getStaticCameraIds()) {
        if (mCameraIdSet.insert(id).second) {
            mCameraIds.push_back(id);
        }
    }
}

std::string Motor::primaryCameraId() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mCameraIds.empty() ? std::string() : mCameraIds.front();
}

void Motor::workerLoop() {
    std::unique_lock<std::mutex> lock(mMutex);

    while (!mStop) {
        if (mCalibrating) {
            mCv.wait(lock, [this]() { return mStop || !mCalibrating; });
            continue;
        }

        if (mPendingFallRetract) {
            mPendingFallRetract = false;
            mRetractPending = false;
            if (mState == State::EXTENDED) {
                mState = State::RETRACTING;
                lock.unlock();

                std::optional<MotorError> err = onRetract();

                lock.lock();
                if (!err.has_value()) {
                    mState = State::RETRACTED;
                    mErrorBlocked = false;
                    mStateCv.notify_all();
                    lock.unlock();
                    onRetracted();
                    notifyFallRetracted();
                    lock.lock();
                } else {
                    mState = State::EXTENDED;
                    mErrorBlocked = true;
                    mStateCv.notify_all();
                    lock.unlock();
                    notifyError(*err);
                    lock.lock();
                }
                continue;
            }
        }

        const bool wantExtended = !mOpenCameras.empty() && !mFallRetracted;

        if (!mErrorBlocked) {
            if (wantExtended && mState == State::RETRACTED) {
                mRetractPending = false;
                mState = State::EXTENDING;
                lock.unlock();

                std::optional<MotorError> err = onExtend();

                lock.lock();
                if (!err.has_value()) {
                    mState = State::EXTENDED;
                    mErrorBlocked = false;
                    mStateCv.notify_all();
                    lock.unlock();
                    onExtended();
                    lock.lock();
                } else {
                    mState = State::RETRACTED;
                    mErrorBlocked = true;
                    mStateCv.notify_all();
                    lock.unlock();
                    notifyError(*err);
                    lock.lock();
                }
                continue;
            }

            if (!wantExtended && mState == State::EXTENDED) {
                if (mRetractPending) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now < mRetractDeadline) {
                        mCv.wait_until(lock, mRetractDeadline);
                        continue;
                    }
                    mRetractPending = false;
                }

                mState = State::RETRACTING;
                lock.unlock();

                std::optional<MotorError> err = onRetract();

                lock.lock();
                if (!err.has_value()) {
                    mState = State::RETRACTED;
                    mErrorBlocked = false;
                    mStateCv.notify_all();
                    lock.unlock();
                    onRetracted();
                    lock.lock();
                } else {
                    mState = State::EXTENDED;
                    mErrorBlocked = true;
                    mStateCv.notify_all();
                    lock.unlock();
                    notifyError(*err);
                    lock.lock();
                }
                continue;
            }
        }

        mCv.wait(lock);
    }
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
