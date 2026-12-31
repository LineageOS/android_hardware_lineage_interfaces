/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>

namespace face {

class Model {
  public:
    virtual ~Model() = default;

    // Returns null unless the input has the given number of values.
    virtual float* input(size_t count) = 0;
    virtual bool run() = 0;
    // Returns null unless the output has the given number of values.
    virtual const float* output(size_t index, size_t count) const = 0;
};

}  // namespace face
