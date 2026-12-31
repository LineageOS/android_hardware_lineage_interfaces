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
constexpr float kDetectionThreshold = 0.5f;
constexpr int kDetectorSize = 128;
constexpr int kDetectorAnchors = 896;
// The box and six points.
constexpr int kDetectorValues = 16;
constexpr int kRecognizerSize = 112;
constexpr int kLivenessSize = 80;
constexpr int kLandmarksSize = 256;
constexpr int kLandmarks = 478;
constexpr size_t kDetectorInput = kDetectorSize * kDetectorSize * 3;
constexpr size_t kRecognizerInput = kRecognizerSize * kRecognizerSize * 3;
constexpr size_t kLivenessInput = kLivenessSize * kLivenessSize * 3;
constexpr size_t kLandmarksInput = kLandmarksSize * kLandmarksSize * 3;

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

float overlap(const Box& a, const Box& b) {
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
    std::fill_n(mRecognizer->input(kRecognizerInput), kRecognizerInput, 0.0f);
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
    mDetector = load("blazeface");
    mRecognizer = load("sface");
    mLivenessNear = load("minifasnet_v2");
    mLivenessFar = load("minifasnet_v1se");
    mLandmarks = load("face_landmarks");
    if (mDetector && mRecognizer && mLivenessNear && mLivenessFar && mLandmarks &&
        mDetector->input(kDetectorInput) && mRecognizer->input(kRecognizerInput) &&
        mLivenessNear->input(kLivenessInput) && mLivenessFar->input(kLivenessInput) &&
        mLandmarks->input(kLandmarksInput)) {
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

bool FacePipeline::detect(const Image& image, std::vector<DetectedFace>* result) {
    result->clear();
    if (!prepare()) return false;

    // Averages all pixels, in a square with black borders around the image.
    const int size = std::max(image.width, image.height);
    const int borderX = (size - image.width) / 2, borderY = (size - image.height) / 2;
    float* input = mDetector->input(kDetectorInput);
    for (int y = 0; y < kDetectorSize; y++) {
        const int top = y * size / kDetectorSize, bottom = (y + 1) * size / kDetectorSize;
        for (int x = 0; x < kDetectorSize; x++, input += 3) {
            const int left = x * size / kDetectorSize, right = (x + 1) * size / kDetectorSize;
            int sum[3] = {};
            for (int py = std::max(top - borderY, 0); py < std::min(bottom - borderY, image.height);
                 py++) {
                for (int px = std::max(left - borderX, 0);
                     px < std::min(right - borderX, image.width); px++) {
                    const uint8_t* p = &image.bgr[(static_cast<size_t>(py) * image.width + px) * 3];
                    for (int i = 0; i < 3; i++) sum[i] += p[i];
                }
            }
            const float scale = 2 / (255.0f * (right - left) * (bottom - top));
            for (int i = 0; i < 3; i++) input[i] = sum[2 - i] * scale - 1;
        }
    }
    if (!run(*mDetector)) return false;

    const float* values = mDetector->output(0, kDetectorAnchors * kDetectorValues);
    const float* scores = mDetector->output(1, kDetectorAnchors);
    if (!values || !scores) {
        LOG(ERROR) << "Unexpected face detector output";
        return false;
    }

    std::vector<DetectedFace> faces;
    // Two grids, each with several anchors in the middle of every cell.
    for (const auto& [cells, anchors] : {std::pair{16, 2}, std::pair{8, 6}}) {
        for (int i = 0; i < cells * cells * anchors; i++, values += kDetectorValues, scores++) {
            const float score = 1 / (1 + std::exp(-*scores));
            if (!(score >= kDetectionThreshold)) continue;
            const float anchorX = (i / anchors % cells + 0.5f) / cells;
            const float anchorY = (i / anchors / cells + 0.5f) / cells;
            auto point = [&](int index) -> Point {
                return {(anchorX + values[index] / kDetectorSize) * size - borderX,
                        (anchorY + values[index + 1] / kDetectorSize) * size - borderY};
            };
            const auto center = point(0);
            const float width = values[2] * size / kDetectorSize;
            const float height = values[3] * size / kDetectorSize;
            if (!(width >= 1) || !(height >= 1)) continue;
            faces.push_back({.score = score,
                             .box = {center[0] - width / 2, center[1] - height / 2, width, height},
                             .rightEye = point(4),
                             .leftEye = point(6)});
        }
    }

    // Neighboring anchors report the same face, keep the surest of them.
    std::sort(faces.begin(), faces.end(),
              [](const auto& a, const auto& b) { return a.score > b.score; });
    for (const auto& face : faces) {
        if (std::none_of(result->begin(), result->end(),
                         [&](const auto& other) { return overlap(face.box, other.box) > 0.3f; })) {
            result->push_back(face);
        }
    }
    std::sort(result->begin(), result->end(), [](const auto& a, const auto& b) {
        return a.box.width * a.box.height > b.box.width * b.box.height;
    });
    return true;
}

std::optional<Embedding> FacePipeline::embed(const Image& image,
                                             const std::array<Point, 5>& points) {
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
        imageX += points[i][0] / 5;
        imageY += points[i][1] / 5;
    }
    float a = 0, b = 0, norm = 0;
    for (int i = 0; i < 5; i++) {
        const float sx = points[i][0] - imageX, sy = points[i][1] - imageY;
        const float dx = kTarget[i][0] - targetX, dy = kTarget[i][1] - targetY;
        a += sx * dx + sy * dy;
        b += sx * dy - sy * dx;
        norm += sx * sx + sy * sy;
    }
    const float det = a * a + b * b;
    if (!(det > 0) || !(norm > 0)) return std::nullopt;
    const float ia = a * norm / det, ib = b * norm / det;

    float* input = mRecognizer->input(kRecognizerInput);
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

std::optional<float> FacePipeline::livenessNear(const Image& image, const Box& face) {
    return liveness(*mLivenessNear, 2.7f, image, face);
}

std::optional<float> FacePipeline::livenessFar(const Image& image, const Box& face) {
    return liveness(*mLivenessFar, 4.0f, image, face);
}

std::optional<float> FacePipeline::liveness(Model& model, float scale, const Image& image,
                                            const Box& face) {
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

    float* input = model.input(kLivenessInput);
    for (int y = 0; y < kLivenessSize; y++) {
        const float sy = std::clamp((y + 0.5f) * cropH / kLivenessSize - 0.5f, 0.0f, cropH - 1.0f);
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
}

std::optional<Landmarks> FacePipeline::landmarks(const Image& image, const DetectedFace& face) {
    // Square crop around the face with both eyes at the same height.
    const float roll =
            std::atan2(face.leftEye[1] - face.rightEye[1], face.leftEye[0] - face.rightEye[0]);
    const float scale = std::max(face.box.width, face.box.height) * 1.5f / kLandmarksSize;
    const float c = std::cos(roll) * scale, s = std::sin(roll) * scale;
    const float centerX = face.box.x + face.box.width / 2;
    const float centerY = face.box.y + face.box.height / 2;

    float* input = mLandmarks->input(kLandmarksInput);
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
    const float* score = mLandmarks->output(1, 1);
    if (!points || !score || !std::isfinite(*score)) return std::nullopt;
    // Negative if anything but a face is more likely.
    if (*score < 0) return Landmarks{};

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

    auto toImage = [&](int point) -> Point {
        const float dx = points[point * 3] - kLandmarksSize / 2;
        const float dy = points[point * 3 + 1] - kLandmarksSize / 2;
        return {centerX + c * dx - s * dy, centerY + s * dx + c * dy};
    };
    auto middle = [&](int a, int b) -> Point {
        const auto p = toImage(a), q = toImage(b);
        return {(p[0] + q[0]) / 2, (p[1] + q[1]) / 2};
    };

    return Landmarks{
            .visible = true,
            .points = {middle(33, 133), middle(362, 263), toImage(1), toImage(61), toImage(291)},
            .eyeOpening = opening,
            .headTurn = std::abs(turn),
            .nod = nod,
            .gaze = std::abs(gaze)};
}

}  // namespace face
