/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include "OpenAuthEngine.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aidl::android::hardware::biometrics::face {

using namespace std::chrono_literals;

namespace {

constexpr uint32_t kTemplateVersion = 4;
constexpr int kPoses = 2;
constexpr int kFramesPerPose = AuthEngine::kEnrollFrames / kPoses;

struct Template {
    uint32_t version;
    float eyeOpening;
    std::array<::face::Embedding, kPoses> embeddings;
};
static_assert(sizeof(Template) == 1032);

// Stricter than what SFace's authors suggest, as a single matching frame unlocks the phone.
constexpr float kMatchThreshold = 0.55f;
// Between both poses of the enrollment, where the same person looks less similar.
constexpr float kPoseMatchThreshold = 0.363f;
constexpr float kEnrollLivenessThreshold = 0.8f;
constexpr float kNearLivenessThreshold = 0.7f;
constexpr float kFarLivenessThreshold = 0.9f;
// Closed eyes stay below this, whatever the shape of the eyes.
constexpr float kMinEyeOpening = 0.1f;
// Relative to the enrollment.
constexpr float kMinRelativeEyeOpening = 0.5f;
// Someone facing away should not unlock the phone.
constexpr float kMaxHeadTurn = 10;
// The liveness detection is not made for faces that are turned further.
constexpr float kMaxInattentiveHeadTurn = 30;
constexpr float kMaxGaze = 0.15f;
constexpr auto kEnrollInterval = 300ms;
// Limits of both poses. Angles in between count for neither, to keep them apart.
constexpr float kMinStraightNod = -10;
constexpr float kMaxLowNod = -20;

constexpr float kMinFaceWidth = 90;
constexpr float kMinEnrollFaceWidth = 110;
constexpr float kMaxFaceWidth = 445;
// Relative to the largest face. Smaller ones are people in the background.
constexpr float kMaxOtherFaceWidth = 0.5f;
constexpr float kMinBrightness = 25;
constexpr float kMaxBrightness = 235;

float faceBrightness(const ::face::Image& image, const ::face::Box& face) {
    const int left = std::max(static_cast<int>(face.x), 0);
    const int top = std::max(static_cast<int>(face.y), 0);
    const int right = std::min(static_cast<int>(face.x + face.width), image.width);
    const int bottom = std::min(static_cast<int>(face.y + face.height), image.height);
    uint64_t sum = 0;
    int count = 0;
    for (int y = top; y < bottom; y += 4) {
        for (int x = left; x < right; x += 4, count++) {
            sum += image.bgr[(static_cast<size_t>(y) * image.width + x) * 3 + 1];
        }
    }
    return count ? static_cast<float>(sum) / count : 0;
}

}  // namespace

bool OpenAuthEngine::init(const std::string& directory) {
    if (!mPipeline) mPipeline = ::face::FacePipeline::create(mModelDirectory);
    mDirectory = directory;
    return mPipeline != nullptr;
}

void OpenAuthEngine::deinit() {
    mPipeline.reset();
    mTemplates.clear();
    mEnrolled = {};
}

void OpenAuthEngine::start() {
    if (mPipeline) mPipeline->start();
}

void OpenAuthEngine::stop() {
    if (mPipeline) mPipeline->stop();
}

