# BLE HID

`Common/Protocols/BLE/HID/`: HID over GATT over [BLEAdapter](../../../../Periphery/Adapter/BLEAdapter). A keyboard, a mouse and a consumer
control, in any combination, on one HID service (0x1812). The report maps are the USB report descriptors of
[USBHidReportBuilder](../USB/Class/HID/USBHidReportBuilder), so a device has the same reports on USB and on BLE. The helpers are headers
and cost nothing until they are used. See the [BLE helpers](README).

Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.

| Header | What it gives |
|--------|---------------|
| `HidService.h` | `HidService<Keyboard, Mouse, ConsumerControl>`: the service, with only the reports that are chosen |
| `HidReportMap.h` | The report IDs, the report lengths and the report maps, built with `USBHidReportBuilder` |
| `HidReport.h` | One Report characteristic with its Report Reference, and its `Send()` |
| `BleKeyboard.h` | Presses, releases, typed text and the LED output report |
| `BleMouse.h` | Buttons, moves and the wheel |
| `BleConsumerControl.h` | One 16-bit consumer usage, pressed and released |
| `HidAdvertising.h` | The 0x1812 service UUID in the advertising data, and the HID appearances |

## Example

A keyboard that types a string when a host subscribes to its input report:

```cpp
// File scope: the GATT table and the report callbacks point into these objects while the radio runs.
HidService<true, false, false> hid;
BleKeyboard keyboard(ble, hid.KeyboardInput(), hid.KeyboardOutput());
DeviceInformationService information(DeviceInformationService::Strings{ .manufacturerName = "Acme" });
volatile bool hostReady = false;

void StartKeyboard() {
	// The service and the information service are added before the radio starts.
	hid.Register(ble);
	information.Register(ble);

	// Runs in the BLE host task, so it only sets a flag.
	hid.KeyboardInput().onSubscription = [](bool subscribed) {
		hostReady = subscribed;
	};

	BLEAdapter::Parameters parameters;
	parameters.appearance = HidAdvertising::appearanceKeyboard;
	parameters.bonding = true;
	ble.SetParameters(parameters);

	std::array<uint8, BLEAdapter::maxLegacyDataSize> advertisingStorage = {};
	AdvertisingDataBuilder advertising(advertisingStorage);
	advertising.AddFlags(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
	HidAdvertising::AddServiceUuid(advertising);
	advertising.AddAppearance(HidAdvertising::appearanceKeyboard);

	BLEAdapter::AdvertisingConfig config;
	config.advertisingData = advertising.Data();
	ble.StartAdvertising(config);
}

// In the application loop.
void Loop() {
	if (hostReady) {
		hostReady = false;
		keyboard.TypeText("Hello from VHAL\n");
	}
}
```

`TypeText()` returns the characters typed. A character that is refused, or one with no key, stops the text there, so a longer text is
typed from the first character that was not taken.

## Security and Bonding

Every HID characteristic and descriptor is `Security::Encrypted`, read and write. A peer that is not bonded cannot read the report map or
send a report, so the application turns bonding on in `BLEAdapter::Parameters` (`parameters.bonding = true`) before `SetParameters()`.

The Client Characteristic Configuration (0x2902) that a notifying report has belongs to the stack, not to the helper. The contract has no
way to set its security, so it is the port's: ESP-IDF's HID device makes its CCCD writes encrypted (`ESP_GATT_PERM_WRITE_ENCRYPTED` in
`ble_hidd.c`), and a port that does less leaves the subscription open.

## Report IDs

The report map carries one report ID per device, and each Report characteristic carries the same ID in its Report Reference (0x2908).
The Report Reference value is two bytes: the ID, then the type (1 input, 2 output).

| Device | Report ID | Reports |
|--------|-----------|---------|
| Keyboard | 1 | Input, 8 bytes (modifiers, reserved, six keys); output, 1 byte (LEDs) |
| Mouse | 2 | Input, 4 bytes (buttons, X, Y, wheel) |
| Consumer control | 3 | Input, 2 bytes (one 16-bit usage) |

The value of a Report characteristic is the report without its ID byte. The IDs are chosen by the library: the references give none, and
any non-zero values work.

## Composition

`HidService<WithKeyboard, WithMouse, WithConsumerControl>` picks the reports by its template arguments. A device that is not chosen has no
characteristic in the table, no item in the report map, no storage (the member is an empty stand-in), and a call for it does not compile.

```cpp
HidService<false, true, false> mouseOnly;     // one report, no keyboard code, no keyboard storage
BleMouse mouse(ble, mouseOnly.MouseInput());
```

The keyboard, mouse and consumer control classes hold no GATT objects. They send through the report the service holds, so a device class
is a state machine, and the report is the one the table shows.

## Advertising

`HidAdvertising::AddServiceUuid()` adds the complete 16-bit list with 0x1812 to an `AdvertisingDataBuilder`. The appearance codes are
`appearanceGenericHid` (0x03C0), `appearanceKeyboard` (0x03C1) and `appearanceMouse` (0x03C2), the values of ESP-IDF's
`ESP_HID_APPEARANCE_*`. Set the same value in `BLEAdapter::Parameters::appearance`.

## Device Information

A HID device needs a PnP ID (0x2A50) in the Device Information Service. `DeviceInformationService` takes it as an optional second
argument, a `DeviceInformationService::PnpId` that the application keeps in flash:

```cpp
constexpr DeviceInformationService::PnpId pnpId = DeviceInformationService::PnpId::Make(0x02, 0x1234, 0xABCD, 0x0100);
DeviceInformationService information(strings, &pnpId);
```

The seven bytes are the source, then the vendor ID, the product ID and the version, each little-endian. The layout is the `pnp_val` of
ESP-IDF's `ble_hidd.c`. Without a `PnpId` there is no characteristic.

## Behaviour

- **No notification before a subscription.** Each report keeps its value, and a host that subscribes later reads it. Until the subscription
  a key press or a move changes the state of the device, and nothing is notified.
- **Refused notifications.** A notification that the stack refuses is returned as `busy`. The keyboard restores the state the change
  started from, so the caller retries. `Tap()` leaves the key held when its release is refused, and `Release()` sends it again. The mouse
  keeps the movement that was not taken, pending, for the next `Move()`, `Scroll()` or `Flush()`.
- **No subscriber.** The mouse drops its pending movement, so a host that subscribes later does not get it as one jump. The keyboard keeps
  its keys: the state is what is held, and the next report carries it.
- **One peer.** The service tracks the last subscription change of each report. It has one host at a time.
- **No `onEvent`.** The service never uses the adapter's single event callback, so the application can use it for something else.

## Not built yet

- **No boot protocol and no Protocol Mode.** The boot keyboard and boot mouse reports, and the Protocol Mode characteristic that selects
  them, are not in the service. The references differ here: ESP-IDF always adds a Protocol Mode characteristic and adds the boot
  characteristics only for reports in boot mode (`ble_hidd.c`), while the nRF8001 driver has neither. The service follows the nRF8001
  driver, which runs the report protocol alone. A host that needs the boot protocol, such as a BIOS, does not get it from this service.
- **No multiple hosts.** One subscription per report is tracked, and a second host is not told apart from the first.
- **No Feature reports and no External Report Reference (0x2907).** The report map has input and output reports only.
