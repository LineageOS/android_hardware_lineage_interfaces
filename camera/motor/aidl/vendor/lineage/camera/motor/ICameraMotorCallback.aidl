/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.camera.motor;

import vendor.lineage.camera.motor.MotorError;

/**
 * Callback for popup camera motor events.
 */
@VintfStability
oneway interface ICameraMotorCallback {
    /**
     * Called when a motor error occurs.
     *
     * @param cameraId The Android Camera2 API camera ID whose motor encountered an error
     * @param error The error that occurred
     */
    void onError(String cameraId, MotorError error);

    /**
     * Called when the motor requires calibration.
     *
     * The framework should notify the user and allow them to trigger calibration via
     * ICameraMotor.calibrate().
     *
     * @param cameraId The Android Camera2 API camera ID whose motor needs calibration
     */
    void onCalibrationNeeded(String cameraId);

    /**
     * Called when the popup camera has been quickly retracted because a device fall was detected.
     *
     * The HAL may monitor device sensors to detect a fall and autonomously retract the camera to
     * prevent damage. The framework should notify the user and may allow them to re-extend the
     * camera via ICameraMotor.retry() if the camera is still open.
     *
     * @param cameraId The Android Camera2 API camera ID that was retracted
     */
    void onFallRetracted(String cameraId);
}
