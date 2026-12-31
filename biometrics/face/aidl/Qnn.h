/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// The part of Qualcomm's AI Engine Direct (QNN) API that is needed to run a prebuilt context binary
// on the HTP. Written from the public documentation, see SOURCES.md. Only for 64-bit.

#pragma once

#include <cstdint>

namespace qnn {

using Error = uint64_t;
constexpr Error kSuccess = 0;
constexpr uint16_t errorCode(Error error) {
    return error & 0xffff;
}

using BackendHandle = void*;
using ContextHandle = void*;
using DeviceHandle = void*;
using GraphHandle = void*;
using LogHandle = void*;
using ProfileHandle = void*;
using SignalHandle = void*;
using SystemContextHandle = void*;

struct Version {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
};

// Tensors

enum class TensorVersion : uint32_t { V1 = 1, V2 = 2 };
enum class DataType : uint32_t { Float32 = 0x0232, UFixedPoint16 = 0x0416 };
enum class MemoryType : uint32_t { Raw = 0 };
enum class Quantization : uint32_t { ScaleOffset = 0 };

// real = (quantized + offset) * scale
struct ScaleOffset {
    float scale;
    int32_t offset;
};

struct QuantizeParams {
    uint32_t definition;
    Quantization encoding;
    union {
        ScaleOffset scaleOffset;
        uint64_t unused[4];  // The largest alternative has 32 bytes.
    };
};

struct ClientBuffer {
    void* data;
    uint32_t size;  // In bytes.
};

// Version 1 ends after the buffer, the rest is the same.
struct TensorInfo {
    uint32_t id;
    const char* name;
    uint32_t type;
    uint32_t dataFormat;
    DataType dataType;
    QuantizeParams quantizeParams;
    uint32_t rank;
    uint32_t* dimensions;
    MemoryType memoryType;
    ClientBuffer buffer;  // For MemoryType::Raw.
    uint8_t* dynamicDimensions;
    uint32_t sparseParams[3];
    uint8_t isProduced;
};

struct Tensor {
    TensorVersion version;
    TensorInfo info;
};

// Contents of a context binary

enum class GraphInfoVersion : uint32_t { V1 = 1, V2 = 2, V3 = 3 };
enum class BinaryInfoVersion : uint32_t { V1 = 1, V2 = 2, V3 = 3 };

// Version 1 ends after the outputs, version 2 after the updateable tensors.
struct GraphDetails {
    const char* name;
    uint32_t numInputs;
    Tensor* inputs;
    uint32_t numOutputs;
    Tensor* outputs;
    uint32_t numUpdateableTensors;
    Tensor* updateableTensors;
    uint32_t blobInfoSize;
    void* blobInfo;
    uint32_t startOpIndex;
    uint32_t endOpIndex;
};

struct GraphInfo {
    GraphInfoVersion version;
    GraphDetails details;
};

// Also version 2, which only adds a field at the end.
struct BinaryInfoV1 {
    uint32_t backendId;
    const char* buildId;
    Version coreApiVersion;
    Version backendApiVersion;
    const char* socVersion;
    Version hwInfoBlobVersion;
    Version contextBlobVersion;
    uint32_t hwInfoBlobSize;
    void* hwInfoBlob;
    uint64_t contextBlobSize;
    uint32_t numContextTensors;
    Tensor* contextTensors;
    uint32_t numGraphs;
    GraphInfo* graphs;
};

struct BinaryInfoV3 {
    uint32_t backendId;
    const char* buildId;
    Version coreApiVersion;
    Version backendApiVersion;
    const char* socVersion;
    Version contextBlobVersion;
    uint64_t contextBlobSize;
    uint32_t numContextTensors;
    Tensor* contextTensors;
    uint32_t numGraphs;
    GraphInfo* graphs;
    // More fields follow.
};

// Only allocated by the library, as the end is missing.
struct BinaryInfo {
    BinaryInfoVersion version;
    union {
        BinaryInfoV1 v1;  // V1 and V2
        BinaryInfoV3 v3;
    };
};

// Clocks of the HTP

enum class PowerOption : uint32_t { DcvsV3 = 1 };
enum class PowerMode : uint32_t { Performance = 0x10 };
enum class VoltageCorner : uint32_t { Max = 0xa0 };

// The set* fields tell whether the values after them are used.
struct DcvsV3 {
    uint32_t contextId;
    uint32_t setDcvsEnable;
    uint32_t dcvsEnable;
    PowerMode powerMode;
    uint32_t setSleepLatency;
    uint32_t sleepLatency;  // In microseconds.
    uint32_t setSleepDisable;
    uint32_t sleepDisable;
    uint32_t setBusParams;
    VoltageCorner busMin;
    VoltageCorner busTarget;
    VoltageCorner busMax;
    uint32_t setCoreParams;
    VoltageCorner coreMin;
    VoltageCorner coreTarget;
    VoltageCorner coreMax;
};

// The options share the space of a union, none is larger than DcvsV3.
struct PowerConfig {
    PowerOption option;
    DcvsV3 dcvsV3;
};

struct PerfInfrastructure {
    Error (*createPowerConfigId)(uint32_t deviceId, uint32_t coreId, uint32_t* id);
    void* unused;
    Error (*setPowerConfig)(uint32_t id, const PowerConfig** configs);  // Ends with a nullptr.
};

enum class InfrastructureType : uint32_t { Perf = 0 };

// UNVERIFIED: that the type comes before the functions. The documentation lists it first, but it
// always lists unions last. Check for InfrastructureType::Perf before using the functions.
struct Infrastructure {
    InfrastructureType type;
    PerfInfrastructure perf;
};

// Function tables. The entries after the last used one are left out.

struct Interface {
    void* unused0[1];
    Error (*backendCreate)(LogHandle log, const void** configs, BackendHandle* backend);
    void* unused2[6];
    Error (*backendFree)(BackendHandle backend);
    void* unused9[4];
    Error (*contextCreateFromBinary)(BackendHandle backend, DeviceHandle device,
                                     const void** configs, const void* binary, uint64_t size,
                                     ContextHandle* context, ProfileHandle profile);
    Error (*contextFree)(ContextHandle context, ProfileHandle profile);
    void* unused15[5];
    Error (*graphRetrieve)(ContextHandle context, const char* name, GraphHandle* graph);
    Error (*graphExecute)(GraphHandle graph, const Tensor* inputs, uint32_t numInputs,
                          Tensor* outputs, uint32_t numOutputs, ProfileHandle profile,
                          SignalHandle signal);
    void* unused22[17];
    Error (*deviceGetInfrastructure)(Infrastructure* const* infrastructure);
    Error (*deviceCreate)(LogHandle log, const void** configs, DeviceHandle* device);
    void* unused41[2];
    Error (*deviceFree)(DeviceHandle device);
};

struct SystemInterface {
    Error (*contextCreate)(SystemContextHandle* context);
    Error (*contextGetBinaryInfo)(SystemContextHandle context, void* binary, uint64_t size,
                                  const BinaryInfo** info, uint64_t* infoSize);
    void* unused2[1];
    Error (*contextFree)(SystemContextHandle context);
};

// The ABI may change between versions, kDocumented is the one that is described here.
struct Provider {
    static constexpr const char* kGetter = "QnnInterface_getProviders";
    static constexpr Version kDocumented = {2, 41, 0};

    uint32_t backendId;
    const char* name;
    Version coreApiVersion;
    Version backendApiVersion;
    Interface functions;
};

struct SystemProvider {
    static constexpr const char* kGetter = "QnnSystemInterface_getProviders";
    static constexpr Version kDocumented = {1, 16, 0};

    uint32_t backendId;
    const char* name;
    Version systemApiVersion;
    SystemInterface functions;
};

// The type of the function that is called T::kGetter in the library.
template <typename T>
using GetProviders = Error (*)(const T*** providers, uint32_t* count);

}  // namespace qnn
