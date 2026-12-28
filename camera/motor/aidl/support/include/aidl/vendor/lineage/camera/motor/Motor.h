/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/CameraFacing.h>
#include <aidl/vendor/lineage/camera/motor/CameraFilter.h>
#include <aidl/vendor/lineage/camera/motor/MotorError.h>
#include <android/binder_auto_utils.h>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Base class representing a single physical popup camera motor that controls one or more
 * Android Camera2 API camera IDs.
 *
 * Manages open-camera tracking, asynchronous motor actuation on a dedicated worker thread,
 * close debouncing, fall retraction, retries, and serialized calibration.
 */
class Motor {
  public:
    class EventListener {
      public:
        virtual ~EventListener() = default;
        virtual void onMotorError(const std::string& cameraId, MotorError error) = 0;
        virtual void onMotorCalibrationNeeded(const std::string& cameraId) = 0;
        virtual void onMotorFallRetracted(const std::string& cameraId) = 0;
    };

    enum class State {
        RETRACTED,
        EXTENDING,
        EXTENDED,
        RETRACTING,
        CALIBRATING,
    };

    static constexpr std::chrono::milliseconds kDefaultCloseDebounce{500};

    Motor() = delete;
    Motor(const Motor&) = delete;

    /**
     * Construct a motor observing cameras matching the given filter.
     *
     * @param filter CameraFilter describing which cameras this motor controls
     * @param closeDebounce Delay before retracting after all cameras controlled by this motor
     *                      are closed (0ms disables debouncing)
     */
    explicit Motor(CameraFilter filter,
                   std::chrono::milliseconds closeDebounce = kDefaultCloseDebounce);

    /**
     * Construct a motor observing cameras matching ANY of the given filters (logical OR).
     *
     * @param filters List of CameraFilter rules describing which cameras this motor controls
     * @param closeDebounce Delay before retracting after all cameras controlled by this motor
     *                      are closed (0ms disables debouncing)
     */
    explicit Motor(std::vector<CameraFilter> filters,
                   std::chrono::milliseconds closeDebounce = kDefaultCloseDebounce);

    /**
     * Construct a motor controlling the given Camera2 API camera IDs.
     *
     * @param cameraIds List of Camera2 API camera IDs controlled by this motor
     * @param closeDebounce Delay before retracting after all cameras controlled by this motor
     *                      are closed (0ms disables debouncing)
     */
    explicit Motor(std::vector<std::string> cameraIds,
                   std::chrono::milliseconds closeDebounce = kDefaultCloseDebounce);

    /**
     * Construct a motor controlling all cameras with the given facing direction.
     *
     * @param facing The CameraFacing controlled by this motor (e.g. CameraFacing::FRONT)
     * @param closeDebounce Delay before retracting after all cameras controlled by this motor
     *                      are closed (0ms disables debouncing)
     */
    explicit Motor(CameraFacing facing,
                   std::chrono::milliseconds closeDebounce = kDefaultCloseDebounce);

    virtual ~Motor();

    /**
     * Add an additional filter rule (combined with existing filters via logical OR).
     */
    void addFilter(CameraFilter filter);

    std::vector<CameraFilter> getFilters() const;
    std::vector<std::string> getCameraIds() const;
    bool controlsCamera(const std::string& cameraId) const;
    bool matchesCamera(const std::string& cameraId, CameraFacing facing) const;

    void setEventListener(EventListener* listener);

    /**
     * Start the background motor worker thread. Called automatically by CameraMotor::addMotor().
     */
    void start();

    /**
     * Stop the background motor worker thread. Subclasses that hold resources accessed inside
     * onExtend() / onRetract() should also call stop() in their destructor.
     */
    void stop();

    void onCameraOpened(const std::string& cameraId, CameraFacing facing);
    void onCameraClosed(const std::string& cameraId);
    void retry();
    ::ndk::ScopedAStatus calibrate();

    virtual void dump(int fd, const char** args, uint32_t numArgs) const;

  protected:
    /**
     * Extend (pop up) the camera motor. Called on the motor worker thread.
     *
     * @return std::nullopt on success, or a MotorError on failure
     */
    virtual std::optional<MotorError> onExtend() = 0;

    /**
     * Retract (take back) the camera motor. Called on the motor worker thread.
     *
     * @return std::nullopt on success, or a MotorError on failure
     */
    virtual std::optional<MotorError> onRetract() = 0;

    /**
     * Perform a hardware calibration cycle. Called synchronously from calibrate(), serialized
     * against extend/retract operations.
     *
     * Default implementation reports EX_UNSUPPORTED_OPERATION.
     *
     * @return ScopedAStatus::ok() on success, or an appropriate AIDL error status
     */
    virtual ::ndk::ScopedAStatus onCalibrate();

    /**
     * Optional hook called right after the motor finishes extending.
     * Useful for starting a FallDetector / SensorListener.
     */
    virtual void onExtended() {}

    /**
     * Optional hook called right after the motor finishes retracting (or after a forced retract).
     * Useful for stopping a FallDetector / SensorListener.
     */
    virtual void onRetracted() {}

    /**
     * Trigger immediate retraction due to a detected device fall.
     * Safe to call from any thread (e.g. a FallDetector / SensorListener callback).
     */
    void handleFallDetected();

    /**
     * Inform the motor state machine that the extended camera was externally forced back into
     * the retracted position (e.g. pushed down by hand), and report MotorError::FORCED_RETRACT.
     */
    void handleForcedRetract();

    /**
     * Notify the framework of a motor error for this motor's primary camera ID.
     */
    void notifyError(MotorError error);

    /**
     * Notify the framework that this motor requires calibration.
     */
    void notifyCalibrationNeeded();

    /**
     * Notify the framework that this motor was retracted due to a device fall.
     */
    void notifyFallRetracted();

    State getState() const;
    bool hasOpenCameras() const;
    std::map<std::string, CameraFacing> getOpenCameras() const;

    static const char* stateToString(State state);

  private:
    void workerLoop();
    bool matchesCameraLocked(const std::string& cameraId, CameraFacing facing) const;
    void addStaticCameraIdsLocked(const CameraFilter& filter);
    std::string primaryCameraId() const;

    std::chrono::milliseconds mCloseDebounce;

    mutable std::mutex mListenerMutex;
    EventListener* mListener = nullptr;
    bool mPendingCalibrationNeeded = false;

    mutable std::mutex mMutex;
    std::condition_variable mCv;
    std::condition_variable mStateCv;

    std::vector<CameraFilter> mFilters;
    std::vector<std::string> mCameraIds;
    std::set<std::string> mCameraIdSet;

    std::map<std::string, CameraFacing> mOpenCameras;
    State mState = State::RETRACTED;
    bool mFallRetracted = false;
    bool mPendingFallRetract = false;
    bool mErrorBlocked = false;
    bool mRetractPending = false;
    std::chrono::steady_clock::time_point mRetractDeadline{};
    bool mCalibrating = false;

    bool mRunning = false;
    bool mStop = false;
    std::thread mWorkerThread;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
