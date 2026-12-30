/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include "OpenAuthEngine.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <unistd.h>

#include <cmath>
#include <cstring>

namespace aidl::android::hardware::biometrics::face {

using namespace std::chrono_literals;

namespace {

constexpr uint32_t kTemplateVersion = 2;

struct Template {
    uint32_t version;
    float eyeOpening;
    ::face::Embedding embedding;
};
static_assert(sizeof(Template) == 520);

// SFace's authors use 0.363. With this, LFW accepts one in 274000 strangers.
constexpr float kMatchThreshold = 0.55f;
constexpr float kEnrollLivenessThreshold = 0.8f;
constexpr float kNearLivenessThreshold = 0.7f;
constexpr float kFarLivenessThreshold = 0.9f;
// Closed eyes stay below this, whatever the shape of the eyes.
constexpr float kMinEyeOpening = 0.1f;
// Relative to the enrollment.
constexpr float kMinRelativeEyeOpening = 0.5f;
// Someone facing away should not unlock the phone.
constexpr float kMaxHeadTurn = 30;
constexpr float kMaxGaze = 0.15f;
constexpr auto kEnrollInterval = 300ms;

constexpr float kMinFaceWidth = 80;
constexpr float kMinEnrollFaceWidth = 100;
constexpr float kMaxFaceWidth = 400;
constexpr float kMinBrightness = 25;
constexpr float kMaxBrightness = 235;

float faceBrightness(const ::face::Image& image, const ::face::DetectedFace& face) {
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
    mTemplate.reset();
    mEnrolled.clear();
}

OpenAuthEngine::Observation OpenAuthEngine::observe(const Frame& frame) {
    const auto image = ::face::fromNv21(frame.nv21, frame.width, frame.height, mRotation);
    std::optional<::face::DetectedFace> face;
    if (!mPipeline || !mPipeline->detect(image, &face)) return {.failed = true};
    if (!face) return {.info = AcquiredInfo::NOT_DETECTED};
    if (face->width < mMinFaceWidth) return {.info = AcquiredInfo::TOO_FAR};
    if (face->width > kMaxFaceWidth) return {.info = AcquiredInfo::TOO_CLOSE};

    const float brightness = faceBrightness(image, *face);
    if (brightness < kMinBrightness) return {.info = AcquiredInfo::TOO_DARK};
    if (brightness > kMaxBrightness) return {.info = AcquiredInfo::TOO_BRIGHT};

    auto liveness = mPipeline->liveness(image, *face);
    auto attention = mPipeline->attention(image, *face);
    if (!liveness || !attention) return {.failed = true};
    if (attention->headTurn > kMaxHeadTurn || attention->gaze > kMaxGaze)
        return {.info = AcquiredInfo::PAN_TOO_EXTREME};
    if (attention->eyeOpening < mMinEyeOpening) return {.info = AcquiredInfo::INSUFFICIENT};

    auto embedding = mPipeline->embed(image, *face);
    if (!embedding) return {.failed = true};
    return {.info = AcquiredInfo::GOOD,
            .liveness = *liveness,
            .eyeOpening = attention->eyeOpening,
            .embedding = embedding};
}

std::optional<Error> OpenAuthEngine::beginEnroll(int rotation) {
    if (!removeTemplate()) return Error::UNABLE_TO_REMOVE;
    mRotation = rotation;
    mEnrolled.clear();
    mMinEyeOpening = kMinEyeOpening;
    mMinFaceWidth = kMinEnrollFaceWidth;
    return std::nullopt;
}

AuthEngine::Result OpenAuthEngine::enroll(const Frame& frame) {
    const auto seen = observe(frame);
    if (seen.failed) return {.error = Error::UNABLE_TO_PROCESS};

    Result result{.info = seen.info};
    if (!seen.embedding) return result;
    if (std::min(seen.liveness.near, seen.liveness.far) < kEnrollLivenessThreshold) {
        result.info = AcquiredInfo::INSUFFICIENT;
        return result;
    }

    const auto now = Clock::now();
    if (!mEnrolled.empty()) {
        if (::face::similarity(mEnrolled.front(), *seen.embedding) < kMatchThreshold) {
            mEnrolled.clear();
            result.info = AcquiredInfo::TOO_DIFFERENT;
            result.remaining = kEnrollFrames;
            return result;
        }
        if (now - mLastEnrolled < kEnrollInterval) return result;
    }
    if (mEnrolled.empty()) mEnrolledEyeOpening = 0;
    mEnrolled.push_back(*seen.embedding);
    mEnrolledEyeOpening += seen.eyeOpening / kEnrollFrames;
    mLastEnrolled = now;
    result.remaining = kEnrollFrames - static_cast<int>(mEnrolled.size());
    if (result.remaining > 0) return result;

    Template enrolled{kTemplateVersion, mEnrolledEyeOpening, {}};
    auto& mean = enrolled.embedding;
    for (const auto& embedding : mEnrolled) {
        for (size_t i = 0; i < mean.size(); i++) mean[i] += embedding[i];
    }
    mEnrolled.clear();
    if (!::face::normalize(&mean)) {
        result.error = Error::UNABLE_TO_PROCESS;
        return result;
    }
    const std::string data(reinterpret_cast<const char*>(&enrolled), sizeof(enrolled));
    if (!::android::base::WriteStringToFile(data, templatePath(), 0600, getuid(), getgid())) {
        PLOG(ERROR) << "Failed to write the face template";
        result.error = Error::UNABLE_TO_PROCESS;
        return result;
    }
    result.done = true;
    return result;
}

std::optional<Error> OpenAuthEngine::beginAuthenticate(int rotation) {
    mRotation = rotation;
    mTemplate.reset();

    std::string data;
    Template enrolled;
    if (!::android::base::ReadFileToString(templatePath(), &data) ||
        data.size() != sizeof(enrolled)) {
        LOG(ERROR) << "Missing or damaged face template";
        return Error::REENROLL_REQUIRED;
    }
    memcpy(&enrolled, data.data(), sizeof(enrolled));
    if (enrolled.version != kTemplateVersion || !std::isfinite(enrolled.eyeOpening) ||
        !::face::normalize(&enrolled.embedding)) {
        LOG(ERROR) << "Unusable face template";
        return Error::REENROLL_REQUIRED;
    }
    mTemplate = enrolled.embedding;
    mMinFaceWidth = kMinFaceWidth;
    mMinEyeOpening = std::max(enrolled.eyeOpening * kMinRelativeEyeOpening, kMinEyeOpening);

    // The camera is still starting, so this does not delay the first frame.
    if (!mPipeline || !mPipeline->prepare()) return Error::UNABLE_TO_PROCESS;
    return std::nullopt;
}

AuthEngine::Result OpenAuthEngine::authenticate(const Frame& frame) {
    if (!mTemplate) return {.error = Error::REENROLL_REQUIRED};
    const auto seen = observe(frame);
    if (seen.failed) return {.error = Error::UNABLE_TO_PROCESS};

    Result result{.info = seen.info};
    if (!seen.embedding || seen.liveness.near < kNearLivenessThreshold ||
        seen.liveness.far < kFarLivenessThreshold ||
        ::face::similarity(*mTemplate, *seen.embedding) < kMatchThreshold) {
        result.compared = seen.embedding.has_value();
        return result;
    }

    result.done = true;
    result.compared = true;
    return result;
}

bool OpenAuthEngine::removeTemplate() {
    mTemplate.reset();
    return unlink(templatePath().c_str()) == 0 || errno == ENOENT;
}

}  // namespace aidl::android::hardware::biometrics::face
