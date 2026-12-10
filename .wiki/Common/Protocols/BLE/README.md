# BLE

`Common/Protocols/BLE/`: helpers that sit on the portable [BLEAdapter](../../../Periphery/Adapter/BLEAdapter) contract, so one
application runs on every BLE port (the ESP32 port today). The helpers are headers. A header you do not include costs nothing: no
code, no RAM and no flash. Each helper takes a `BLEAdapter&` or only the data it builds, and none of them knows the chip.

Header folder: `Common/Protocols/BLE/`. Tests: `Common/Protocols/BLE/.test/`, with a host fake of the adapter in `FakeBLEAdapter.h`.

## Helpers

| Helper | Header | What it gives |
|--------|--------|---------------|
| `TypedCharacteristic<T>` | `TypedCharacteristic.h` | A characteristic that holds one trivially copyable value, little-endian on the air |
| `CharacteristicUserDescription` | `CharacteristicUserDescription.h` | The user description descriptor (0x2901), a constant text |
| `PresentationFormatDescriptor<...>` | `PresentationFormatDescriptor.h` | The presentation format descriptor (0x2904), seven constant bytes, and `PresentationFormatCodes` with the named formats and units |
| `AdvertisingDataBuilder` | `AdvertisingDataBuilder.h` | Writes advertising data into a 31-byte buffer, for `AdvertisingConfig::advertisingData` and `scanResponseData` |
| `IBeacon` | `IBeacon.h` | The iBeacon frame, built with the builder |
| `EddystoneFrame` | `EddystoneFrame.h` | The Eddystone UID, URL and TLM frames on service 0xFEAA, built with the builder |
| `ConstantTextCharacteristic` | `ConstantTextCharacteristic.h` | A read-only characteristic whose value is a text in flash |
| `DeviceInformationService` | `DeviceInformationService.h` | The Device Information Service (0x180A) with six optional strings and an optional PnP ID |
| `BatteryService` | `BatteryService.h` | The Battery Service (0x180F) with a level that clamps to 0 to 100 and notifies on a change |
| `ByteStreamService<ReceiveCapacity, MaxValueSize>` | `ByteStreamService.h` | A byte stream on the de facto UART service (6E400001), with a receive ring and chunked writes |
| `HidService<Keyboard, Mouse, ConsumerControl>`, `BleKeyboard`, `BleMouse`, `BleConsumerControl` | `HID/` | HID over GATT (0x1812): the report map from `USBHidReportBuilder`, the reports with their IDs, and the three devices. See [HID](HID) |

## Typed Characteristic

`TypedCharacteristic<T>` stores its value inside the object. `Set()` writes it and `Get()` returns a `Result<T>`, which is
`invalidData` when the stored length is not `sizeof(T)`. An integer or an enum goes on the air as ByteConverter's little-endian
bytes, whatever the host. Any other trivially copyable type goes in its memory layout, and a `static_assert` requires a
little-endian host for that form.

```cpp
TypedCharacteristic<uint16> temperature(BLEAdapter::Uuid(0x2A6E), { .read = true, .notify = true });
temperature.Set(0x0907);               // sent as 07 09
Result<uint16> value = temperature.Get();
```

## Descriptors

The user description takes a text that must outlive the descriptor, such as a string literal. The presentation format takes its
values as template arguments, so the bytes sit in flash and the code names a format and a unit:

```cpp
CharacteristicUserDescription description("Room temperature");

using Celsius = PresentationFormatDescriptor<
	PresentationFormatCodes::formatSint16,
	-2,
	PresentationFormatCodes::unitDegreeCelsius>;
Celsius format;

temperature.AddDescriptor(description);
temperature.AddDescriptor(format);
```

Add the descriptors before the radio starts, with the table. The stack owns 0x2902, so a table with it is refused.

## Advertising Data

`AdvertisingDataBuilder` writes into the caller's buffer. Each `Add...()` returns `outOfRange` when the structure does not fit in
the bytes left, and the check comes before the first byte is written, so a refused call leaves the buffer as it was. `Data()` is the
span for the advertising config:

```cpp
std::array<uint8, BLEAdapter::maxLegacyDataSize> advertisingStorage = {};
AdvertisingDataBuilder advertising(advertisingStorage);
advertising.AddFlags(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
advertising.AddCompleteName("VHAL");

BLEAdapter::AdvertisingConfig config;
config.advertisingData = advertising.Data();
ble.StartAdvertising(config);
```

Lists of UUIDs are the complete lists (0x03 and 0x07). Values are little-endian on the air, and a 128-bit UUID is reversed from its
written order. The builder allocates nothing: it writes into the buffer the caller gives it.

