/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include "FaceDsp.h"

#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <glob.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace face {

namespace {

#define LIBRARY_DIRECTORY "/vendor/lib64/faceunlock"
constexpr const char* kModelPath = "/vendor/etc/faceunlock/dsp.bin";

// The outputs in the order of the TFLite models.
const std::map<std::string, std::vector<std::string>> kOutputs = {
        {"yunet",
         {"cls_8", "cls_16", "cls_32", "obj_8", "obj_16", "obj_32", "bbox_8", "bbox_16", "bbox_32",
          "kps_8", "kps_16", "kps_32"}},
        {"sface", {"fc1"}},
        {"minifasnet_v2", {"logits"}},
        {"minifasnet_v1se", {"logits"}},
        {"face_landmarks", {"Identity", "Identity_1", "Identity_2"}},
};

bool check(qnn::Error error, const char* what) {
    if (error == qnn::kSuccess) return true;
    LOG(ERROR) << "Failed to " << what << ": " << qnn::errorCode(error);
    return false;
}

// A tensor of the DSP and its values as float.
class Tensor {
  public:
    bool init(const qnn::Tensor& source) {
        mTensor = source;
        auto& tensor = mTensor.info;
        mName = tensor.name;
        mDimensions.assign(tensor.dimensions, tensor.dimensions + tensor.rank);
        size_t count = 1;
        for (uint32_t dimension : mDimensions) count *= dimension;
        mValues.resize(count);

        tensor.name = mName.c_str();
        tensor.dimensions = mDimensions.data();
        tensor.memoryType = qnn::MemoryType::Raw;
        if (tensor.dataType == qnn::DataType::Float32) {
            tensor.buffer = {mValues.data(), static_cast<uint32_t>(count * sizeof(float))};
            return true;
        }
        if (tensor.dataType != qnn::DataType::UFixedPoint16 ||
            tensor.quantizeParams.encoding != qnn::Quantization::ScaleOffset) {
            LOG(ERROR) << "Unexpected type of " << mName;
            return false;
        }
        mScale = tensor.quantizeParams.scaleOffset.scale;
        mOffset = tensor.quantizeParams.scaleOffset.offset;
        mQuantized.resize(count);
        tensor.buffer = {mQuantized.data(), static_cast<uint32_t>(count * sizeof(uint16_t))};
        return true;
    }

    // The tensor points to the other members.
    Tensor() = default;
    Tensor(const Tensor&) = delete;
    Tensor& operator=(const Tensor&) = delete;

    const qnn::Tensor& get() const { return mTensor; }
    std::vector<float>& values() { return mValues; }
    const std::vector<float>& values() const { return mValues; }

    void toDsp() {
        for (size_t i = 0; i < mQuantized.size(); i++) {
            mQuantized[i] = static_cast<uint16_t>(
                    std::clamp(mValues[i] / mScale - mOffset + 0.5f, 0.0f, 65535.0f));
        }
    }
    void fromDsp() {
        for (size_t i = 0; i < mQuantized.size(); i++) {
            mValues[i] = (static_cast<int32_t>(mQuantized[i]) + mOffset) * mScale;
        }
    }

  private:
    qnn::Tensor mTensor = {};
    std::string mName;
    std::vector<uint32_t> mDimensions;
    std::vector<float> mValues;
    std::vector<uint16_t> mQuantized;
    float mScale = 1;
    int32_t mOffset = 0;
};

class DspModel : public Model {
  public:
    static std::unique_ptr<DspModel> create(const qnn::Interface& qnn, qnn::ContextHandle context,
                                            const qnn::GraphDetails& graph) {
        const auto outputs = kOutputs.find(graph.name);
        if (outputs == kOutputs.end()) return nullptr;
        auto model = std::unique_ptr<DspModel>(new DspModel(qnn));
        if (graph.numInputs != 1 || graph.numOutputs != outputs->second.size() ||
            !check(qnn.graphRetrieve(context, graph.name, &model->mGraph), "find a graph") ||
            !model->mInput.init(graph.inputs[0])) {
            return nullptr;
        }
        for (const auto& name : outputs->second) {
            auto* end = graph.outputs + graph.numOutputs;
            auto* source = std::find_if(graph.outputs, end, [&](const qnn::Tensor& tensor) {
                return name == tensor.info.name;
            });
            auto output = std::make_unique<Tensor>();
            if (source == end || !output->init(*source)) return nullptr;
            model->mOutputs.push_back(std::move(output));
        }
        return model;
    }

    float* input(size_t count) override {
        auto& values = mInput.values();
        return values.size() == count ? values.data() : nullptr;
    }

    bool run() override {
        mInput.toDsp();
        std::vector<qnn::Tensor> outputs;
        for (const auto& output : mOutputs) outputs.push_back(output->get());
        if (!check(mQnn.graphExecute(mGraph, &mInput.get(), 1, outputs.data(), outputs.size(),
                                     nullptr, nullptr),
                   "run a model")) {
            return false;
        }
        for (const auto& output : mOutputs) output->fromDsp();
        return true;
    }

    const float* output(size_t index, size_t count) const override {
        if (index >= mOutputs.size()) return nullptr;
        const auto& values = mOutputs[index]->values();
        return values.size() == count ? values.data() : nullptr;
    }

  private:
    explicit DspModel(const qnn::Interface& qnn) : mQnn(qnn) {}

