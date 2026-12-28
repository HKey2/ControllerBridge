# ControllerBridge

[English](README.md) | [日本語](README.ja.md)

- Output mode : Switch-compatible, Switch Pro-compatible, XInput-compatible (POLYMEGA) -> Can be toggled via common settings
- Support for a wide range of controllers, including paddles, trackballs, and flight sticks.
- Fully customizable controls and settings.
- Combined mouse and gamepad output.
- Shift-button switching between primary and alternate button mappings.
- Per-button rapid fire, adjustable in one-press-per-second increments.
- Per-button toggle hold, including press-to-start/stop rapid fire.
- Map mouse, trackball, and paddle movement to any button.
- DS3 pressure-sensitive values ​​and gyro data can be mapped to any analog stick axis.
- Supports vibration for the Switch Pro Controller and DS controllers
- Virtual rolling switch mode.
- Conversion from trackball input to analog stick tilt `Virtual Cursor (Analog)`
- Internal input processing within 1 ms.
- Configurable input polling interval (1–255 ms).
- Up to 16 onboard profiles, with automatic controller matching and shortcut switching.
- Customizable RGB LED colors for each profile.
- Profile backup and restore.
- Saving/restoring individual profiles via QR code
- In Shared settings, use the bottom-left **Save** button to save the displayed settings to a JSON file, and **Restore** to load them into the editor. Choose **Save to device** to apply them. Host mode and display type are included.

## Notice
We have removed the feature—introduced in v0.23.0—that swapped the A/B and X/Y button labels when in "X Mode."
This change was made because the previous implementation caused button labels to be swapped even when using a profile configured for the Nintendo Switch, leading to a discrepancy between the on-screen labels and the actual buttons used during gameplay.
Internal button IDs and positions remain fixed, and the output mode does not choose the displayed names. From v0.33.0, the system list in the button layout lets you select display names manually.
We apologize for any confusion this may have caused.

## Overview

ControllerBridge turns USB controllers into Switch-compatible HID, Xbox 360 XInput and mouse inputs using an unmodified **Waveshare RP2350-USB-A** board. Connect the input controller to USB-A and USB-C to a Windows PC for configuration, or to a Switch 2 (S or Pro mode) / Windows PC (X mode) for play.

[![ControllerBridge in its clear PETG case, with the LED illuminating the lid in a dark setting](docs/images/case/led-dark.jpg)](docs/case.md)

