/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "FaceDsp.h"
#include "Model.h"

namespace face {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bgr;
};

using Point = std::array<float, 2>;

struct Box {
    float x, y, width, height;
};

// Right and left are as seen on the person.
struct DetectedFace {
    float score;
    Box box;
    Point rightEye, leftEye;
};

struct Landmarks {
    // The other values are only set if this really is a face.
    bool visible = false;
    // Right eye, left eye, nose, right and left mouth corner.
    std::array<Point, 5> points = {};
    // Distance of the eyelids relative to the eye width, of the eye that is less open.
    float eyeOpening = 0;
    // How far the head is turned to either side, in degrees.
    float headTurn = 0;
    // How far below the face the camera is, in negative degrees.
    float nod = 0;
    // How far the eyes look to either side of the camera, in eye widths.
    float gaze = 0;
};

using Embedding = std::array<float, 128>;

float similarity(const Embedding& a, const Embedding& b);
bool normalize(Embedding* embedding);

// Converts full range NV21, rotating it clockwise by 0, 90, 180 or 270 degrees.
Image fromNv21(const uint8_t* nv21, int width, int height, int rotation);

// BlazeFace face detection, MediaPipe landmarks, MiniFASNet liveness detection and SFace
// recognition.
class FacePipeline {
  public:
    static std::unique_ptr<FacePipeline> create(const std::string& modelDirectory);
    ~FacePipeline();

    // Starts to open the DSP in the background, if it can be used.
    void start();
    // Closes the DSP, which would keep using power otherwise.
    void stop();

    // Waits for the DSP, or unpacks the recognition weights on the CPU. The first frame
    // would take longer otherwise.
    bool prepare();

    // Finds all faces, the largest one first. Returns false if a model failed to run.
    bool detect(const Image& image, std::vector<DetectedFace>* faces);
    std::optional<Landmarks> landmarks(const Image& image, const DetectedFace& face);
    // Probability of a real face, from a close crop and from one with the surroundings.
    std::optional<float> livenessNear(const Image& image, const Box& face);
    std::optional<float> livenessFar(const Image& image, const Box& face);
    std::optional<Embedding> embed(const Image& image, const std::array<Point, 5>& points);

  private:
    explicit FacePipeline(std::string modelDirectory) : mDirectory(std::move(modelDirectory)) {}

    bool loadCpuModels();
    bool loadModels(const std::function<std::unique_ptr<Model>(const std::string&)>& load);
    void resetModels();
    bool run(Model& model);
    std::optional<float> liveness(Model& model, float scale, const Image& image, const Box& face);

    const std::string mDirectory;
    std::future<std::unique_ptr<FaceDsp>> mOpening;
    std::unique_ptr<FaceDsp> mDsp;
    bool mDspFailed = false;

    std::unique_ptr<Model> mDetector;
    std::unique_ptr<Model> mRecognizer;
    std::unique_ptr<Model> mLivenessNear;
    std::unique_ptr<Model> mLivenessFar;
    std::unique_ptr<Model> mLandmarks;
    bool mPrepared = false;
};

}  // namespace face