    const qnn::Interface& mQnn;
    qnn::GraphHandle mGraph = nullptr;
    Tensor mInput;
    std::vector<std::unique_ptr<Tensor>> mOutputs;
};

struct Libraries {
    const qnn::Provider* qnn = nullptr;
    const qnn::SystemProvider* system = nullptr;
};

template <typename Interface>
const Interface* provider(const char* library) {
    void* handle = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        LOG(ERROR) << dlerror();
        return nullptr;
    }
    auto getProviders =
            reinterpret_cast<qnn::GetProviders<Interface>>(dlsym(handle, Interface::kGetter));
    const Interface** providers = nullptr;
    uint32_t count = 0;
    if (!getProviders || getProviders(&providers, &count) != qnn::kSuccess || !count)
        return nullptr;
    return providers[0];
}

const Libraries& libraries() {
    static const Libraries loaded = [] {
        // The DSP loads its part of the runtime from here.
        setenv("ADSP_LIBRARY_PATH", LIBRARY_DIRECTORY ";/vendor/dsp/cdsp", 1);
        // Found by name later, as they are not in the default path.
        glob_t stubs;
        if (!glob(LIBRARY_DIRECTORY "/libQnnHtpV*Stub.so", 0, nullptr, &stubs)) {
            for (size_t i = 0; i < stubs.gl_pathc; i++) {
                if (!dlopen(stubs.gl_pathv[i], RTLD_NOW | RTLD_LOCAL)) LOG(ERROR) << dlerror();
            }
        }
        globfree(&stubs);
        return Libraries{provider<qnn::Provider>(LIBRARY_DIRECTORY "/libQnnHtp.so"),
                         provider<qnn::SystemProvider>(LIBRARY_DIRECTORY "/libQnnSystem.so")};
    }();
    return loaded;
}

}  // namespace

bool FaceDsp::isAvailable() {
    static const bool available = !access(kModelPath, R_OK);
    return available;
}

std::unique_ptr<FaceDsp> FaceDsp::open() {
    const auto start = std::chrono::steady_clock::now();
    const auto& [qnn, system] = libraries();
    if (!qnn || !system) return nullptr;
    auto dsp = std::unique_ptr<FaceDsp>(new FaceDsp(qnn->functions));
    if (!check(dsp->mQnn.backendCreate(nullptr, nullptr, &dsp->mBackend), "create the backend") ||
        !check(dsp->mQnn.deviceCreate(nullptr, nullptr, &dsp->mDevice), "open the DSP") ||
        !dsp->speedUp() || !dsp->load(system->functions)) {
        return nullptr;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    LOG(INFO) << "Opened the DSP in "
              << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms";
    return dsp;
}

FaceDsp::~FaceDsp() {
    mModels.clear();
    if (mContext) mQnn.contextFree(mContext, nullptr);
    if (mDevice) mQnn.deviceFree(mDevice);
    if (mBackend) mQnn.backendFree(mBackend);
}

std::unique_ptr<Model> FaceDsp::model(const std::string& name) {
    auto model = mModels.extract(name);
    return model ? std::move(model.mapped()) : nullptr;
}

bool FaceDsp::speedUp() {
    qnn::Infrastructure* infrastructure = nullptr;
    if (!check(mQnn.deviceGetInfrastructure(&infrastructure), "get the clock control")) {
        return false;
    }
    const auto& perf = infrastructure->perf;
    uint32_t id = 0;
    if (!check(perf.createPowerConfigId(0, 0, &id), "create a clock vote")) return false;

    qnn::PowerConfig config = {};
    config.option = qnn::PowerOption::DcvsV3;
    auto& dcvs = config.dcvsV3;
    dcvs.contextId = id;
    dcvs.powerMode = qnn::PowerMode::Performance;
    dcvs.setSleepLatency = 1;
    dcvs.sleepLatency = 40;
    dcvs.setBusParams = 1;
    dcvs.busMin = dcvs.busTarget = dcvs.busMax = qnn::VoltageCorner::Max;
    dcvs.setCoreParams = 1;
    dcvs.coreMin = dcvs.coreTarget = dcvs.coreMax = qnn::VoltageCorner::Max;
    const qnn::PowerConfig* configs[] = {&config, nullptr};
    return check(perf.setPowerConfig(id, configs), "raise the clocks");
}

bool FaceDsp::load(const qnn::SystemInterface& system) {
    const android::base::unique_fd fd(::open(kModelPath, O_RDONLY | O_CLOEXEC));
    struct stat st = {};
    if (fd < 0 || fstat(fd, &st)) {
        PLOG(ERROR) << "Failed to open " << kModelPath;
        return false;
    }
    const size_t size = st.st_size;
    void* data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE | MAP_POPULATE, fd, 0);
    if (data == MAP_FAILED) {
        PLOG(ERROR) << "Failed to map " << kModelPath;
        return false;
    }

    qnn::SystemContextHandle handle = nullptr;
    const qnn::BinaryInfo* info = nullptr;
    uint64_t infoSize = 0;
    const bool ok = check(system.contextCreate(&handle), "create the model reader") &&
                    check(system.contextGetBinaryInfo(handle, data, size, &info, &infoSize),
                          "read the models") &&
                    check(mQnn.contextCreateFromBinary(mBackend, mDevice, nullptr, data, size,
                                                       &mContext, nullptr),
                          "load the models") &&
                    (info->version == qnn::BinaryInfoVersion::V3 ? addModels(info->v3)
                                                                 : addModels(info->v1));
    if (handle) system.contextFree(handle);
    munmap(data, size);
    return ok;
}

template <typename T>
bool FaceDsp::addModels(const T& info) {
    for (uint32_t i = 0; i < info.numGraphs; i++) {
        const auto& graph = info.graphs[i].details;
        auto model = DspModel::create(mQnn, mContext, graph);
        if (!model) {
            LOG(ERROR) << "Unexpected model " << graph.name;
            return false;
        }
        mModels[graph.name] = std::move(model);
    }
    return true;
}

}  // namespace face