The reference-board case uses a clear PETG lid with a light-diffusing fin. See the [case introduction, sample photos and STL downloads](docs/case.md). It is a remix of [barrenechea's Waveshare RP2350-USB-A Case](https://www.printables.com/model/1261378-waveshare-rp2350-usb-a-case), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Current version

**Current version: v0.38.1 (firmware 0.38.1).** The application uses Japanese on Japanese Windows and English otherwise. This README is available in English and Japanese. Detailed documentation and reference screenshots use English; profile names remain as entered.

**0.38.1 — Restoring all slots**  Restoring all slots or saving settings could time out when no controller was connected to USB-A. Use **Firmware update** to install the fix on the board. Your saved settings and existing backups remain compatible.

**0.38.0 — OLED rotation:** Shared settings → Display now includes **Rotate display 180°**. The setting applies to all display types, is retained after restart, and is included in shared-settings files. It defaults to OFF and preserves existing display settings. Install the bundled firmware to use it.

**0.37.0 GUI r2 — Smoothing:** Trackball and Paddle smoothing in Conversion mapping now supports 1–200%. Existing values keep the same response; 200% corresponds to 100 ms and remains 200% when reopened. Saved profiles and backups retain the same format. Firmware 0.37.0 is unchanged.

**0.37.0 — USB-A reconnection:** Improves recognition after reconnecting a Full Speed controller to the standard board with R13 fitted. No resistor removal or extra setting is required for Full Speed use. Update to the bundled firmware; saved profiles and common settings are retained. Low Speed remains an optional capability for compatible controllers on R13-removed boards.

**0.37.0 — Profile duplication:** If a copied profile is outside the visible list, the list scrolls to show it on the bottom row. If it is already fully visible, the scroll position is retained.

**0.36.0 — RGB LED brightness:** **Shared settings → Display** now offers **Adjust brightness for the OLED reference case** with **OFF / Low / Medium / High** for translucent PETG cases. Low scales nonzero colors to a largest channel of 32, Medium to 96, and High to 255. All three retain channel proportions and also apply to waiting/error flashes and save/profile-switch notifications. Black and blink off phases remain off; saved profile RGB values are unchanged. Changing the brightness level shows the normal operating color immediately, without the one-second purple save indication. The option defaults to OFF and is saved for all profiles. Update to the bundled firmware. See [OLED display and LED brightness](docs/oled-display.md).

**0.35.0 — OLED input views:** **Profile name + transmitted input**, above Detail A in Shared settings, shows the profile name, up to two pressed buttons using the profile's selected button labels, and the active output stick's X/Y values. Names use brackets and fixed abbreviations of at most six characters. **Detail B** now shows raw controller inputs: VID/PID, 32 input button bits, and native X/Y and Rx/Ry values. Install the bundled firmware; existing profile and display selections are retained. See [display formats and limits](docs/oled-display.md).

**0.35.0 — Connection recovery:** If USB communication stops responding, the configurator ends the wait and checks the connection again. **Connect / Reconnect** can restart an automatic connection attempt. Unsaved profile edits are retained, and a save with an unconfirmed reply is not retried automatically. After a communication error during a save, check the device’s saved state after reconnecting. If the previous-transfer message persists, unplug and reconnect USB-C.

**0.34.0 — Native gyro:** In **Pro** output, enable **Gyro (Pro)** for a gamepad profile to use original Switch Pro, Switch 2 Pro or DS3 sensors with the game’s own motion controls. DS3 sends its single rotation sensor to the selected X, Y or Z gyro axis; the other two axes always remain at zero. Keep DS3 still briefly after activation. See [setup and sensor limits](docs/native-motion.md).

**0.34.0 — GameCube output:** Adds a **GC** host mode and two independent analog L/R assignments. Use the separate **GC L** and **GC R** buttons under **Analog inputs**. Select or detect each source, measure its range and record the released value, then save the profile. Existing four stick axes, including DS3 gyro steering, retain their assignments. Select **GC** in Shared settings to use the GameCube adapter format. Games must accept GameCube controllers and their analog triggers; this does not establish compatibility with a specific racing game. Install the bundled firmware; existing settings migrate with GC L/R unassigned. See [GameCube output and analog L/R](docs/gamecube-output.md).

**0.33.0 GUI r2:** Fixed HOME/Guide registration for controllers that report this button with multiple bits. Releasing the button is no longer registered as a press. If HOME was already assigned in reverse, select HOME, press and release the input button, then choose **Save settings to device** to replace that assignment. Existing saved mappings are retained until you register and save them again. Firmware 0.33.0 is unchanged.

**0.33.0 — Button labels:** Choose Switch, Xbox 360, DS3, PS4, or a POLYMEGA system from the system list in the center of the button layout. Use **Save settings to device** to store the choice with each profile. Unnamed buttons remain available for assignment and clearing. A thick blue outline marks a main mapping; an outer purple outline marks an explicit shifted mapping. Labels do not change button positions, mappings, or actual output. Existing settings are preserved and initially use Switch labels. Install the bundled firmware before use. See [button labels and assignment indicators](docs/button-labels.md).

**0.32.0 — OLED display:** Adds a 64×32 OLED status display on GP6/GP7. Shared settings now offers OFF, profile name with measured output polling interval and slot index, a wrapped 30-character name with S/X mode, Detail A with controller VID/PID, IN/OUT polling intervals and input bytes per second, Detail B with hexadecimal raw controller inputs, or Detail C with signed X/Y mouse output counts per second, the input-rate limit from the current polling interval (R), and actual received reports per second (S). The display defaults to OFF; firmware updates preserve an existing saved display type. Display updates follow the active profile and actual output mode. See [OLED setup and limitations](docs/oled-display.md).

**0.32.0 — USB Low Speed:** Adds USB Low Speed button and D-pad input on boards with R13 removed. Low Speed input uses a dedicated button/D-pad path; analog stick, gyro, rumble and mouse output are unavailable on that connection. Rapid fire, toggle and button shift remain available. Stored profiles are retained. See [Low Speed hardware requirements](docs/compatibility.md#low-speed-and-the-unmodified-board).

In the common PS4 input format, released L2/R2 values use zero as neutral. If a stick or trigger is held when button assignment starts, release it before performing the intended gesture. If an earlier incorrect assignment leaves a direction active at rest, clear and relearn that direction with the updated configurator, then save the profile. Existing saved assignments are not changed automatically.

**0.31.0:** Adds common wired PS4-compatible USB input, intended especially for reusing PS4-compatible arcade sticks on Switch. Matching is based on the report format rather than the manufacturer or model ID; devices with a different format remain subject to ordinary HID support. Install the bundled firmware, then unplug and reconnect the controller at USB-A; press HOME after recognition. Use **Add controller** to create a PS4-mode profile. Existing Xbox-mode profiles remain saved and are not converted automatically. Buttons, the D-pad, both sticks and analog triggers are available; this version does not add gyro, rumble, touch gestures or audio support for these controllers. Large HID layouts retain their first 64 scalar input fields per interface; later fields are ignored without preventing connection. Existing slots and settings are retained.

PS4-compatible controllers using the standard USB gamepad format now show both stick Y directions correctly in the setup wizard, matching DUALSHOCK 3. Install the bundled firmware even if the displayed version is already 0.31.0. Existing profiles retain their physical response; rerun the stick wizard if you want to replace an earlier direction setting.

**0.30.0 GUI r4:** LED RGB sliders increase with Up/Right and decrease with Down/Left, one step per arrow-key press. Saved RGB values are retained.

**0.30.0 GUI r3:** **Save settings to device** saves pending edits across all 16 slots together, regardless of the selected row. Restoring a value to its saved setting clears its unsaved mark. Save availability, backup/restore and the close warning share the same pending-settings state.

**0.30.0 GUI r2:** The profile list shows each profile's LED color in a narrow chip at the right edge, using the LED preview correction and a soft glow. Confirming an LED color change updates the draft's chip immediately; save the profile to apply it to the device. Unused slots have no chip. Firmware 0.30.0 is unchanged.

**0.30.0:** Paddle now offers **Virtual Cursor(Analog)** with four destinations: **Left stick (X), Left stick (Y), Right stick (X), Right stick (Y)**. Analog range, curve, speed, smoothing and inertia are stored independently from Trackball. New Paddle profiles start with Left stick (X), minimum 25%, maximum 100%, Low-speed preserve, Speed 3.00, Smoothing 100% and Inertia 0 ms; saved profiles retain their settings. Only the selected axis is controlled; its paired axis retains its assignment. Main Paddle inversion applies. Small movements are retained across ordinary stops, including with short inertia settings. Both Trackball and Paddle offer a **Low-speed preserve** curve: it gives the tiniest movements a square-root-shaped start, smoothly joins a proportional low-to-medium response, then rises more steeply at high speed. Curve is applied before Speed, so sensitivity changes retain their proportional effect below the output ceiling. Trackball and Paddle may share the same stick, with the active source retaining control while it moves. After it stops for 40 ms, the other source can take control with its next movement report. Install the matching firmware; existing slots and settings are retained. See [Paddle setup](docs/configurator-guide.md#paddle-virtual-cursoranalog).

**0.29.0:** Adds **Virtual Cursor(Analog)** to convert trackball movement into analog-stick output. Adjust minimum, maximum and curve, plus Speed, Smoothing and Inertia. Defaults are 25% minimum, 100% maximum, linear, Speed 3.00, Smoothing 60% and Inertia 100 ms. Clear reversals prioritize the new direction, while ordinary corners such as up → right → down keep movement continuous. Use S / Auto(S) on Switch or X / Auto(X) on PC; Pro output is unsupported. Update the bundled firmware together with the app. See [setup instructions](docs/configurator-guide.md#trackball-analog-angle).

**0.28.1:** X output now identifies its supported inputs and rumble to the host during connection. Install the matching firmware to use this change. Rumble still requires a supported controller and an enabled gamepad profile. POLYMEGA rumble compatibility remains unconfirmed.

**0.28.0:** Adds wired DUALSHOCK 3 rumble with **Pro** and **X** output. Enable **Rumble** in its gamepad profile and save. The large motor supports variable strength; the small motor switches on/off. DS3 gyro steering remains available during rumble, with resting calibration protected from vibration. Input setup and recenter-button holds temporarily stop rumble. X output prioritizes input changes in gyro/rumble profiles while ordinary profiles keep their previous timing. Read [Pro output and rumble](docs/configurator-guide.md#pro-output-and-rumble) for setup and limits.

**0.27.0:** Adds **Pro** output using the original Switch Pro protocol and HD rumble forwarding to wired first-generation Switch Pro and Switch 2 Pro controllers. Select **Pro** in **Shared settings**, then enable **Rumble** in that controller’s gamepad profile and save it. Existing profiles keep rumble off. Switch 2 Pro input can use a 1 ms interval even with rumble disabled; save this per profile for precision controls. S/X/Auto remain available; mouse layouts use S when Pro is selected. Pro output does not forward motion sensors, NFC or audio. See [Pro output and rumble](docs/configurator-guide.md#pro-output-and-rumble).

**0.26.0:** Individual axis settings use toggle selections for the whole axis or either direction, with direct digital-button learning on the same screen. Adds single-axis DUALSHOCK 3 gyro steering for LX or RX, with separate setup entry points, per-unit factory calibration, still calibration and a live steering display. Steering remains at the held position. Strong drift protection combines stillness-based zero tracking, noise filtering and a minimum 5% output deadzone. Hold Recenter still for about two seconds to relearn a shifted zero; slow, small turns are suppressed. A Recenter button or chord is shared by both sticks; three accelerometer inputs are available for manual analog assignments. Install the matching configurator and bundled firmware. See [DS3 gyro steering](docs/configurator-guide.md#ds3-gyro-steering).

**0.25.2:** Wired DUALSHOCK 3 input is supported. Individual axis settings expose its 12 pressure values and can combine separate negative and positive analog sources. Equal amounts cancel, including both fully pressed. Press the PS button if input has not started after connection. See [individual axis settings](docs/configurator-guide.md#individual-axis-settings).

First-generation Switch Pro controllers can reconnect automatically after unplugging and reconnecting the USB cable. The host leaves an idle interval before discovery and between unanswered attempts so the controller can finish startup. Install the matching configurator and bundled firmware.

**0.25.1:** X gamepad output uses the reference Xbox 360 USB identity and four-interface layout without a configuration HID. The Windows configurator connects and updates firmware while this layout remains active, with no BOOT-button operation or driver replacement. Install the matching configurator and bundled firmware. See [X output and configuration access](docs/xinput-output.md).

**0.25.0:** Adds an analog stick setup wizard that learns the input source, center and range for all four stick axes from actual movement, with one-sided pedal and inversion support. Source colors and retained reference lines show progress; Setup wizard sits to the left of the individual axis buttons. Input reception runs independently of UI work, reducing profile-switch delays and flicker. This version also includes the X output interval setting and descriptor-processing improvements. Use the bundled 0.25.0 firmware for one-sided pedal mappings. See [analog stick setup](docs/configurator-guide.md#analog-stick-setup-wizard).

**0.24.1:** The profile Input interval also controls X gamepad output: 0 retains reference-compatible timing; 1–255 requests that interval in milliseconds without the 11 ms producer wait. Applying a changed X interval reconnects USB. S and mouse output timing are retained. Native endpoint intervals are parsed at attachment instead of per pointing report. See [latency and polling policy](docs/latency-scheduling.md).

**0.24.0:** Auto is now selectable alongside fixed S and X. Auto tries X first and switches to S once if X is not accepted within five seconds. It never cycles back or retries the other mode during that selection. The configurator shows the active result as Auto (X) or Auto (S); profiles and numeric shared settings are retained.

**0.23.2:** Fixed wired 8BitDo Arcade Stick initialization. X output now follows the connected reference’s USB packet sizes, endpoint numbers, interface descriptors, strings, short capability replies and report timing. Settings remain accessible with the existing PIDs; a dedicated build can override the PIDs if needed. Saved profile and shared-settings formats are unchanged. See [XInput compatibility and remaining differences](docs/xinput-output.md).

**0.23.1:** X output now uses VID `045E`, retaining PIDs `4005` (gamepad) and `4006` (gamepad + mouse). The firmware answers wired Xbox 360 input/motor capability requests used during initialization. Configuration access supports both the old and new identities. Japanese Shared settings now labels the selector **出力モード** and X as **X : Xbox360互換**. See [XInput compatibility and supported scope](docs/xinput-output.md).

**0.23.0:** Shared settings now ends with **S / Auto / X**. S retains the previous output and is the default; Auto is disabled; X uses wired Xbox 360 XInput. X sends HOME as Guide. The current version uses fixed button names and positions in every mode. The host mode is shared by all profiles and persists after restart. USB reconnects after a verified mode save, and settings remain accessible in X mode. Wired Switch 2 Pro input is also supported. See [XInput output and Switch 2 Pro setup](docs/xinput-output.md).

**0.22.0 GUI r4:** The four header actions—Firmware update, Connect / Reconnect, Profile switching and Shared settings—now use equal widths, sized for their labels and the display scale.

**0.22.0 GUI r3:** Fixed flicker when switching output tabs and repeated scaling that could push shared settings out of view on high-DPI displays. Added a [sample slot configuration](samples/README.md), also included in the release ZIP.

**0.22.0 GUI r2:** Trackball's click-conversion mode is now named **Virtual Cursor** in Conversion mapping and Shared settings. Paddle retains **Virtual Rolling**. This is a display-name change; behavior and saved settings are unchanged.

**0.22.0 settings UI:** Shared settings groups click conversion, Trackball Hold and Paddle Virtual Rolling, with pseudo-inertia inside Hold. Conversion mapping omits the redundant profile-only notice. Save to device and Apply to draft are disabled until settings differ from their opening values; reverting all edits disables the action again. Conversion mapping is aligned with the right-hand profile actions. The deletion confirmation explains that dragging remains disabled until all pending edits are saved to the device. Japanese board references consistently use 「デバイス」. The main profile editor now groups Trackball and Paddle in separate raised panels, enclosing each source's enable switch, gain, inversion and conversion controls.

**Firmware 0.20.18:** USB mouse uses a dedicated movement path, bypassing gamepad conversion state while preserving pointer gain, inversion, paddle axis, clicks and rapid fire. Gamepad and combined output retain their conversion behavior. See [implementation verification and memory](docs/verification.md).

**0.20.21:** Elite Series 2 gets one additional automatic recovery cycle if GIP startup times out. Successful initialization returns the LED to cyan while waiting for the first input; leaving the controller untouched does not trigger a reconnect. Existing profiles and settings are retained. See [MS-GIPUSB startup and LED states](docs/xbox-one-input.md).

**0.20.20:** MS-GIPUSB input for wired Xbox One-family controllers is available, including the separate Xbox button and Elite paddle fields. Elite Series 2 input and reconnection after bridge restart/firmware update were verified. Connect by USB and choose **Add controller** to create its mappings. Existing mouse-mode conversion preferences remain preserved. Other models and physical Switch/game output still need verification. See [MS-GIPUSB input](docs/xbox-one-input.md).

**0.20.19:** Selecting USB mouse retains both movement-to-gamepad conversion flags and shows their ON/OFF values in grey. Conversion is inactive in this mode. Returning to Gamepad or Mouse + Gamepad restores the retained settings. Saving and reloading also preserves them; install the matching 0.22.0 firmware. Pointer settings remain editable.

**Earlier GUI correction:** Fixed overlapping text when switching modes in Mouse UDLR settings. Clarified the Paddle Virtual Rolling label to **Output analog stick** and its description to **Converts the paddle's virtual angle into analog-axis tilt.**

**0.22.0: conversion settings now belong to each profile.** Open **Conversion mapping** to choose four Trackball targets, two Paddle targets (negative/positive), both conversion modes, and Virtual Rolling stick, reversal and rotation step. Choose **Apply to draft**, then **Save settings to device**. Paddle targets remain the same when changing the pointer's X/Y output axis. Rotation steps are 5/10/15/20/30/40/45/60/90°, default 30°.

**Shared settings** provides device-wide click threshold (default 64 pt), pressed time (30 ms), released interval (20 ms), Hold threshold (1 pt), **inertia threshold 8 pt/20 ms, decay factor 0.90 and decay interval 100 ms**, and rotation sensitivity (1.0°/pt). Enable pseudo-inertia separately in each profile under **Conversion mapping → Trackball → Hold → Enable pseudo-inertia**. It defaults to disabled, including migrated profiles. Saving shared settings preserves unsaved profile drafts.

Each axis starts inertia when its measured displacement over the last 20 ms exceeds the threshold. Small input does not replenish it. Existing inertia retains 90% each interval and ends at or below 8; there is no maximum-duration setting. Initial amounts 14–15 last 600 ms, 16 lasts 700 ms and 36 lasts about 1.5 seconds. A qualifying reversal cancels that axis immediately. Hold is a binary button output: the decaying internal amount determines duration, while actual game speed also depends on the game's key repeat.

Older v5/v6 device banks and JSON v2/v3 files can be converted. Device migration copies the former shared maps, modes and rotation step into every profile; Paddle takes left/right for an old X profile or up/down for an old Y profile. Shift now supports three keys: only the old fourth key is removed, preserving the first three, shifted mappings and rapid-fire settings. Old JSON did not contain shared conversion settings, so imports use the connected device's retained migration defaults or standard defaults while disconnected and display a notice. Check the converted mappings before saving. New profiles/banks use v8 and JSON exports v5. Keep a pre-upgrade backup for any downgrade.

Pointer gain remains Trackball 1.0–256.0× (default 16.0) and Paddle 1.0–10.0× (default 1.0). Pointer gain, inversion and Paddle output axis remain per-profile. Combined output runs conversion alongside pointer movement; USB mouse-only retains preferences without running conversion. Rapid fire remains 1–60 cycles per second, initially 20 when enabled. See the [user guide](docs/configurator-guide.md#conversion-mapping-and-shared-settings).

![ControllerBridge profile list, English interface](docs/gui-main-en.png)

## Quick start

1. Connect the board's USB-C port to Windows and run `ControllerBridge.exe`. It includes its Windows x64 runtime and matching firmware; no separate .NET installation is needed.
2. Follow the automatic firmware guide if it appears, or choose **Firmware update**. For first installation, the dialog immediately waits for reconnection with BOOT held and shows only **Cancel**. Reconnect USB-C while holding BOOT; detection opens the final overwrite confirmation. Choose **Yes** to transfer the bundled firmware and check its version after restart.
3. Connect the input controller directly to USB-A.
4. For a controller without a matching profile, the first available slot is selected automatically. Choose **Add controller**, confirm the device, map its inputs, configure any axes, and save.
5. Reconnect USB-C to the Switch 2. The board selects the matching saved profile without a PC.

Only one configurator instance can run. Close other bridge configuration tools while using it. **Firmware update** checks the running version and required features. It exits without writing when both match; a different version or missing toggle/expanded-curve support opens the update confirmation. Firmware without the version-query command follows the BOOT connection and overwrite-confirmation route. See the [firmware update guide](docs/firmware-update.md).

At startup and during background discovery, the tool checks firmware before reading settings. A factory-state RP2350-USB-A exposing Pico SDK USB (`2E8A:0009`), a board in RP2350 BOOT mode (`2E8A:000F`), or a detected bridge with no readable version shows **Device unsupported** and automatically opens the firmware installation guide. A readable different version opens the update guide. With no recognized board, the status is **Device not connected** and no guide opens. Cancelling the wait or declining the final confirmation keeps the unsupported status visible without repeating the guide during that connection; an observed disconnection rearms guidance for the next attachment. Background retries preserve drafts and do not repeatedly disable or repaint the editor. **Firmware update** remains available for manual installation or USB identities outside these recognized cases.

New input detection never opens a registration confirmation or writes settings. Selection happens once per attachment, so later manual browsing is preserved. Modal windows and ongoing operations defer the move. Pending edits are retained when an empty slot is selected. A full bank shows a nonmodal no-empty-slot message only when no matching profile exists. If settings or deletions are pending, **Add controller** asks to save before continuing. **Yes** saves all slot changes and opens registration; **No** cancels the operation and retains the edits. Registration since 0.19.0 verifies the original input connection and empty destination at both transfer start and commit; install the matching bundled firmware to use this protection.

This release adds hold-to-shift button mappings. Existing 0.16.0–0.19.0 settings migrate to the new format with shift disabled, preserving the main mappings, axes, IDs, shortcuts, output settings and LED colors. Back up all slots before updating if you may need to return to older firmware: old firmware cannot read the new format. Pre-0.16.0 records remain unsupported and start with 16 unused slots. See [button shift](docs/button-shift.md).

## Profiles and output

The board stores **16 slots**, including multiple settings for one controller. Each profile stores matching information, a name and stable ID, mappings, button shift, rapid fire, input interval, mouse settings, output mode, combined-mode button behavior, and LED color.

- **Duplicate profile** copies into the closest unused slot below the selection and appends an available `[2]`, `[3]`, etc. to its stored name. If the copied profile is outside the visible list, the list scrolls to show it on the bottom row. Save the new slot to persist it.
- **Delete profile** clears the selected slot when you save it.
- **LED RGB settings**, below Delete profile, selects the default dim blue (0, 0, 1) or exact R/G/B values from 0 to 255. Save the slot to apply it. Black (0, 0, 0) turns the ready LED off; status notifications still take priority. A six-digit RGB code field below the spinners accepts web colors with or without a leading # and stays synchronized with the channels. The preview uses a fixed display-only gamma of 4.0; saved RGB values remain exact.
- Drag a profile, or use `Alt+Up` / `Alt+Down`, to reorder saved slots. Pending settings prompt you to save and continue. Completed moves save immediately and carry IDs, shortcuts, and selections with them.
- **Save all slots** and **Restore all slots** use one JSON file for all 16 slots and the profile switching settings. Current backups use `ControllerBridge.Slots` version 10. Versions 2, 3 and 5 through 9 can also be restored. Version 2 has no shifted mappings.
- **Button shift…**, in the mapping editor, learns one to three physical keys. Holding all keys activates a button-only shifted page; unchanged outputs inherit the main mapping. Choose **Apply to draft**, then save the slot. All four axes stay common. See the [shift guide](docs/button-shift.md) for consumption, remapping and shortcut rules.
- **Shared settings** saves common thresholds, timings, sensitivity, inertia tuning and S/X host mode. **Conversion mapping** edits targets, modes, rotation steps and inertia enable in the selected profile draft. See [settings](docs/configurator-guide.md#conversion-mapping-and-shared-settings).
- **Profile switching...** configures a roughly one-second BOOT hold or a controller shortcut. The selected profile is retained across reconnections.

Selecting an output tab edits the profile. Choose **Save settings to device** to persist it. A single click in the list opens a profile for editing. Double-click another saved profile for the connected controller to activate it and move the **Connected** marker. **Use this profile** performs the same action. Pending settings prompt you to save and continue. Profiles for another controller cannot be activated this way.

| Output tab | Behavior |
|---|---|
| Gamepad | Buttons, directions, and stick axes as a Switch-compatible gamepad |
| USB mouse | Relative movement and mouse buttons |
| Mouse + Gamepad | Separate mouse and gamepad HID interfaces |

Only the combined tab offers **Button behavior: Mouse / Controller**. Mouse behavior sends left/right clicks and gamepad Minus/Plus/HOME. Controller behavior sends all mapped gamepad controls while the mouse supplies movement. A USB layout change reconnects USB-C while the USB-A input host continues running.

For the EGRET II mini Paddle Controller, trackball and paddle can be enabled independently. Trackball gain is 1.0-256.0, default 16.0; paddle gain is 1.0-10.0, default 1.0, both in 0.1 steps. Input interval `0` uses the controller descriptor; `1`–`255` sets the requested interval in milliseconds. For example, `1` requests input every millisecond. NAK responses mean request rate is not the same as fresh data rate.

Internal input processing refers to the bridge's work between receiving input and preparing output. It excludes controller scanning, USB polling waits, game processing, and display latency.

## Documentation and compatibility

Start with the [user guide](docs/configurator-guide.md). The [documentation index](docs/README.md) also links the current storage/protocol reference, GPIO porting instructions, LED behavior, compatibility limits, and verification results.

The standard input path supports one directly connected Full Speed device, four HID interfaces, eight IN endpoints, 64-byte input packets, and 256 observed fields. A separate Low Speed input path for R13-removed boards handles HID button and D-pad inputs in packets up to 8 bytes. Supported Low Speed controllers include the retro freak standard controller and the retro-bit GENERATIONS bundled controller; both require a registered profile. See the [hardware requirements and input limits](docs/compatibility.md#low-speed-and-the-unmodified-board). Hubs, Bluetooth, High Speed, HID array inputs, and arbitrary vendor initialization are outside the supported scope. Low Speed remains unavailable on the original board with R13 fitted.

EGRET controls, X68000 Z JOYCARD controls, and wired M30 Switch-compatible input have been tested. Cyber Stick input has been observed, but game-specific analog play remains unverified. The Xbox 360-format backend is implemented without physical-input verification. Combined output can depend on the game's player assignment. **Combat School movement speed remains unresolved.** See [compatibility and limits](docs/compatibility.md).

## Source layout

| Path | Responsibility |
|---|---|
| `lib/controller_usb` | PIO USB host, enumeration, input protocols, HID decoding |
| `lib/ps4_usb_protocol` | Common PS4-compatible USB Feature-session framing and validation |
| `lib/controller_device` | Native RP2350 USB device, gamepad/mouse output and Feature transport |
| `lib/controller_bridge` | Mapping, queues, profiles, storage, switching, measurements |
| `apps/egret_switch` | Normal bridge firmware and status LED |
| `gui/ControllerBridge` | ControllerBridge WinForms application |
| `boards` | Board definitions; see the [GPIO guide](docs/gpio-assignment.md) for application pin constants |
| `hardware/case` | Printable case STL files and their CC BY 4.0 attribution |
| `tools` | Product build scripts |

Core 1 handles input; core 0 handles mapping and output. The normal bridge uses vendored Pico-PIO-USB for input and this project's native USB implementation for output.

## Build

Use the existing pinned Pico SDK 2.1.1, Arm GCC 14.2.1, and .NET 9 SDK. The GUI targets `net9.0-windows`. Build scripts check dependencies and do not install, upgrade, or change system toolchains.

```powershell
.\tools\build-firmware.ps1
.\tools\build-configurator.ps1 -Restore
```

The configurator build also builds the normal firmware and embeds that exact UF2 with its SHA-256 manifest. Outputs are `build/ControllerBridge.uf2`, `dist/ControllerBridge.exe`, and a separate `dist/ControllerBridge.uf2` for manual recovery. Omit `-Restore` when GUI dependencies are already restored. Firmware tools default to `%USERPROFILE%\.pico-sdk`; use `-PicoSdkPath` and `-PicoToolsRoot` for another existing installation.

## Profile QR images

Right-click a registered profile and choose **QR Export** to preview its QR image, save it as PNG, or copy the image with **Ctrl+C**. Images are 680×680 pixels with 8×8-pixel QR modules, **Controller Bridge v0.38.1** above the QR, and the profile name below. It contains one profile, including current edits.

Right-click an unused slot and choose **QR Import**, then open an image or paste it with **Ctrl+V**. Check the profile name and choose **Import**; use **Save settings to device** to apply the imported draft. Common settings, profile-switch shortcuts, slot order, and the active selection are not included. Existing JSON import and export remain available.

## Memory budget

Allocation figures for the current firmware, calculated from its binary and linker sections:

| Resource | Used or reserved | Remaining |
|---|---:|---:|
| Flash, 2,097,152 bytes | Code/initial values 215,928; persistent storage 49,152 | 1,832,072 |
| SRAM, 532,480 bytes | Static data 171,484; two stacks 8,192 | 352,804 |
| One bank copy, 16,384 bytes | Payload 14,676 + header 16 | 1,692 |
| Saved measurement, 4,096 bytes | Payload 3,784 + header 16 | 296 |
| Common settings, 4,096 bytes | Legacy header/payload 56 + alignment 8 + direction/mode/display/LED/rotation records 228 | 3,804 |

Static SRAM consists of vector table 272, initialized data 46,816, and BSS 124,396 bytes. The minimum heap reservation of 2,048 bytes is included in remaining SRAM. These are allocation figures, not measured peak stack/heap values. Profile size is 896 bytes, bank payload 14,676 bytes, and UF2 432,128 bytes.

## Repository contents and license

Diagnostic output under `captures/`, build outputs, release binaries, and caches are ignored. Pico-PIO-USB is vendored without its Git history and verified against recorded hashes.

Project code is provided under the [BSD 2-Clause License](LICENSE), copyright 2026 HKey2. Third-party code retains its own licenses under `third_party/` and `licenses/`. QR generation and reading use [ZXing.Net](https://github.com/micjahn/ZXing.Net) under the [Apache License 2.0](licenses/ZXing.Net-Apache-2.0.txt). The remixed case STL files are separately licensed under [CC BY 4.0](hardware/case/LICENSE.md), with attribution to the original designer, barrenechea.

Switch 2 initialization commands are adapted from SDL under its [zlib license](licenses/SDL-zlib.txt); see the pinned source and protocol references in [XInput output](docs/xinput-output.md).

PS4-compatible USB input uses the project's BSD-licensed [protocol library and interoperability specification](docs/ps4-usb-protocol.md). PS4-console output is not included; saving an authentication response alone cannot enable a different controller to answer a fresh console challenge.
