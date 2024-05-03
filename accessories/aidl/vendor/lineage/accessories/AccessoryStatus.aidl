/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.accessories;

/**
 * The status of an accessory.
 */
@VintfStability
enum AccessoryStatus {
    /**
     * The accessory is not connected.
     */
    DISCONNECTED,

    /**
     * The device is connected but disabled.
     */
    DISABLED,

    /**
     * The device is connected and enabled.
     */
    ENABLED,
}
