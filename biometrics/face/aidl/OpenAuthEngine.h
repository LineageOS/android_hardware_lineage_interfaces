/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <chrono>

#include "AuthEngine.h"
#include "FacePipeline.h"

namespace aidl::android::hardware::biometrics::face {

class OpenAuthEngine : public AuthEngine {
  public:
    explicit OpenAuthEngine(std::string modelDirectory)
        : mModelDirectory(std::move(modelDirectory)) {}

    bool init(const std::string& directory) override;
    void deinit() override;
    void start() override;
    void stop() override;

    std::optional<Error> beginEnroll(int rotation, bool diversePoses) override;
    Result enroll(const Frame& frame) override;
    std::optional<Error> beginAuthenticate(int rotation, bool requireAttention) override;
    Result authenticate(const Frame& frame) override;
    bool removeTemplate() override;

  private:
    using Clock = std::chrono::steady_clock;

    struct Observation {
        AcquiredInfo info = AcquiredInfo::UNKNOWN;
        bool failed = false;
        // Nothing prevented checking whether this is the right and a real face.
        bool compared = false;
        float faceWidth = 0;
        float eyeOpening = 0;
        float nod = 0;
        // Missing if the face is not real.
        std::optional<::face::Embedding> embedding = std::nullopt;
    };

    Observation observe(const Frame& frame);
    float match(const ::face::Embedding& embedding) const;
    std::string templatePath() const { return mDirectory + "/open_template"; }

    const std::string mModelDirectory;
    std::unique_ptr<::face::FacePipeline> mPipeline;
    std::string mDirectory;
    int mRotation = 0;
    bool mRequireAttention = true;
    bool mRequireSingleFace = false;

    // From straight ahead and from below.
    std::array<std::vector<::face::Embedding>, 2> mEnrolled;
    std::vector<::face::Embedding> mTemplates;
    float mEnrolledEyeOpening = 0;
    size_t mPoses = 0;
    float mMinEyeOpening = 0;
    float mMinFaceWidth = 0;
    float mMinLivenessNear = 0;
    float mMinLivenessFar = 0;
    Clock::time_point mLastEnrolled;
};

}  // namespace aidl::android::hardware::biometrics::face
