/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.accessories;

import vendor.lineage.accessories.AccessoryInfo;
import vendor.lineage.accessories.AccessoryStatus;
import vendor.lineage.accessories.BatteryInfo;
import vendor.lineage.accessories.IAccessoryCallback;

/**
 * Interface for interacting with an accessory.
 */
@VintfStability
interface IAccessory {
    /**
     * Get the accessory information.
     *
     * @return The accessory information
     */
    AccessoryInfo getAccessoryInfo();

    /**
     * Get the current accessory status.
     *
     * @return The accessory status
     */
    AccessoryStatus getAccessoryStatus();

    /**
     * Set the callback to receive accessory status updates.
     *
     * The callback will also receive all accessory informations through the available methods
     * as soon as the callback is registered.
     *
     * @param callback The callback to register. If a previous callback was set, it will be
     *                 replaced. Can be null to remove the callback
     */
    oneway void setCallback(@nullable IAccessoryCallback callback);

    /**
     * Set the accessory enabled state.
     *
     * @param enabled True to enable the accessory, false to disable it
     * @throw EX_UNSUPPORTED_OPERATION if either the accessory or the current state does not support
     *        toggling
     * @see AccessoryInfo.supportsToggling
     */
    void setEnabled(boolean enabled);

    /**
     * Get the battery information.
     *
     * @return The battery information if supported, else null
     * @throw EX_UNSUPPORTED_OPERATION if either the accessory or the current state does not support
     *        querying the battery information
     * @see AccessoryInfo.supportsBatteryQuerying
     */
    BatteryInfo getBatteryInfo();

    /**
     * Set whether the data link of the accessory is connected.
     *
     * The framework calls this when the link described by AccessoryInfo.dataLink connects or
     * disconnects, and once with the current state when it starts tracking it. Until then, the
     * link should be considered disconnected.
     *
     * @param connected True if the data link is connected, false otherwise
     * @see AccessoryInfo.dataLink
     */
    oneway void setDataLinkConnected(boolean connected);
}
