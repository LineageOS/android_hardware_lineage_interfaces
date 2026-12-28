/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/camera/motor/CameraFacing.h>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace aidl {
namespace vendor {
namespace lineage {
namespace camera {
namespace motor {

/**
 * Filter describing which camera devices a Motor should observe, based on camera ID,
 * CameraFacing, exclusions, and/or a custom predicate.
 *
 * All criteria configured on a single CameraFilter are combined with logical AND.
 * Passing multiple CameraFilter instances to a Motor combines them with logical OR.
 *
 * A default-constructed CameraFilter matches nothing.
 */
class CameraFilter {
  public:
    using Predicate = std::function<bool(const std::string& cameraId, CameraFacing facing)>;

    CameraFilter() = default;

    /**
     * Create a filter matching all cameras (unless further restricted by exclusions/predicates).
     */
    static CameraFilter all();

    /**
     * Create a filter matching a specific Camera2 API camera ID.
     */
    static CameraFilter byId(std::string cameraId);

    /**
     * Create a filter matching any of the given Camera2 API camera IDs.
     */
    static CameraFilter byIds(const std::vector<std::string>& cameraIds);

    /**
     * Create a filter matching cameras with a specific CameraFacing.
     */
    static CameraFilter byFacing(CameraFacing facing);

    /**
     * Create a filter matching cameras with any of the given CameraFacing values.
     */
    static CameraFilter byFacings(const std::vector<CameraFacing>& facings);

    /**
     * Create a filter matching a specific camera ID AND a specific CameraFacing.
     */
    static CameraFilter byIdAndFacing(std::string cameraId, CameraFacing facing);

    /**
     * Create a filter backed by an arbitrary predicate.
     */
    static CameraFilter custom(Predicate predicate);

    /**
     * Restrict this filter to also require cameraId to be in the allowed ID set.
     */
    CameraFilter& withId(std::string cameraId);
    CameraFilter& withIds(const std::vector<std::string>& cameraIds);

    /**
     * Restrict this filter to also require facing to be in the allowed facing set.
     */
    CameraFilter& withFacing(CameraFacing facing);
    CameraFilter& withFacings(const std::vector<CameraFacing>& facings);

    /**
     * Exclude a specific camera ID from matching this filter.
     */
    CameraFilter& excludingId(std::string cameraId);
    CameraFilter& excludingIds(const std::vector<std::string>& cameraIds);

    /**
     * Exclude a specific CameraFacing from matching this filter.
     */
    CameraFilter& excludingFacing(CameraFacing facing);
    CameraFilter& excludingFacings(const std::vector<CameraFacing>& facings);

    /**
     * Attach an additional predicate that must also return true for a match.
     */
    CameraFilter& withPredicate(Predicate predicate);

    /**
     * Returns true if this filter has no match criteria configured (matches nothing).
     */
    bool isEmpty() const;

    /**
     * Evaluate whether the given camera ID and facing match this filter.
     */
    bool matches(const std::string& cameraId, CameraFacing facing) const;

    /**
     * Return camera IDs that are unconditionally matched by this filter regardless of facing
     * (i.e. when only camera IDs are constrained and no facing or custom predicate is set).
     */
    std::vector<std::string> getStaticCameraIds() const;

    std::string toString() const;

  private:
    bool mMatchAll = false;
    std::set<std::string> mCameraIds;
    std::set<CameraFacing> mFacings;
    std::set<std::string> mExcludedCameraIds;
    std::set<CameraFacing> mExcludedFacings;
    Predicate mPredicate;
};

}  // namespace motor
}  // namespace camera
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
