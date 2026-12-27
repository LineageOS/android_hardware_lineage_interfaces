/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.camera.motor;

/**
 * Error codes reported by a popup camera motor.
 */
@VintfStability
enum MotorError {
    /**
     * An unknown or unspecified hardware error occurred.
     */
    UNKNOWN,

    /**
     * The motor failed to extend (pop up) the camera, for example due to an obstruction.
     */
    POPUP_FAILED,

    /**
     * The motor failed to retract (take back) the camera, for example due to an obstruction.
     */
    RETRACT_FAILED,

    /**
     * The motor was operated too frequently in a short period of time and is temporarily
     * throttled.
     */
    TOO_FREQUENT,

    /**
     * The motor has been quickly retracted because a device fall was detected.
     *
     * The HAL may monitor device sensors to detect a fall and autonomously retract the camera to
     * prevent damage. The framework should notify the user and may allow them to re-extend the
     * camera via ICameraMotor.retry() if the camera is still open.
     */
    FALL_RETRACTED,

    /**
     * The motor has been manually forced back into the retracted position, most likely by the user.
     *
     * The framework should notify the user and may allow them to re-extend the camera via
     * ICameraMotor.retry() if the camera is still open.
     */
    FORCED_RETRACTED,

    /**
     * Motor calibration failed.
     */
    CALIBRATION_FAILED,
}
