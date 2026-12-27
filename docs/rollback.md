# Stop and restore

Keep the original Windows snapshot and Mac sharing settings until verification is complete. Obtain authorization before changing system settings. Undo only the steps you actually performed.

## Guided setup

To switch back from Preview 3, stop the new window with **Ctrl+C** and double-click the previous executable. Both versions use the same setup record. Use the removal command below only to undo the device configuration.

Stop WinMacBridge with **Ctrl+C**. Reconnect the original Mac on the same USB ports and wait for enumeration. Open Terminal in the folder containing the guided executable. Run the following command and review the two USB IDs before confirming.

```powershell
.\WinMacBridge.exe --undo
```

Undo uses the original device identities, driver choices and dedicated adapter identity saved under `HKLM\SOFTWARE\WinMacBridge\Setup`. It removes the bridge's registration where added, attempts to restore the previous WinUSB, UsbNcm or unbound state, and removes only the dedicated TAP device. It leaves the signed TAP package in the Windows driver store. Reconnect if requested. Original errors such as Codes 10 and 28 can return.

If the USB or TAP identity has changed, stop and check the recorded IDs before making further changes. The registry record is private. Keep it until restoration succeeds. If automated restoration fails, use the saved original choices with the device-specific recovery steps below. The PowerShell snapshot scripts apply only to manual setup. Restore the Mac's previous sharing settings separately if desired.

## Manual setup

1. Stop the foreground process with Ctrl+C or `.\scripts\windows\Stop-Bridge.ps1`. Wait for it to exit. Normal shutdown cancels outstanding transfers, clears TAP media and requests the idle USB alternate. If the cable was pulled, reconnect to the original ports before changing registrations.
2. Restore the Mac's saved Internet Sharing source, destinations and on/off state. If you created the optional `WinMacBridge USB` network service, remove only that service after taking it out of Sharing. Rerun `./scripts/macos/diagnose.sh`. The supplied Mac scripts never edit network settings.
3. If you registered the WinUSB GUID, undo it while both children still use WinUSB. Use the original private snapshot. Preview first, then confirm the second command from an authorized elevated console.

```powershell
$before = Read-Host 'Full path to the original before.json'
.\scripts\windows\Uninstall.ps1 -Snapshot $before
.\scripts\windows\Uninstall.ps1 -Snapshot $before -Apply
```

The script verifies connected IDs and the parent against the snapshot, checks for pre-existing registrations and removes only an exact matching project GUID list. It supports a partially completed registration. If the list changed, stop and compare it manually with the snapshot. No driver packages are deleted.

4. In Device Manager match each of the **two** saved instance IDs again. Use **Roll Back Driver** if available. Otherwise, use **Update driver → Browse my computer → Let me pick** to restore the saved original signed driver for that child. For a previously unbound child, uninstall only that child device without removing a driver package, then reconnect and let Plug and Play re-enumerate it. If the previous binding is unavailable, consult the system administrator with the saved INF and version. Do not uninstall the parent or delete `winusb.inf`. Original error codes 10 and 28 can return.
5. If you installed a new dedicated TAP adapter, verify its GUID was absent in the original snapshot and no VPN uses it. With approval, remove just that adapter in Device Manager. Leave shared drivers and all pre-existing adapters installed. Revert any other optional component installed for this experiment through its original installer.
6. Run `Diagnose.ps1` again and compare services, driver versions, adapter GUIDs, routes and DNS with the baseline. A failed descriptor read does not discard the new JSON. The app installs no background service or startup item. Delete the extracted program folder and, after checking the restored state, private reports when no longer needed.
