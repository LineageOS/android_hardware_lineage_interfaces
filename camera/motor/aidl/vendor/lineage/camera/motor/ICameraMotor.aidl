/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.camera.motor;

import vendor.lineage.camera.motor.CameraFacing;
import vendor.lineage.camera.motor.ICameraMotorCallback;

/**
 * Interface for managing popup camera motor hardware.
 *
 * The HAL manages the underlying motor hardware autonomously (including movement debouncing,
 * obstacle handling, and free-fall retraction).
 *
 * The vendor camera service notifies this HAL when camera devices are opened and closed, the
 * framework registers the callback to interact with the user.
 *
 * Methods called with a camera ID that is not controlled by a motor are ignored.
 */
@VintfStability
interface ICameraMotor {
    /**
     * Set the callback that will receive motor events from the HAL.
     *
     * @param callback The callback to register. If a previous callback was set, it will be
     *                 replaced. Can be null to remove the callback
     */
    oneway void setCallback(@nullable ICameraMotorCallback callback);

    /**
     * Notify the HAL that a camera device has been opened.
     *
     * @param cameraId The Android Camera2 API camera ID that was opened
     * @param facing The facing direction of the camera device
     */
    oneway void onCameraOpened(String cameraId, CameraFacing facing);

    /**
     * Notify the HAL that a camera device has been closed.
     *
     * @param cameraId The Android Camera2 API camera ID that was closed
     */
    oneway void onCameraClosed(String cameraId);

    /**
     * Request the HAL to retry applying the current desired motor state for the given camera.
     *
     * This may be called by the framework after user confirmation to re-extend the camera
     * following a fall retraction (while the camera is still open) or to retry after a
     * recoverable movement error (such as an obstruction).
     *
     * Non-motorized camera IDs are ignored.
     *
     * @param cameraId The Android Camera2 API camera ID
     */
    oneway void retry(String cameraId);

    /**
     * Perform a calibration cycle for the motor associated with the given camera.
     *
     * This call blocks until calibration completes or fails.
     *
     * @param cameraId The Android Camera2 API camera ID
     * @throws EX_ILLEGAL_STATE If the motor cannot be calibrated in its current state
     * @throws EX_UNSUPPORTED_OPERATION If the motor hardware does not support calibration
     * @throws EX_SERVICE_SPECIFIC If the calibration failed due to a hardware error, with a
     *                             MotorError value as the service-specific error code
     */
    void calibrate(String cameraId);
}
