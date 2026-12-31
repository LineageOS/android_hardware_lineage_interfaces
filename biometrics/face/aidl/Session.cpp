/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include "Session.h"

#include <android-base/logging.h>
#include <android/native_window_aidl.h>
#include <unistd.h>
#include <util/CancellationSignal.h>

#include <algorithm>
#include <cstdlib>
#include <thread>

namespace aidl::android::hardware::biometrics::face {

using namespace std::chrono_literals;
using ::aidl::android::hardware::NativeWindow;

namespace {

constexpr auto kAuthTimeout = 5s;
// Spreads the checked frames evenly, regardless of how fast the engine is.
constexpr auto kAuthInterval = 75ms;
constexpr auto kEnrollTimeout = 60s;
// Hints fade out in the settings, so they have to be repeated.
constexpr auto kEnrollHintInterval = 1s;
constexpr auto kChallengeTimeout = 10min;
// Android CDD 7.3.10, C-1-8 limits convenience sensors to three failed attempts.
constexpr int kLockoutFailures = 3;

bool isAuthToken(const keymaster::HardwareAuthToken& hat) {
    // The framework owns token verification for this convenience HAL.
    return hat.userId != 0 && hat.timestamp.milliSeconds > 0 && hat.mac.size() == 32 &&
           std::any_of(hat.mac.begin(), hat.mac.end(), [](uint8_t b) { return b != 0; });
}

bool isCredentialToken(const keymaster::HardwareAuthToken& hat) {
    return hat.authenticatorType == keymaster::HardwareAuthenticatorType::PASSWORD &&
           isAuthToken(hat);
}

// The framework also resets the lockout after a strong fingerprint match.
bool canResetLockout(const keymaster::HardwareAuthToken& hat) {
    return isCredentialToken(hat) ||
           (hat.authenticatorType == keymaster::HardwareAuthenticatorType::FINGERPRINT &&
            isAuthToken(hat));
}

AuthenticationFrame authFrame(AcquiredInfo info) {
    AuthenticationFrame frame;
    frame.data.acquiredInfo = info;
    return frame;
}

EnrollmentFrame enrollFrame(AcquiredInfo info, EnrollmentStage stage) {
    EnrollmentFrame frame;
    frame.stage = stage;
    frame.data.acquiredInfo = info;
    return frame;
}

class EngineUse {
  public:
    explicit EngineUse(AuthEngine& engine) : mEngine(engine) { mEngine.start(); }
    ~EngineUse() { mEngine.stop(); }

