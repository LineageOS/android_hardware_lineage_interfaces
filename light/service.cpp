/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Lights.h"

#define LOG_TAG "android.hardware.light-service.lineage"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#ifdef ENABLE_COLOR_BALANCE
#include "ColorBalance.h"
#endif

using ::aidl::android::hardware::light::Lights;
#ifdef ENABLE_COLOR_BALANCE
using ::aidl::vendor::lineage::livedisplay::ColorBalance;
#endif

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    std::shared_ptr<Lights> lights = ndk::SharedRefBase::make<Lights>();

    const std::string instance = std::string() + Lights::descriptor + "/default";
    binder_status_t status = AServiceManager_addService(lights->asBinder().get(), instance.c_str());
    CHECK(status == STATUS_OK);

#ifdef ENABLE_COLOR_BALANCE
    std::shared_ptr<ColorBalance> colorBalance = ndk::SharedRefBase::make<ColorBalance>(lights);

    const std::string balanceInstance = std::string() + ColorBalance::descriptor + "/default";
    status = AServiceManager_addService(colorBalance->asBinder().get(), balanceInstance.c_str());
    CHECK(status == STATUS_OK);
#endif

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // should not reach
}
