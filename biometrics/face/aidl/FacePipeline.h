/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Model.h"

namespace face {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bgr;
};

struct DetectedFace {
    float score;
    float x, y, width, height;
    // Right eye, left eye, nose, right and left mouth corner, as seen on the person.
    std::array<std::array<float, 2>, 5> landmarks;
};

struct Attention {
    // Distance of the eyelids relative to the eye width, of the eye that is less open.
    float eyeOpening;
    // How far the head is turned to either side, in degrees.
    float headTurn;
    // How far below the face the camera is, in negative degrees.
    float nod;
    // How far the eyes look to either side of the camera, in eye widths.
    float gaze;
};

using Embedding = std::array<float, 128>;

float similarity(const Embedding& a, const Embedding& b);
bool normalize(Embedding* embedding);

// Converts full range NV21, rotating it clockwise by 0, 90, 180 or 270 degrees.
Image fromNv21(const uint8_t* nv21, int width, int height, int rotation);

// Probability of a real face, from a close crop and from one with the surroundings.
struct Liveness {
    float near = 0;
    float far = 0;
};

// YuNet face detection, SFace recognition, MiniFASNet liveness detection and MediaPipe landmarks.
class FacePipeline {
  public:
    static std::unique_ptr<FacePipeline> create(const std::string& modelDirectory);
    ~FacePipeline();

    // Unpacks the recognition weights, which would slow down the first embed() otherwise.
    bool prepare();

    // Finds the largest face. Returns false if a model failed to run.
    bool detect(const Image& image, std::optional<DetectedFace>* face);
    std::optional<Embedding> embed(const Image& image, const DetectedFace& face);
    std::optional<Liveness> liveness(const Image& image, const DetectedFace& face);
    std::optional<Attention> attention(const Image& image, const DetectedFace& face);

  private:
    FacePipeline() = default;

    bool loadModels(const std::string& directory);

    std::unique_ptr<Model> mDetector;
    std::unique_ptr<Model> mRecognizer;
    std::unique_ptr<Model> mLivenessNear;
    std::unique_ptr<Model> mLivenessFar;
    std::unique_ptr<Model> mLandmarks;
    bool mPrepared = false;
};

}  // namespace face
