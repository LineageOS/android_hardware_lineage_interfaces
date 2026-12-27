/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.camera.motor;

/**
 * Error codes reported by a popup camera motor.
 */
@Backing(type="int")
@VintfStability
enum MotorError {
    /**
     * An unknown or unspecified hardware error occurred.
     */
    UNKNOWN = 0,

    /**
     * The motor failed to extend (pop up) the camera, for example due to an obstruction.
     */
    POPUP_FAILED = 1,

    /**
     * The motor failed to retract (take back) the camera, for example due to an obstruction.
     */
    RETRACT_FAILED = 2,

    /**
     * The extended camera was manually forced back into the retracted position.
     */
    FORCED_RETRACT = 3,

    /**
     * The motor was operated too frequently in a short period of time and is temporarily
     * throttled.
     */
    TOO_FREQUENT = 4,

    /**
     * Motor calibration failed.
     */
    CALIBRATION_FAILED = 5,
}