OpenAuthEngine::Observation OpenAuthEngine::observe(const Frame& frame) {
    const auto image = ::face::fromNv21(frame.nv21, frame.width, frame.height, mRotation);
    std::vector<::face::DetectedFace> faces;
    if (!mPipeline || !mPipeline->detect(image, &faces)) return {.failed = true};
    if (faces.empty()) return {.info = AcquiredInfo::NOT_DETECTED};
    const auto& face = faces.front();
    if (face.box.width < mMinFaceWidth) return {.info = AcquiredInfo::TOO_FAR};
    if (face.box.width > kMaxFaceWidth) return {.info = AcquiredInfo::TOO_CLOSE};
    // The only vendor message, see face_acquired_vendor in the framework.
    if (mRequireSingleFace && faces.size() > 1 &&
        faces[1].box.width > face.box.width * kMaxOtherFaceWidth)
        return {.info = AcquiredInfo::VENDOR};

    const float brightness = faceBrightness(image, face.box);
    if (brightness < kMinBrightness) return {.info = AcquiredInfo::TOO_DARK};
    if (brightness > kMaxBrightness) return {.info = AcquiredInfo::TOO_BRIGHT};

    const auto landmarks = mPipeline->landmarks(image, face);
    if (!landmarks) return {.failed = true};
    if (!landmarks->visible) return {.info = AcquiredInfo::NOT_DETECTED};
    if (landmarks->headTurn > (mRequireAttention ? kMaxHeadTurn : kMaxInattentiveHeadTurn) ||
        (mRequireAttention && landmarks->gaze > kMaxGaze))
        return {.info = AcquiredInfo::PAN_TOO_EXTREME};
    if (mRequireAttention && landmarks->eyeOpening < mMinEyeOpening)
        return {.info = AcquiredInfo::INSUFFICIENT};

    const auto near = mPipeline->livenessNear(image, face.box);
    if (!near) return {.failed = true};
    if (*near < mMinLivenessNear) return {.info = AcquiredInfo::GOOD, .compared = true};
    const auto far = mPipeline->livenessFar(image, face.box);
    if (!far) return {.failed = true};
    if (*far < mMinLivenessFar) return {.info = AcquiredInfo::GOOD, .compared = true};

    const auto embedding = mPipeline->embed(image, landmarks->points);
    if (!embedding) return {.failed = true};
    return {.info = AcquiredInfo::GOOD,
            .compared = true,
            .faceWidth = face.box.width,
            .eyeOpening = landmarks->eyeOpening,
            .nod = landmarks->nod,
            .embedding = embedding};
}

std::optional<Error> OpenAuthEngine::beginEnroll(int rotation, bool diversePoses) {
    if (!removeTemplate()) return Error::UNABLE_TO_REMOVE;
    mRotation = rotation;
    mEnrolled = {};
    mEnrolledEyeOpening = 0;
    mPoses = diversePoses ? kPoses : 1;
    mRequireAttention = true;
    mRequireSingleFace = true;
    mMinEyeOpening = kMinEyeOpening;
    mMinFaceWidth = kMinFaceWidth;
    mMinLivenessNear = mMinLivenessFar = kEnrollLivenessThreshold;
    return std::nullopt;
}

AuthEngine::Result OpenAuthEngine::enroll(const Frame& frame) {
    const auto seen = observe(frame);
    if (seen.failed) return {.error = Error::UNABLE_TO_PROCESS};

    auto& [straight, low] = mEnrolled;
    const bool isStraight = mPoses == 1 || seen.nod > kMinStraightNod;
    auto& pose = isStraight ? straight : low;
    const auto& other = isStraight ? low : straight;
    auto isComplete = [](const auto& frames) { return frames.size() == kFramesPerPose; };

    Result result{.info = seen.info,
                  .stage = isComplete(straight) || isComplete(low)
                                   ? EnrollmentStage::ENROLLING_MOVEMENT_1
                                   : EnrollmentStage::HOLD_STILL_IN_CENTER};
    if (!seen.embedding) {
        if (seen.compared) result.info = AcquiredInfo::INSUFFICIENT;
        return result;
    }

    auto moveHint = [&] {
        return isComplete(straight) ? AcquiredInfo::FACE_TOO_HIGH : AcquiredInfo::FACE_TOO_LOW;
    };
    if (isComplete(pose) || (!isStraight && seen.nod > kMaxLowNod)) {
        result.info = moveHint();
        return result;
    }
    // The face is further away when the phone is held lower.
    if (isStraight && seen.faceWidth < kMinEnrollFaceWidth) {
        result.info = AcquiredInfo::TOO_FAR;
        return result;
    }

    const auto now = Clock::now();
    auto differs = [&](const auto& frames, float threshold) {
        return !frames.empty() && ::face::similarity(frames.front(), *seen.embedding) < threshold;
    };
    const bool different = differs(pose, kMatchThreshold) || differs(other, kPoseMatchThreshold);
    if (different) {
        pose.clear();
        result.info = AcquiredInfo::TOO_DIFFERENT;
    } else if (pose.empty() || now - mLastEnrolled >= kEnrollInterval) {
        if (isStraight) {
            if (pose.empty()) mEnrolledEyeOpening = 0;
            mEnrolledEyeOpening += seen.eyeOpening / kFramesPerPose;
        }
        pose.push_back(*seen.embedding);
        mLastEnrolled = now;
    } else {
        return result;
    }
    result.remaining = mPoses * kFramesPerPose - straight.size() - low.size();
    if (result.remaining) {
        if (isComplete(pose)) {
            result.info = moveHint();
            result.stage = EnrollmentStage::ENROLLING_MOVEMENT_1;
        }
        return result;
    }

    Template enrolled{kTemplateVersion, mEnrolledEyeOpening, {}};
    for (size_t i = 0; i < kPoses; i++) {
        const auto& frames = mEnrolled[mPoses == 1 ? 0 : i];
        auto& mean = enrolled.embeddings[i];
        for (const auto& embedding : frames) {
            for (size_t j = 0; j < mean.size(); j++) mean[j] += embedding[j];
        }
        if (!::face::normalize(&mean)) {
            result.error = Error::UNABLE_TO_PROCESS;
            return result;
        }
    }
    mEnrolled = {};
    const std::string data(reinterpret_cast<const char*>(&enrolled), sizeof(enrolled));
    if (!::android::base::WriteStringToFile(data, templatePath(), 0600, getuid(), getgid())) {
        PLOG(ERROR) << "Failed to write the face template";
        result.error = Error::UNABLE_TO_PROCESS;
        return result;
    }
    result.done = true;
    return result;
}

