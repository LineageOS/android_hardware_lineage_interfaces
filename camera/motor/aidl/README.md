# vendor.lineage.camera.motor

## `ICameraMotor`

`ICameraMotor` is a vendor AIDL interface that provides a minimal bridge between the camera
stack, the Android framework, and popup camera motor hardware.

The vendor camera service notifies this HAL when camera devices are opened and closed, and the
framework registers a callback to interact with the user. All hardware-specific behavior—such as
motor actuation, close debouncing, obstacle handling, calibration routines, and free-fall
detection—is managed autonomously by the HAL implementation.

### Camera lifecycle

The HAL is notified whenever a camera device is opened or closed via
`ICameraMotor.onCameraOpened(cameraId, facing)` and `ICameraMotor.onCameraClosed(cameraId)`,
passing the Android Camera2 API camera ID (for example `"1"`) and, on open, its `CameraFacing`
(`FRONT`, `BACK`, `EXTERNAL`, or `UNKNOWN`).

- Methods called with a camera ID that is not controlled by a motor are silently ignored by the
  HAL.
- If a single physical motor serves multiple camera IDs, the HAL tracks which ones are currently
  open and only retracts once all of them are closed.

### Events and recovery

The framework registers an `ICameraMotorCallback` via `ICameraMotor.setCallback()` to receive
asynchronous notifications from the HAL:

- `onError(cameraId, error)`: A `MotorError` occurred (e.g. `POPUP_FAILED`, `RETRACT_FAILED`,
  `FORCED_RETRACT`, `TOO_FREQUENT`, `CALIBRATION_FAILED`, or `UNKNOWN`). For recoverable errors
  such as obstructions or forced retraction, the framework can let the user trigger
  `ICameraMotor.retry(cameraId)` to re-apply the desired state.
- `onCalibrationNeeded(cameraId)`: The motor needs calibration (for example, invalid Hall
  sensor readings or missing calibration data). The framework can prompt the user and invoke
  `ICameraMotor.calibrate(cameraId)` upon confirmation. If calibration is already needed when a
  callback is registered, the HAL should deliver this notification immediately.
- `onFallRetracted(cameraId)`: The HAL detected a device fall (for example by observing
  free-fall or accelerometer sensors via `libsensorndkbridge`) and immediately retracted the camera
  to protect the hardware. If the camera is still open, the framework can inform the user and
  offer to re-extend it via `ICameraMotor.retry(cameraId)`.

## Support library

The shared support library `vendor.lineage.camera.motor-support-ndk` contains helper classes for
implementing the `ICameraMotor` interface:

- `CameraFilter`: Composable filter matching cameras by camera ID(s), `CameraFacing`(s),
  exclusions, and/or custom predicates (AND within a filter, OR across multiple filters).
- `CameraMotor`: Thread-safe `BnCameraMotor` base class managing callback registration, death
  handling, pending calibration notifications, `dump()`, and routing to one or more registered
  `Motor` instances matching each camera event.
- `Motor`: Base class for a single physical motor configured with one or more `CameraFilter`s,
  managing open-camera tracking, asynchronous actuation on a worker thread, close debouncing, fall
  retraction, retries, and serialized calibration.
- `SensorListener`: Wrapper around `libsensorndkbridge` for observing sensors by integer type or
  string type on a dedicated thread.
- `FallDetector`: Built on `SensorListener`, supporting either a dedicated vendor free-fall sensor
  or software-based accelerometer free-fall detection.

The fastest way to include it is by adding the following line to your `cc_binary` rule:

```soong
cc_binary {
    ...
    defaults: ["vendor.lineage.camera.motor-support-ndk-defaults"],
    ...
}
```

This will add both the support library and the NDK library for the latest interface version as
shared libraries (make sure you don't already include a different version of the NDK library!).