  private:
    AuthEngine& mEngine;
};

}  // namespace

Session::Session(std::shared_ptr<Hardware> hw, int32_t userId, std::shared_ptr<ISessionCallback> cb)
    : mHw(std::move(hw)),
      mDirectory("/data/vendor_de/" + std::to_string(userId) + "/facedata"),
      mTemplateDirectory("/data/vendor_ce/" + std::to_string(userId) + "/facedata"),
      mCb(std::move(cb)) {}

template <typename F>
ndk::ScopedAStatus Session::schedule(F op) {
    auto task = Callable::from([self = ref<Session>(), op = std::move(op)] { op(); });
    if (mClosed || !mHw->worker.schedule(std::move(task))) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::scheduleCancellable(
        std::function<void(const std::future<void>&)> op,
        std::shared_ptr<common::ICancellationSignal>* signal) {
    std::promise<void> promise;
    auto future = promise.get_future();
    *signal = SharedRefBase::make<CancellationSignal>(std::move(promise));
    return schedule([this, op = std::move(op), cancel = std::move(future)] {
        if (mClosed || shouldCancel(cancel)) {
            mCb->onError(Error::CANCELED, 0);
            return;
        }
        op(cancel);
    });
}

ndk::ScopedAStatus Session::generateChallenge() {
    return schedule([this] {
        auto now = ::android::base::boot_clock::now();
        std::erase_if(mChallenges, [now](const auto& entry) { return entry.second <= now; });
        int64_t challenge;
        arc4random_buf(&challenge, sizeof(challenge));
        mChallenges[challenge] = now + kChallengeTimeout;
        mCb->onChallengeGenerated(challenge);
    });
}

ndk::ScopedAStatus Session::revokeChallenge(int64_t challenge) {
    return schedule([this, challenge] {
        mChallenges.erase(challenge);
        mCb->onChallengeRevoked(challenge);
    });
}

// The directory can't be found by its name while the storage of the user is locked.
bool Session::canAccessTemplate() const {
    return access(mTemplateDirectory.c_str(), R_OK | W_OK | X_OK) == 0;
}

bool Session::hasValidChallenge(const keymaster::HardwareAuthToken& hat) const {
    auto challenge = mChallenges.find(hat.challenge);
    return challenge != mChallenges.end() && challenge->second > ::android::base::boot_clock::now();
}

ndk::ScopedAStatus Session::getEnrollmentConfig(EnrollmentType,
                                                std::vector<EnrollmentStageConfig>* return_val) {
    *return_val = {};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enroll(const keymaster::HardwareAuthToken& hat, EnrollmentType,
                                   const std::vector<Feature>& features,
                                   const std::optional<NativeHandle>&,
                                   std::shared_ptr<common::ICancellationSignal>* return_val) {
    return scheduleEnroll(hat, features, nullptr, return_val);
}

ndk::ScopedAStatus Session::scheduleEnroll(const keymaster::HardwareAuthToken& hat,
                                           const std::vector<Feature>& features,
                                           ANativeWindow* preview,
                                           std::shared_ptr<common::ICancellationSignal>* signal) {
    auto window = std::make_shared<NativeWindow>(preview);
    const bool diversePoses =
            std::ranges::find(features, Feature::REQUIRE_DIVERSE_POSES) != features.end();
    return scheduleCancellable(
            [this, hat, diversePoses, window](const std::future<void>& cancel) {
                doEnroll(hat, diversePoses, window->get(), cancel);
            },
            signal);
}

void Session::doEnroll(const keymaster::HardwareAuthToken& hat, bool diversePoses,
                       ANativeWindow* preview, const std::future<void>& cancel) {
    if (!isCredentialToken(hat) || !hasValidChallenge(hat)) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    auto enrollment = Enrollment::load(mDirectory);
    if (!enrollment || enrollment->id) {
        mCb->onError(enrollment ? Error::NO_SPACE : Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    if (!canAccessTemplate()) {
        mCb->onError(Error::HW_UNAVAILABLE, 0);
        return;
    }

    AuthEngine& auth = *mHw->auth;
    CameraSource& camera = mHw->camera;
    const bool engineReady = auth.init(mTemplateDirectory);
    const EngineUse use(auth);
    if (!engineReady || !camera.start(preview)) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    enrollment->id = arc4random_uniform(INT32_MAX) + 1;
    enrollment->secureUserId = hat.userId;
    auto deadline = std::chrono::steady_clock::now() + kEnrollTimeout;
    auto cancelled = [&] { return mClosed || shouldCancel(cancel); };

    std::vector<uint8_t> nv21;
    AuthEngine::Result result;
    int lastRemaining = AuthEngine::kEnrollFrames;
    AcquiredInfo lastInfo = AcquiredInfo::UNKNOWN;
    AcquiredInfo currentInfo = AcquiredInfo::UNKNOWN;
    std::chrono::steady_clock::time_point lastFrame, currentSince;
    bool started = false;

    while (camera.nextFrame(&nv21, deadline, cancelled)) {
        if (!started) {
            started = true;
            if (auto error = auth.beginEnroll(camera.sensorOrientation(), diversePoses)) {
                camera.stop();
                mCb->onError(*error, 0);
                return;
            }
            mCb->onEnrollmentFrame(enrollFrame(AcquiredInfo::FIRST_FRAME_RECEIVED,
                                               EnrollmentStage::FIRST_FRAME_RECEIVED));
        }
        result = auth.enroll({nv21.data(), CameraSource::kWidth, CameraSource::kHeight});
        if (result.error || result.done) break;
        const auto now = std::chrono::steady_clock::now();
        if (result.info != currentInfo) {
            currentInfo = result.info;
            currentSince = now;
        }
        // Blinking is not worth a hint.
        const bool ignored = result.info == AcquiredInfo::INSUFFICIENT &&
                             now - currentSince < kEnrollHintInterval;
        if (!ignored && (result.info != lastInfo || (result.info != AcquiredInfo::GOOD &&
                                                     now - lastFrame >= kEnrollHintInterval))) {
            mCb->onEnrollmentFrame(enrollFrame(result.info, result.stage));
            lastInfo = result.info;
            lastFrame = now;
        }
        if (result.remaining > 0 && result.remaining != lastRemaining) {
            mCb->onEnrollmentProgress(enrollment->id, result.remaining);
            lastRemaining = result.remaining;
        }
    }
    camera.stop();

    if (cancelled()) {
        result.error = Error::CANCELED;
    } else if (camera.failed()) {
        result.error = Error::UNABLE_TO_PROCESS;
    } else if (result.done) {
        if (!enrollment->save(mDirectory)) result.error = Error::UNABLE_TO_PROCESS;
    }
    if (!result.done || result.error) {
        if (started) auth.removeTemplate();
        mCb->onError(result.error.value_or(Error::TIMEOUT), 0);
        return;
    }

    mCb->onEnrollmentFrame(enrollFrame(AcquiredInfo::GOOD, EnrollmentStage::ENROLLMENT_FINISHED));
    mCb->onEnrollmentProgress(enrollment->id, 0);
}

ndk::ScopedAStatus Session::authenticate(int64_t,
                                         std::shared_ptr<common::ICancellationSignal>* return_val) {
    return scheduleCancellable([this](const auto& cancel) { doAuthenticate(cancel); }, return_val);
}

void Session::doAuthenticate(const std::future<void>& cancel) {
    auto enrollment = Enrollment::load(mDirectory);
    if (!enrollment || !enrollment->id) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    if (enrollment->failures >= kLockoutFailures) {
        mCb->onLockoutPermanent();
        return;
    }
    if (!canAccessTemplate()) {
        mCb->onError(Error::HW_UNAVAILABLE, 0);
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - start)
                .count();
    };

    AuthEngine& auth = *mHw->auth;
    CameraSource& camera = mHw->camera;
    const bool engineReady = auth.init(mTemplateDirectory);
    const EngineUse use(auth);
    const auto engineTime = elapsed();
    if (!engineReady || !camera.start(nullptr)) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    const auto cameraTime = elapsed();
    if (auto error =
                auth.beginAuthenticate(camera.sensorOrientation(), enrollment->requireAttention)) {
        camera.stop();
        mCb->onError(*error, 0);
        return;
    }

    int64_t firstFrame = -1, firstGood = -1;
    int frames = 0;

    auto deadline = std::chrono::steady_clock::now() + kAuthTimeout;
    auto cancelled = [&] { return mClosed || shouldCancel(cancel); };
    std::vector<uint8_t> nv21;
    AuthEngine::Result result;
    bool compared = false;
    AcquiredInfo lastInfo = AcquiredInfo::UNKNOWN;

    auto nextCheck = std::chrono::steady_clock::now();
    auto nextFrame = [&] {
        std::this_thread::sleep_until(nextCheck);
        if (!camera.nextFrame(&nv21, deadline, cancelled)) return false;
        nextCheck = std::chrono::steady_clock::now() + kAuthInterval;
        return true;
    };

    while (nextFrame()) {
        if (!frames++) firstFrame = elapsed();
        result = auth.authenticate({nv21.data(), CameraSource::kWidth, CameraSource::kHeight});
        if (result.error) break;
        if (firstGood < 0 && result.info == AcquiredInfo::GOOD) firstGood = elapsed();
        if (result.info != lastInfo) {
            mCb->onAuthenticationFrame(authFrame(result.info));
            lastInfo = result.info;
        }
        compared |= result.compared;
        if (result.done) break;
    }

    LOG(INFO) << "Authentication " << (result.done ? "matched" : "ended") << " after " << elapsed()
              << " ms: engine " << engineTime << ", camera " << cameraTime << ", first frame "
              << firstFrame << ", first good frame " << firstGood << ", " << frames << " frames";

    // Closing the camera is slow, report the match first.
    if (result.done && !cancelled()) {
        bool saved = true;
        if (enrollment->failures) {
            enrollment->failures = 0;
            saved = enrollment->save(mDirectory);
        }
        if (saved) {
            // The V4 callback takes a non-null HAT even for convenience sensors.
            mCb->onAuthenticationSucceeded(enrollment->id, keymaster::HardwareAuthToken{});
        } else {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        }
        camera.stop();
        return;
    }
    camera.stop();

    // Count mismatches of canceled attempts too, or canceling would allow unlimited tries.
    if (compared && !result.done) {
        enrollment->failures++;
        if (!enrollment->save(mDirectory)) {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
            return;
        }
    }

    if (result.done || cancelled()) {
        mCb->onError(Error::CANCELED, 0);
    } else if (camera.failed()) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
    } else if (result.error) {
        mCb->onError(*result.error, 0);
    } else if (!compared) {
        mCb->onError(Error::TIMEOUT, 0);
    } else if (enrollment->failures >= kLockoutFailures) {
        mCb->onLockoutPermanent();
    } else {
        mCb->onAuthenticationFailed();
    }
}

ndk::ScopedAStatus Session::detectInteraction(
        std::shared_ptr<common::ICancellationSignal>* return_val) {
    return scheduleCancellable([this](const auto&) { mCb->onError(Error::UNABLE_TO_PROCESS, 0); },
                               return_val);
}

ndk::ScopedAStatus Session::enumerateEnrollments() {
    return schedule([this] {
        auto enrollment = Enrollment::load(mDirectory);
        if (enrollment && enrollment->id) {
            mCb->onEnrollmentsEnumerated({enrollment->id});
        } else {
            mCb->onEnrollmentsEnumerated({});
        }
    });
}

ndk::ScopedAStatus Session::removeEnrollments(const std::vector<int32_t>& enrollmentIds) {
    return schedule([this, enrollmentIds] {
        auto enrollment = Enrollment::load(mDirectory);
        if (!enrollment) {
            mCb->onEnrollmentsRemoved({});
            return;
        }
        if (enrollment->id && std::find(enrollmentIds.begin(), enrollmentIds.end(),
                                        enrollment->id) != enrollmentIds.end()) {
            if (!canAccessTemplate() || !mHw->auth->init(mTemplateDirectory) ||
                !mHw->auth->removeTemplate() || !Enrollment::remove(mDirectory)) {
                mCb->onEnrollmentsRemoved({});
                return;
            }
            mHw->auth->deinit();
        }
        mCb->onEnrollmentsRemoved(enrollmentIds);
    });
}

ndk::ScopedAStatus Session::getFeatures() {
    return schedule([this] {
        auto enrollment = Enrollment::load(mDirectory);
        if (enrollment && enrollment->id) {
            std::vector<Feature> features;
            if (enrollment->requireAttention) features.push_back(Feature::REQUIRE_ATTENTION);
            mCb->onFeaturesRetrieved(features);
        } else {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        }
    });
}

ndk::ScopedAStatus Session::setFeature(const keymaster::HardwareAuthToken& hat, Feature feature,
                                       bool enabled) {
    return schedule([this, hat, feature, enabled] {
        auto enrollment = Enrollment::load(mDirectory);
        if (feature != Feature::REQUIRE_ATTENTION || !isCredentialToken(hat) ||
            !hasValidChallenge(hat) || !enrollment || !enrollment->id ||
            enrollment->secureUserId != hat.userId) {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
            return;
        }
        enrollment->requireAttention = enabled;
        if (!enrollment->save(mDirectory)) {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
            return;
        }
        mCb->onFeatureSet(feature);
    });
}

ndk::ScopedAStatus Session::getAuthenticatorId() {
    return schedule([this] { mCb->onAuthenticatorIdRetrieved(0); });
}

ndk::ScopedAStatus Session::invalidateAuthenticatorId() {
    return schedule([this] { mCb->onAuthenticatorIdInvalidated(0); });
}

ndk::ScopedAStatus Session::resetLockout(const keymaster::HardwareAuthToken& hat) {
    return schedule([this, hat] {
        auto enrollment = Enrollment::load(mDirectory);
        if (!enrollment || !canResetLockout(hat) ||
            (enrollment->id && enrollment->secureUserId != hat.userId)) {
            mCb->onError(Error::UNABLE_TO_PROCESS, 0);
            return;
        }
        if (enrollment->failures) {
            enrollment->failures = 0;
            if (!enrollment->save(mDirectory)) {
                mCb->onError(Error::UNABLE_TO_PROCESS, 0);
                return;
            }
        }
        mCb->onLockoutCleared();
    });
}

ndk::ScopedAStatus Session::close() {
    if (!mClosed.exchange(true)) {
        auto task = Callable::from([self = ref<Session>()] {
            self->mHw->auth->deinit();
            self->mCb->onSessionClosed();
        });
        if (!mHw->worker.schedule(std::move(task))) {
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::authenticateWithContext(
        int64_t operationId, const common::OperationContext&,
        std::shared_ptr<common::ICancellationSignal>* return_val) {
    return authenticate(operationId, return_val);
}

ndk::ScopedAStatus Session::enrollWithContext(
        const keymaster::HardwareAuthToken& hat, EnrollmentType enrollmentType,
        const std::vector<Feature>& features, const std::optional<NativeHandle>& previewSurface,
        const common::OperationContext&, std::shared_ptr<common::ICancellationSignal>* return_val) {
    return enroll(hat, enrollmentType, features, previewSurface, return_val);
}

ndk::ScopedAStatus Session::detectInteractionWithContext(
        const common::OperationContext&, std::shared_ptr<common::ICancellationSignal>* return_val) {
    return detectInteraction(return_val);
}

ndk::ScopedAStatus Session::onContextChanged(const common::OperationContext&) {
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enrollWithOptions(
        const FaceEnrollOptions& options,
        std::shared_ptr<common::ICancellationSignal>* return_val) {
    return scheduleEnroll(options.hardwareAuthToken, options.features,
                          options.surfacePreview ? options.surfacePreview->get() : nullptr,
                          return_val);
}

}  // namespace aidl::android::hardware::biometrics::face
