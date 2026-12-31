/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <map>
#include <memory>
#include <string>

#include "Model.h"
#include "Qnn.h"

namespace face {

// Runs the models on Qualcomm's compute DSP, with libraries and a model file from the vendor.
class FaceDsp {
  public:
    static bool isAvailable();
    // Keeps the DSP at its highest clocks until this is deleted. Returns null on failure.
    static std::unique_ptr<FaceDsp> open();
    ~FaceDsp();

    // By the name of the TFLite model, with the same input and outputs. Null if missing.
    // The models have to be deleted before the DSP is closed.
    std::unique_ptr<Model> model(const std::string& name);

  private:
    explicit FaceDsp(const qnn::Interface& qnn) : mQnn(qnn) {}

    bool speedUp();
    bool load(const qnn::SystemInterface& system);
    template <typename T>
    bool addModels(const T& info);

    const qnn::Interface& mQnn;
    qnn::BackendHandle mBackend = nullptr;
    qnn::DeviceHandle mDevice = nullptr;
    qnn::ContextHandle mContext = nullptr;
    std::map<std::string, std::unique_ptr<Model>> mModels;
};

}  // namespace face
