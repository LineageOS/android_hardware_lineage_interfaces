/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/accessories/BnAccessory.h>

namespace aidl {
namespace vendor {
namespace lineage {
namespace accessories {

/**
 * Base accessory class with helper methods.
 */
class Accessory : public BnAccessory {
  public:
    Accessory() = default;
    Accessory(const Accessory&) = delete;

    ::ndk::ScopedAStatus getAccessoryInfo(AccessoryInfo* _aidl_return) override;
    ::ndk::ScopedAStatus setCallback(
            const ::std::shared_ptr<IAccessoryCallback>& callback) override;
    ::ndk::ScopedAStatus setDataLinkStatus(
            const std::optional<DataLinkStatus>& dataLinkStatus) override;

    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;

  protected:
    /**
     * Call this when mAccessoryInfo has been updated.
     */
    void onAccessoryInfoUpdated();

    /**
     * Call this to ask the framework to connect to the accessory.
     * 
     * If the callback isn't set, the request will be cached: The last request will be remembered.
     */
    void onRequestDataLinkConnection(const ::std::optional<DataLinkInfo> dataLinkInfo);

    /**
     * Called when mDataLinkStatus has been changed, it is optional to override this if the data
     * link mechanism will never be used by this accessory.
     */
    virtual void onDataLinkStatusUpdated() {}

    /**
     * The cached accessory informations, this will be returned by getAccessoryInfo().
     * This should be updated by the subclass and subsequently call onAccessoryInfoUpdated().
     */
    AccessoryInfo mAccessoryInfo;

    /**
     * Pending data link info to send to the framework once the callback registers.
     */
    ::std::optional<DataLinkInfo> mPendingDataLinkInfo;

    /**
     * The cached data link status reported by the framework.
     */
    ::std::optional<DataLinkStatus> mDataLinkStatus;

  private:
    ::std::shared_ptr<IAccessoryCallback> mCallback;
};

}  // namespace accessories
}  // namespace lineage
}  // namespace vendor
}  // namespace aidl
