# vendor.lineage.accessories

## `IAccessories`

`IAccessories` is an interface that allows managing accessories.

This interface should more or less mimic the behavior of Bluetooth devices, but it's not limited to
Bluetooth accessories.

For some accessories it might be desirable to disable and enable accessories, for example, a
keyboard accessory that is connected but disabled.

It should also support querying the battery status of the accessory, for example with an active pen
that is charged by the device.

The interface will also help connecting accessories to the device with the aid of the framework,
which will keep track of the connection state and report it to the HAL.

### Accessories status

Depending on the type, an accessory can have multiple states. The following states are supported:

- `AccessoryStatus.DISCONNECTED`: The accessory is not connected, thus cannot be enabled.
- `AccessoryStatus.DISABLED`: The device is connected but disabled.
- `AccessoryStatus.ENABLED`: The device is connected and enabled.

The state can only be switched between `ENABLED` and `DISABLED`, and the accessory should be able to
provide the current state.

### Data link

An accessory can report the link it uses to exchange data with the device, for example its
Bluetooth address, through `IAccessoryCallback.onRequestDataLinkConnection()`.

The HAL will then receive updates about the link state through `IAccessory.setDataLinkStatus()`,
containing also common accessory information reported by standard APIs, such as the battery level.

With those information, the HAL can then decide what is the correct information to report to the
framework.

## Support library

The static support library `vendor.lineage.accessories-support-ndk` contains a few classes that will
help with the implementation of the `IAccessories` interface and its accessories.

The fastest way to include it is by adding the following line to your `cc_binary` rule:

```soong
cc_binary {
    ...
    defaults: ["vendor.lineage.accessories-support-ndk-defaults"],
    ...
}
```

This will both add the support lib as a static library and also add the NDK library on the latest
interface version as a shared one (make sure you don't already include a different version of the
NDK library!).
