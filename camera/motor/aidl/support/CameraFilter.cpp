/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/camera/motor/CameraFilter.h>

#include <sstream>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

CameraFilter CameraFilter::all() {
    CameraFilter filter;
    filter.mMatchAll = true;
    return filter;
}

CameraFilter CameraFilter::byId(std::string cameraId) {
    CameraFilter filter;
    filter.withId(std::move(cameraId));
    return filter;
}

CameraFilter CameraFilter::byIds(const std::vector<std::string>& cameraIds) {
    CameraFilter filter;
    filter.withIds(cameraIds);
    return filter;
}

CameraFilter CameraFilter::byFacing(CameraFacing facing) {
    CameraFilter filter;
    filter.withFacing(facing);
    return filter;
}

CameraFilter CameraFilter::byFacings(const std::vector<CameraFacing>& facings) {
    CameraFilter filter;
    filter.withFacings(facings);
    return filter;
}

CameraFilter CameraFilter::byIdAndFacing(std::string cameraId, CameraFacing facing) {
    CameraFilter filter;
    filter.withId(std::move(cameraId)).withFacing(facing);
    return filter;
}

CameraFilter CameraFilter::custom(Predicate predicate) {
    CameraFilter filter;
    filter.withPredicate(std::move(predicate));
    return filter;
}

CameraFilter& CameraFilter::withId(std::string cameraId) {
    mCameraIds.insert(std::move(cameraId));
    return *this;
}

CameraFilter& CameraFilter::withIds(const std::vector<std::string>& cameraIds) {
    for (const auto& id : cameraIds) {
        mCameraIds.insert(id);
    }
    return *this;
}

CameraFilter& CameraFilter::withFacing(CameraFacing facing) {
    mFacings.insert(facing);
    return *this;
}

CameraFilter& CameraFilter::withFacings(const std::vector<CameraFacing>& facings) {
    for (const auto& facing : facings) {
        mFacings.insert(facing);
    }
    return *this;
}

CameraFilter& CameraFilter::excludingId(std::string cameraId) {
    mExcludedCameraIds.insert(std::move(cameraId));
    return *this;
}

CameraFilter& CameraFilter::excludingIds(const std::vector<std::string>& cameraIds) {
    for (const auto& id : cameraIds) {
        mExcludedCameraIds.insert(id);
    }
    return *this;
}

CameraFilter& CameraFilter::excludingFacing(CameraFacing facing) {
    mExcludedFacings.insert(facing);
    return *this;
}

CameraFilter& CameraFilter::excludingFacings(const std::vector<CameraFacing>& facings) {
    for (const auto& facing : facings) {
        mExcludedFacings.insert(facing);
    }
    return *this;
}

CameraFilter& CameraFilter::withPredicate(Predicate predicate) {
    if (mPredicate && predicate) {
        Predicate prev = std::move(mPredicate);
        Predicate next = std::move(predicate);
        mPredicate = [prev = std::move(prev), next = std::move(next)](const std::string& cameraId,
                                                                      CameraFacing facing) {
            return prev(cameraId, facing) && next(cameraId, facing);
        };
    } else if (predicate) {
        mPredicate = std::move(predicate);
    }
    return *this;
}

bool CameraFilter::isEmpty() const {
    return !mMatchAll && mCameraIds.empty() && mFacings.empty() && !mPredicate;
}

bool CameraFilter::matches(const std::string& cameraId, CameraFacing facing) const {
    if (isEmpty()) {
        return false;
    }

    if (!mCameraIds.empty() && mCameraIds.find(cameraId) == mCameraIds.end()) {
        return false;
    }

    if (!mFacings.empty() && mFacings.find(facing) == mFacings.end()) {
        return false;
    }

    if (mExcludedCameraIds.find(cameraId) != mExcludedCameraIds.end()) {
        return false;
    }

    if (mExcludedFacings.find(facing) != mExcludedFacings.end()) {
        return false;
    }

    if (mPredicate && !mPredicate(cameraId, facing)) {
        return false;
    }

    return true;
}

std::vector<std::string> CameraFilter::getStaticCameraIds() const {
    std::vector<std::string> ids;
    if (mCameraIds.empty() || !mFacings.empty() || !mExcludedFacings.empty() || mPredicate) {
        return ids;
    }

    for (const auto& id : mCameraIds) {
        if (mExcludedCameraIds.find(id) == mExcludedCameraIds.end()) {
            ids.push_back(id);
        }
    }
    return ids;
}

std::string CameraFilter::toString() const {
    if (isEmpty()) {
        return "(empty)";
    }

    std::ostringstream oss;
    bool first = true;
    auto appendSep = [&]() {
        if (!first) {
            oss << ' ';
        }
        first = false;
    };

    if (mMatchAll) {
        appendSep();
        oss << "all";
    }

    if (!mCameraIds.empty()) {
        appendSep();
        oss << "id=[";
        bool firstItem = true;
        for (const auto& id : mCameraIds) {
            if (!firstItem) oss << ',';
            firstItem = false;
            oss << id;
        }
        oss << ']';
    }

    if (!mFacings.empty()) {
        appendSep();
        oss << "facing=[";
        bool firstItem = true;
        for (const auto& facing : mFacings) {
            if (!firstItem) oss << ',';
            firstItem = false;
            oss << aidl::vendor::lineage::camera::motor::toString(facing);
        }
        oss << ']';
    }

    if (!mExcludedCameraIds.empty()) {
        appendSep();
        oss << "excludeId=[";
        bool firstItem = true;
        for (const auto& id : mExcludedCameraIds) {
            if (!firstItem) oss << ',';
            firstItem = false;
            oss << id;
        }
        oss << ']';
    }

    if (!mExcludedFacings.empty()) {
        appendSep();
        oss << "excludeFacing=[";
        bool firstItem = true;
        for (const auto& facing : mExcludedFacings) {
            if (!firstItem) oss << ',';
            firstItem = false;
            oss << aidl::vendor::lineage::camera::motor::toString(facing);
        }
        oss << ']';
    }

    if (mPredicate) {
        appendSep();
        oss << "customPredicate";
    }

    return oss.str();
}

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