## Beacons

`IBeacon::Build()` and the `EddystoneFrame::Build...()` functions clear the builder and write the whole frame, flags included:

```cpp
const BLEAdapter::Uuid proximity = BLEAdapter::Uuid::FromString("E2C56DB5-DFFB-48D2-B060-D0F5A71096E0");
IBeacon::Build(advertising, proximity, 1, 2, -59);
```

```cpp
EddystoneFrame::BuildUniformResourceLocator(advertising, "https://www.example.com/", -20);
```

A URL is encoded with the scheme byte and up to 17 encoded bytes. The common endings (`.com/`, `.org/` and so on) become one byte
each, and a URL that does not fit, or has no known scheme, is `invalidParameter`. Every frame fits the 31-byte advertisement.

## Device Information

Each string is optional. A `nullptr` string has no characteristic in the table. The texts stay in flash, and each characteristic
is a constant, read-only value:

```cpp
const DeviceInformationService::Strings strings = {
	.manufacturerName = "Acme",
	.firmwareRevision = "1.2.3",
};
DeviceInformationService information(strings);
information.Register(ble);
```

## Battery

`SetLevel(percent)` clamps the value to 0 to 100 and stores it. A level that changed is notified, and an unchanged level is not.
Before the radio starts there are no peers, so the level is stored and nothing is sent.

```cpp
BatteryService battery(ble);
battery.Register();
battery.SetLevel(87);
```

## Byte Stream

`ByteStreamService<ReceiveCapacity, MaxValueSize>` is the byte link of a stream protocol over BLE. The two templates are the
caller's sizes: `ReceiveCapacity` is the receive ring in bytes, and `MaxValueSize` (244 by default, the payload of an MTU of 247)
is the largest write and the largest chunk.

```cpp
ByteStreamService<128> stream(ble);
stream.Register();
stream.onReceive = [](std::size_t count) {
	// Runs in the BLE host task. Only note the count here.
};

// The adapter has one event callback, so forward the events to the stream.
ble.onEvent = [&stream](BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
	stream.OnEvent(event, connection);
};

std::array<uint8, 64> frame = {};
std::size_t sent = stream.Write(frame);      // the bytes taken, in chunks of MTU minus 3
std::array<uint8, 32> received = {};
std::size_t read = stream.Read(received);
```

- **Write** sends each chunk as a notification of the transmit characteristic. The chunk is the smallest MTU of the tracked peers,
  less the 3-byte ATT header, and at most `MaxValueSize`. Until a peer reports its MTU, the chunk is 20 bytes. It returns the bytes
  taken, and it stops at the first chunk the stack refuses.
- **Receive** puts the peer's bytes in the ring. A write is acknowledged when it arrives, so bytes that do not fit are dropped and
  counted in `GetDroppedCount()`. Size the ring for the largest burst between two `Read()` calls.
- The receive characteristic takes a write with or without a response. A write longer than `MaxValueSize` is refused by the stack.

The stream is built to be the byte link of VUB over BLE (#111): `Write()` takes the bytes a link sends, and `Read()` gives the bytes
it receives. The VUB link itself is not part of these helpers.

## Cost

| Helper | RAM | Flash |
|--------|-----|-------|
| `TypedCharacteristic<T>` | `sizeof(T)` in the object, plus the characteristic | Code for the types used |
| `CharacteristicUserDescription` | The descriptor object; the text stays in flash | The text |
| `PresentationFormatDescriptor` | The descriptor object | Seven bytes per instance |
| `AdvertisingDataBuilder` | None: the caller's 31 bytes | Code |
| `IBeacon`, `EddystoneFrame` | None: static functions over the builder | Code for the frames used |
| `DeviceInformationService` | Six characteristic objects and the service; the texts stay in flash | The texts |
| `BatteryService` | The service, the characteristic and one byte | Code |
| `ByteStreamService<R, M>` | `R` bytes of ring, two characteristics of `M` bytes each, and four connection entries | Code |

The objects of a service are referenced by the table, so they live as long as the radio. Declare them `static` or at file scope.

## Limits

These come from the `BLEAdapter` contract, not from the helpers:

- `onEvent` is one callback. The stream needs the events, so the application forwards them to `OnEvent()`.
- The contract has no call that tells whether a peer is subscribed. `Write()` reports the bytes as taken when no peer is subscribed,
  because the stack accepts a notification with no subscriber.
- The stream tracks four connections. Once a fifth one connects, the stream keeps the 20-byte chunk for the rest of the run, because
  it cannot tell the untracked peer's MTU.
- The helpers do not lock the characteristic values. Do not `Set()` a value while a remote write to it can be in progress.