std::optional<Error> OpenAuthEngine::beginAuthenticate(int rotation, bool requireAttention) {
    mRotation = rotation;
    mRequireAttention = requireAttention;
    mRequireSingleFace = false;
    mTemplates.clear();

    std::string data;
    Template enrolled;
    if (!::android::base::ReadFileToString(templatePath(), &data) ||
        data.size() != sizeof(enrolled)) {
        LOG(ERROR) << "Missing or damaged face template";
        return Error::REENROLL_REQUIRED;
    }
    memcpy(&enrolled, data.data(), sizeof(enrolled));
    if (enrolled.version != kTemplateVersion || !std::isfinite(enrolled.eyeOpening) ||
        !std::ranges::all_of(enrolled.embeddings,
                             [](auto& embedding) { return ::face::normalize(&embedding); })) {
        LOG(ERROR) << "Unusable face template";
        return Error::REENROLL_REQUIRED;
    }
    mTemplates.assign(enrolled.embeddings.begin(), enrolled.embeddings.end());
    mMinFaceWidth = kMinFaceWidth;
    mMinLivenessNear = kNearLivenessThreshold;
    mMinLivenessFar = kFarLivenessThreshold;
    mMinEyeOpening = std::max(enrolled.eyeOpening * kMinRelativeEyeOpening, kMinEyeOpening);

    // The camera is still starting, so this does not delay the first frame.
    if (!mPipeline || !mPipeline->prepare()) return Error::UNABLE_TO_PROCESS;
    return std::nullopt;
}

float OpenAuthEngine::match(const ::face::Embedding& embedding) const {
    float best = -1;
    for (const auto& enrolled : mTemplates) {
        best = std::max(best, ::face::similarity(enrolled, embedding));
    }
    return best;
}

AuthEngine::Result OpenAuthEngine::authenticate(const Frame& frame) {
    if (mTemplates.empty()) return {.error = Error::REENROLL_REQUIRED};
    const auto seen = observe(frame);
    if (seen.failed) return {.error = Error::UNABLE_TO_PROCESS};

    return {.info = seen.info,
            .done = seen.embedding && match(*seen.embedding) >= kMatchThreshold,
            .compared = seen.compared};
}

bool OpenAuthEngine::removeTemplate() {
    mTemplates.clear();
    return unlink(templatePath().c_str()) == 0 || errno == ENOENT;
}

}  // namespace aidl::android::hardware::biometrics::face
