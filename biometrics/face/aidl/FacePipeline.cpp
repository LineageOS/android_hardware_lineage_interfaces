/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include "FacePipeline.h"

#include <android-base/logging.h>
#include <tensorflow/lite/interpreter.h>
#include <tensorflow/lite/interpreter_builder.h>
#include <tensorflow/lite/kernels/register.h>
#include <tensorflow/lite/model_builder.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace face {

namespace {

// More threads are not faster with TFLite's built-in kernels.
constexpr int kThreads = 1;
constexpr float kDetectionThreshold = 0.7f;
// Smaller inputs place the landmarks less precisely, which hurts recognition at an angle.
constexpr int kDetectorWidth = 384;
constexpr int kDetectorHeight = 512;
constexpr int kRecognizerSize = 112;
constexpr int kLivenessSize = 80;
constexpr int kLandmarksSize = 256;
constexpr int kLandmarks = 478;
constexpr size_t kDetectorValues = kDetectorWidth * kDetectorHeight * 3;
constexpr size_t kRecognizerValues = kRecognizerSize * kRecognizerSize * 3;
constexpr size_t kLivenessValues = kLivenessSize * kLivenessSize * 3;
constexpr size_t kLandmarksValues = kLandmarksSize * kLandmarksSize * 3;

uint8_t clamp8(int v) {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

// Bilinear sample at a pixel center position, with black outside of the image.
void sample(const Image& image, float x, float y, float* bgr) {
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0;
    const float fy = y - y0;
    const float weights[] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    bgr[0] = bgr[1] = bgr[2] = 0;
    for (int i = 0; i < 4; i++) {
        const int px = x0 + (i & 1);
        const int py = y0 + (i >> 1);
        if (px < 0 || py < 0 || px >= image.width || py >= image.height) continue;
        const uint8_t* p = &image.bgr[(static_cast<size_t>(py) * image.width + px) * 3];
        for (int c = 0; c < 3; c++) bgr[c] += weights[i] * p[c];
    }
}

float overlap(const DetectedFace& a, const DetectedFace& b) {
    const float w = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
    const float h = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
    if (w <= 0 || h <= 0) return 0;
    return w * h / (a.width * a.height + b.width * b.height - w * h);
}

class CpuModel : public Model {
  public:
    static std::unique_ptr<Model> load(const std::string& path) {
        auto model = std::unique_ptr<CpuModel>(new CpuModel());
        model->mModel = tflite::FlatBufferModel::VerifyAndBuildFromFile(path.c_str());
        if (!model->mModel) {
            LOG(ERROR) << "Failed to load " << path;
            return nullptr;
        }
        tflite::ops::builtin::BuiltinOpResolver resolver;
        if (tflite::InterpreterBuilder(*model->mModel, resolver)(&model->mInterpreter, kThreads) !=
                    kTfLiteOk ||
            model->mInterpreter->AllocateTensors() != kTfLiteOk) {
            LOG(ERROR) << "Failed to prepare " << path;
            return nullptr;
        }
        return model;
    }

    float* input(size_t count) override {
        return mInterpreter->inputs().size() == 1 ? values(mInterpreter->input_tensor(0), count)
                                                  : nullptr;
    }

    bool run() override {
        if (mInterpreter->Invoke() == kTfLiteOk) return true;
        LOG(ERROR) << "Failed to run a model";
        return false;
    }

    const float* output(size_t index, size_t count) const override {
        return index < mInterpreter->outputs().size()
                       ? values(mInterpreter->output_tensor(index), count)
                       : nullptr;
    }

  private:
    CpuModel() = default;

    static float* values(const TfLiteTensor* tensor, size_t count) {
        return tensor->type == kTfLiteFloat32 && tensor->bytes == count * sizeof(float)
                       ? tensor->data.f
                       : nullptr;
    }

    // The interpreter uses the model and has to go first.
    std::unique_ptr<tflite::FlatBufferModel> mModel;
    std::unique_ptr<tflite::Interpreter> mInterpreter;
};

}  // namespace

float similarity(const Embedding& a, const Embedding& b) {
    float sum = 0;
    for (size_t i = 0; i < a.size(); i++) sum += a[i] * b[i];
    return sum;
}

bool normalize(Embedding* embedding) {
    const float length = std::sqrt(similarity(*embedding, *embedding));
    if (!std::isfinite(length) || length < 1e-6f) return false;
    for (float& v : *embedding) v /= length;
    return true;
}

Image fromNv21(const uint8_t* nv21, int width, int height, int rotation) {
    const bool swap = rotation == 90 || rotation == 270;
    Image image{swap ? height : width, swap ? width : height, {}};
    image.bgr.resize(static_cast<size_t>(width) * height * 3);
    const uint8_t* vu = nv21 + width * height;

    uint8_t* out = image.bgr.data();
    for (int row = 0; row < image.height; row++) {
        for (int col = 0; col < image.width; col++, out += 3) {
            int x, y;
            switch (rotation) {
                case 90:
                    x = row;
                    y = height - 1 - col;
                    break;
                case 180:
                    x = width - 1 - col;
                    y = height - 1 - row;
                    break;
                case 270:
                    x = width - 1 - row;
                    y = col;
                    break;
                default:
                    x = col;
                    y = row;
                    break;
            }
            const int luma = nv21[y * width + x];
            const uint8_t* c = vu + (y / 2) * width + (x & ~1);
            const int cr = c[0] - 128, cb = c[1] - 128;
            out[0] = clamp8(luma + ((116130 * cb + 32768) >> 16));
            out[1] = clamp8(luma - ((22554 * cb + 46802 * cr + 32768) >> 16));
            out[2] = clamp8(luma + ((91881 * cr + 32768) >> 16));
        }
    }
    return image;
}

std::unique_ptr<FacePipeline> FacePipeline::create(const std::string& directory) {
    auto pipeline = std::unique_ptr<FacePipeline>(new FacePipeline(directory));
    if (!FaceDsp::isAvailable() && !pipeline->loadCpuModels()) return nullptr;
    return pipeline;
}

FacePipeline::~FacePipeline() {
    stop();
}

void FacePipeline::start() {
    if (!FaceDsp::isAvailable() || mDspFailed || mDsp || mOpening.valid()) return;
    mOpening = std::async(std::launch::async, FaceDsp::open);
}

void FacePipeline::stop() {
    if (mOpening.valid()) mDsp = mOpening.get();
    if (!mDsp) return;
    resetModels();
    mDsp.reset();
}

bool FacePipeline::prepare() {
    if (mOpening.valid()) {
        mDsp = mOpening.get();
        if (!mDsp || !loadModels([&](const std::string& name) { return mDsp->model(name); })) {
            LOG(WARNING) << "Failed to use the DSP, using the CPU from now on";
            mDsp.reset();
            mDspFailed = true;
        }
    }
    if (mDsp) return true;

    if (!mDetector && !loadCpuModels()) return false;
    if (mPrepared) return true;
    std::fill_n(mRecognizer->input(kRecognizerValues), kRecognizerValues, 0.0f);
    mPrepared = mRecognizer->run();
    return mPrepared;
}

bool FacePipeline::run(Model& model) {
    if (model.run()) return true;
    // The next attempt uses the CPU.
    if (mDsp) mDspFailed = true;
    return false;
}

bool FacePipeline::loadCpuModels() {
    return loadModels([&](const std::string& name) {
        return CpuModel::load(mDirectory + "/" + name + ".tflite");
    });
}

bool FacePipeline::loadModels(
        const std::function<std::unique_ptr<Model>(const std::string&)>& load) {
    mDetector = load("yunet");
    mRecognizer = load("sface");
    mLivenessNear = load("minifasnet_v2");
    mLivenessFar = load("minifasnet_v1se");
    mLandmarks = load("face_landmarks");
    if (mDetector && mRecognizer && mLivenessNear && mLivenessFar && mLandmarks &&
        mDetector->input(kDetectorValues) && mRecognizer->input(kRecognizerValues) &&
        mLivenessNear->input(kLivenessValues) && mLivenessFar->input(kLivenessValues) &&
        mLandmarks->input(kLandmarksValues)) {
        return true;
    }
    LOG(ERROR) << "Missing or unexpected models";
    resetModels();
    return false;
}

void FacePipeline::resetModels() {
    mDetector.reset();
    mRecognizer.reset();
    mLivenessNear.reset();
    mLivenessFar.reset();
    mLandmarks.reset();
}

bool FacePipeline::detect(const Image& image, std::optional<DetectedFace>* result) {
    result->reset();
    if (!prepare()) return false;

    // Stretches other aspect ratios, the frames of the HAL are upright 3:4 images.
    const float scaleX = static_cast<float>(image.width) / kDetectorWidth;
    const float scaleY = static_cast<float>(image.height) / kDetectorHeight;
    float* input = mDetector->input(kDetectorValues);
    for (int y = 0; y < kDetectorHeight; y++) {
        const float sy = std::clamp((y + 0.5f) * scaleY - 0.5f, 0.0f, image.height - 1.0f);
        for (int x = 0; x < kDetectorWidth; x++, input += 3) {
            const float sx = std::clamp((x + 0.5f) * scaleX - 0.5f, 0.0f, image.width - 1.0f);
            sample(image, sx, sy, input);
        }
    }
    if (!run(*mDetector)) return false;

    std::vector<DetectedFace> faces;
    for (size_t level = 0; level < 3; level++) {
        const int stride = 8 << level;
        const int columns = kDetectorWidth / stride;
        const int cells = columns * (kDetectorHeight / stride);
        const float* classes = mDetector->output(level, cells);
        const float* objects = mDetector->output(3 + level, cells);
        const float* boxes = mDetector->output(6 + level, cells * 4);
        const float* points = mDetector->output(9 + level, cells * 10);
        if (!classes || !objects || !boxes || !points) {
            LOG(ERROR) << "Unexpected face detector output";
            return false;
        }
        for (int i = 0; i < cells; i++) {
            DetectedFace face;
            face.score = std::sqrt(std::clamp(classes[i], 0.0f, 1.0f) *
                                   std::clamp(objects[i], 0.0f, 1.0f));
            if (!(face.score >= kDetectionThreshold)) continue;
            const int column = i % columns;
            const int row = i / columns;
            const float* box = boxes + i * 4;
            face.width = std::exp(box[2]) * stride * scaleX;
            face.height = std::exp(box[3]) * stride * scaleY;
            face.x = (column + box[0]) * stride * scaleX - face.width / 2;
            face.y = (row + box[1]) * stride * scaleY - face.height / 2;
            for (int p = 0; p < 5; p++) {
                face.landmarks[p] = {(column + points[i * 10 + p * 2]) * stride * scaleX,
                                     (row + points[i * 10 + p * 2 + 1]) * stride * scaleY};
            }
            if (face.width >= 1 && face.height >= 1) faces.push_back(face);
        }
    }

    // Neighboring cells report the same face, keep the surest of them.
    std::sort(faces.begin(), faces.end(),
              [](const auto& a, const auto& b) { return a.score > b.score; });
    std::vector<DetectedFace> unique;
    for (const auto& face : faces) {
        if (std::none_of(unique.begin(), unique.end(),
                         [&](const auto& other) { return overlap(face, other) > 0.3f; })) {
            unique.push_back(face);
        }
    }
    auto largest = std::max_element(unique.begin(), unique.end(), [](const auto& a, const auto& b) {
        return a.width * a.height < b.width * b.height;
    });
    if (largest != unique.end()) *result = *largest;
    return true;
}

std::optional<Embedding> FacePipeline::embed(const Image& image, const DetectedFace& face) {
    // Landmark positions in the aligned images the model was trained on.
    constexpr float kTarget[5][2] = {{38.2946f, 51.6963f},
                                     {73.5318f, 51.5014f},
                                     {56.0252f, 71.7366f},
                                     {41.5493f, 92.3655f},
                                     {70.7299f, 92.2041f}};

    // Least squares rotation, scale and shift from the target back to the image.
    float targetX = 0, targetY = 0, imageX = 0, imageY = 0;
    for (int i = 0; i < 5; i++) {
        targetX += kTarget[i][0] / 5;
        targetY += kTarget[i][1] / 5;
        imageX += face.landmarks[i][0] / 5;
        imageY += face.landmarks[i][1] / 5;
    }
    float a = 0, b = 0, norm = 0;
    for (int i = 0; i < 5; i++) {
        const float sx = face.landmarks[i][0] - imageX, sy = face.landmarks[i][1] - imageY;
        const float dx = kTarget[i][0] - targetX, dy = kTarget[i][1] - targetY;
        a += sx * dx + sy * dy;
        b += sx * dy - sy * dx;
        norm += sx * sx + sy * sy;
    }
    const float det = a * a + b * b;
    if (!(det > 0) || !(norm > 0)) return std::nullopt;
    const float ia = a * norm / det, ib = b * norm / det;

    float* input = mRecognizer->input(kRecognizerValues);
    for (int y = 0; y < kRecognizerSize; y++) {
        for (int x = 0; x < kRecognizerSize; x++, input += 3) {
            const float dx = x - targetX, dy = y - targetY;
            float bgr[3];
            sample(image, ia * dx + ib * dy + imageX, ia * dy - ib * dx + imageY, bgr);
            input[0] = bgr[2];
            input[1] = bgr[1];
            input[2] = bgr[0];
        }
    }
    if (!run(*mRecognizer)) return std::nullopt;

    Embedding embedding;
    const float* output = mRecognizer->output(0, embedding.size());
    if (!output) return std::nullopt;
    std::copy_n(output, embedding.size(), embedding.begin());
    if (!normalize(&embedding)) return std::nullopt;
    return embedding;
}

std::optional<Liveness> FacePipeline::liveness(const Image& image, const DetectedFace& face) {
    auto realProbability = [&](Model& model, float scale) -> std::optional<float> {
        // Same crop as in training, moved into the image where it would cross the border.
        const int boxX = static_cast<int>(face.x), boxY = static_cast<int>(face.y);
        const int boxW = std::max(static_cast<int>(face.width), 1);
        const int boxH = std::max(static_cast<int>(face.height), 1);
        scale = std::min({(image.height - 1.0f) / boxH, (image.width - 1.0f) / boxW, scale});
        const float w = boxW * scale, h = boxH * scale;
        const float left =
                std::clamp(boxX + boxW / 2.0f - w / 2, 0.0f, std::max(image.width - 1 - w, 0.0f));
        const float top =
                std::clamp(boxY + boxH / 2.0f - h / 2, 0.0f, std::max(image.height - 1 - h, 0.0f));
        const int x0 = static_cast<int>(left), y0 = static_cast<int>(top);
        const int cropW = static_cast<int>(left + w) - x0 + 1;
        const int cropH = static_cast<int>(top + h) - y0 + 1;

        float* input = model.input(kLivenessValues);
        for (int y = 0; y < kLivenessSize; y++) {
            const float sy =
                    std::clamp((y + 0.5f) * cropH / kLivenessSize - 0.5f, 0.0f, cropH - 1.0f);
            for (int x = 0; x < kLivenessSize; x++, input += 3) {
                const float sx =
                        std::clamp((x + 0.5f) * cropW / kLivenessSize - 0.5f, 0.0f, cropW - 1.0f);
                sample(image, x0 + sx, y0 + sy, input);
            }
        }
        if (!run(model)) return std::nullopt;

        // The second of the three classes is a real face.
        const float* output = model.output(0, 3);
        if (!output) return std::nullopt;
        const float highest = std::max({output[0], output[1], output[2]});
        float sum = 0;
        for (int i = 0; i < 3; i++) sum += std::exp(output[i] - highest);
        const float probability = std::exp(output[1] - highest) / sum;
        if (!std::isfinite(probability)) return std::nullopt;
        return probability;
    };

    auto near = realProbability(*mLivenessNear, 2.7f);
    auto far = realProbability(*mLivenessFar, 4.0f);
    if (!near || !far) return std::nullopt;
    return Liveness{.near = *near, .far = *far};
}

std::optional<Attention> FacePipeline::attention(const Image& image, const DetectedFace& face) {
    // Square crop around the face with both eyes at the same height.
    const auto& right = face.landmarks[0];
    const auto& left = face.landmarks[1];
    const float roll = std::atan2(left[1] - right[1], left[0] - right[0]);
    const float scale = std::max(face.width, face.height) * 1.5f / kLandmarksSize;
    const float c = std::cos(roll) * scale, s = std::sin(roll) * scale;
    const float centerX = face.x + face.width / 2, centerY = face.y + face.height / 2;

    float* input = mLandmarks->input(kLandmarksValues);
    for (int y = 0; y < kLandmarksSize; y++) {
        for (int x = 0; x < kLandmarksSize; x++, input += 3) {
            const float dx = x - kLandmarksSize / 2, dy = y - kLandmarksSize / 2;
            float bgr[3];
            sample(image, centerX + c * dx - s * dy, centerY + s * dx + c * dy, bgr);
            for (int i = 0; i < 3; i++) input[i] = bgr[2 - i] / 255;
        }
    }
    if (!run(*mLandmarks)) return std::nullopt;

    const float* points = mLandmarks->output(0, kLandmarks * 3);
    if (!points) return std::nullopt;
    auto distance = [&](int a, int b) {
        return std::hypot(points[a * 3] - points[b * 3], points[a * 3 + 1] - points[b * 3 + 1]);
    };
    const float opening =
            std::min((distance(160, 144) + distance(158, 153)) / (2 * distance(33, 133)),
                     (distance(385, 380) + distance(387, 373)) / (2 * distance(362, 263)));
    // Between the edges of the face next to the ears.
    const float turn = std::atan2(points[454 * 3 + 2] - points[234 * 3 + 2],
                                  points[454 * 3] - points[234 * 3]) *
                       180 / std::numbers::pi_v<float>;
    // Between the top of the forehead and the chin.
    const float nod = std::atan2(points[152 * 3 + 2] - points[10 * 3 + 2],
                                 points[152 * 3 + 1] - points[10 * 3 + 1]) *
                      180 / std::numbers::pi_v<float>;
    // Offset of the iris from the middle of the eye.
    float iris = 0;
    for (const auto& [a, b, center] : {std::array{33, 133, 468}, std::array{362, 263, 473}}) {
        iris += (points[center * 3] - (points[a * 3] + points[b * 3]) / 2) / distance(a, b) / 2;
    }
    // The eyes turn back by this much per degree when a turned head looks at the camera.
    const float gaze = iris + 0.0033f * turn;
    if (!std::isfinite(opening) || !std::isfinite(turn) || !std::isfinite(nod) ||
        !std::isfinite(gaze))
        return std::nullopt;
    return Attention{
            .eyeOpening = opening, .headTurn = std::abs(turn), .nod = nod, .gaze = std::abs(gaze)};
}

}  // namespace face
