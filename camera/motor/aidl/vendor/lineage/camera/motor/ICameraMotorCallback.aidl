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
     * @param error The error that occurred
     */
    void onError(MotorError error);

    /**
     * Called when the motor requires calibration.
     *
     * The framework should notify the user and allow them to trigger calibration via
     * ICameraMotor.calibrate().
     */
    void onCalibrationNeeded();
}
