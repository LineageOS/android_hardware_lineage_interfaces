/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.camera.motor;

/**
 * The direction a camera faces relative to the device's screen.
 */
@Backing(type="int")
@VintfStability
enum CameraFacing {
    /**
     * Camera facing is unknown.
     */
    UNKNOWN = 0,

    /**
     * The camera faces the same direction as the device's screen (front-facing).
     */
    FRONT = 1,

    /**
     * The camera faces the opposite direction as the device's screen (rear-facing).
     */
    BACK = 2,

    /**
     * The camera is an external camera with no fixed facing relative to the device's screen.
     */
    EXTERNAL = 3,
}
