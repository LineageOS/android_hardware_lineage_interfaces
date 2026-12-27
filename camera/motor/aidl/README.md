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

- `onError(error)`: A `MotorError` occurred:
  - `POPUP_FAILED`: The motor failed to extend the camera (e.g. due to an obstruction).
  - `RETRACT_FAILED`: The motor failed to retract the camera (e.g. due to an obstruction).
  - `FALL_RETRACTED`: The HAL detected a device fall (for example by observing free-fall or
    accelerometer sensors via `libsensorndkbridge`) and immediately retracted the camera to protect
    the hardware.
  - `FORCED_RETRACTED`: The popup camera was manually forced back into the retracted position
    (most likely pushed down by the user).
  - `TOO_FREQUENT`: The motor was operated too frequently in a short period and is temporarily
    throttled.
  - `CALIBRATION_FAILED`: Motor calibration failed.
  - `UNKNOWN`: An unknown or unspecified hardware error occurred.

  For recoverable errors (such as obstructions, `FALL_RETRACTED`, or `FORCED_RETRACTED`), the
  framework can inform the user and let them trigger `ICameraMotor.retry()` to re-apply the
  desired state.
- `onCalibrationNeeded()`: The motor needs calibration (for example, invalid Hall sensor readings
  or missing calibration data). The framework can prompt the user and invoke
  `ICameraMotor.calibrate()` upon confirmation. If calibration is already needed when a callback is
  registered, the HAL should deliver this notification immediately.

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
  retraction, forced retraction, retries, and serialized calibration.
- `SensorListener`: Wrapper around `libsensorndkbridge` for observing sensors by integer type or
  string type on a dedicated thread, with `dump()` diagnostics.
- `AccelerometerFallDetector`: Built on `SensorListener`, observes `ASENSOR_TYPE_ACCELEROMETER`
  to detect free-fall based on an acceleration magnitude threshold and duration, with `dump()`
  diagnostics.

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

### Binder thread pool requirement for `SensorListener` / `AccelerometerFallDetector`

`SensorListener` (and `AccelerometerFallDetector`) receives sensor events over Binder callbacks
via `libsensorndkbridge`. Services using either class must start a Binder thread pool with at
least 2 threads in `main()` before registering/joining:

```cpp
ABinderProcess_setThreadPoolMaxThreadCount(2);
ABinderProcess_startThreadPool();
```

Leaving the thread pool at `0` threads (the single-threaded default used by minimal AIDL HALs) will
prevent `libsensorndkbridge` callbacks from being delivered.
