/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <aidl/vendor/lineage/accessories/Accessory.h>

#define LOG_TAG "Accessory"

#include <android-base/logging.h>

using std::optional;
using std::shared_ptr;

namespace aidl {
namespace vendor {
namespace lineage {
namespace accessories {

::ndk::ScopedAStatus Accessory::getAccessoryInfo(AccessoryInfo* _aidl_return) {
    *_aidl_return = mAccessoryInfo;

    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Accessory::setCallback(const shared_ptr<IAccessoryCallback>& callback) {
    mCallback = callback;

    // Notify the callback of all the accessory info
    onAccessoryInfoUpdated();

    // Honor the pending requests
    if (callback != nullptr) {
        mCallback->onRequestDataLinkConnection(mPendingDataLinkInfo);
        mPendingDataLinkInfo = std::nullopt;
    }

    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Accessory::setDataLinkStatus(
        const std::optional<DataLinkStatus>& dataLinkStatus) {
    mDataLinkStatus = dataLinkStatus;

    // Notify the derived accessory if needed
    onDataLinkStatusUpdated();

    return ::ndk::ScopedAStatus::ok();
}

binder_status_t Accessory::dump(int fd, const char** /*args*/, uint32_t /*numArgs*/) {
    ::ndk::ScopedAStatus ret;

    AccessoryInfo accessoryInfo;

    // Get info
    getAccessoryInfo(&accessoryInfo);

    dprintf(fd, "Accessory:\n");
    dprintf(fd, "  id: %s\n", accessoryInfo.id.c_str());
    dprintf(fd, "  type: %d\n", static_cast<int>(accessoryInfo.type));
    dprintf(fd, "  supportsToggling: %d\n", accessoryInfo.supportsToggling);
    dprintf(fd, "  status: %d\n", static_cast<int>(accessoryInfo.status));
    dprintf(fd, "  displayName: %s\n", accessoryInfo.displayName.c_str());
    dprintf(fd, "  firmwareVersion: %s\n", accessoryInfo.firmwareVersion.value_or("").c_str());
    if (accessoryInfo.batteryInfo.has_value()) {
        dprintf(fd, "  battery status: %d\n", static_cast<int>(accessoryInfo.batteryInfo->status));
        dprintf(fd, "  battery level: %d\n", accessoryInfo.batteryInfo->levelPercentage);
    }

    return STATUS_OK;
}

void Accessory::onAccessoryInfoUpdated() {
    if (mCallback != nullptr) {
        mCallback->onAccessoryInfoUpdated(mAccessoryInfo);
    }
}

void Accessory::onRequestDataLinkConnection(const ::std::optional<DataLinkInfo> dataLinkInfo) {
    if (mCallback != nullptr) {
        mPendingDataLinkInfo = std::nullopt;
        mCallback->onRequestDataLinkConnection(dataLinkInfo);
    } else {
        mPendingDataLinkInfo = dataLinkInfo;
    }
}

}  // namespace accessories
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
