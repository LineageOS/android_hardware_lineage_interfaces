/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.biometrics.face-service.lineage"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <cstdlib>

#include "Face.h"
#include "OpenAuthEngine.h"

using aidl::android::hardware::biometrics::face::Face;
using aidl::android::hardware::biometrics::face::OpenAuthEngine;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    std::shared_ptr<Face> face = ndk::SharedRefBase::make<Face>(
            std::make_unique<OpenAuthEngine>("/vendor/etc/faceunlock"));
    const std::string instance = std::string(Face::descriptor) + "/default";
    binder_status_t status = AServiceManager_addService(face->asBinder().get(), instance.c_str());
    CHECK_EQ(status, STATUS_OK);

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
