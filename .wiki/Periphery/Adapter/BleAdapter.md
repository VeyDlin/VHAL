# BleAdapter

Abstract adapter for Bluetooth Low Energy. It covers the peripheral role (advertising and a GATT server), the observer role (scanning), the central role (connecting to a peer) and a GATT client over a central connection. The central role and the client are optional: a port without them returns `notSupported` (see [Central and GATT Client](#central-and-gatt-client)).

Header: `#include <Adapter/BleAdapter.h>`

## Not a Template

`BleAdapter` is a plain class, not a template. A chip's built-in radio and an external BLE driver both implement it, and portable code takes a `BleAdapter&` without knowing which one it got.

All BLE types are nested in the class (`BleAdapter::Uuid`, `BleAdapter::Service`, `BleAdapter::Characteristic`, and so on). A driver's types cannot clash with those of another driver, and each type is reached through the adapter it belongs to.

The members of each class are in the project's order: public data, protected data, private data, public methods, protected methods, then private methods. The order changes nothing for users. `AttributeValue`, the base of `Characteristic` and `Descriptor`, holds the value storage and is not used directly.

## GATT Table Lifecycle

The GATT table is declared before the radio starts and is fixed after that:

1. Create the `Service` and `Characteristic` objects. They must outlive the radio.
2. Register each service with `AddService()`, and add its characteristics with `Service::AddCharacteristic()`.
3. Call `SetParameters()`. It builds the table and starts the radio.
4. Once the radio is started, the table is fixed. `AddService()` returns `busy`.

Characteristic values can still change after the start, with `Set()` or `SetValue()`. `Notify()` sends the current value to the subscribed peers.

On the ESP32 port, `Stop()` is not supported, so the table cannot be changed for the rest of the run. See [ESP32 Port](#esp32-port).

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `AddressType` | `Public`, `Random` | Kind of a device address |
| `Security` | `Open`, `Encrypted`, `Authenticated` | Access requirement of a characteristic, see [Security](#security) |
| `Event` | `Connected`, `Disconnected`, `AdvertisingStopped`, `ScanStopped`, `MtuChanged`, `SecurityChanged`, `ConnectFailed`, `ConnectCancelled`, `PairingFailed` | Link and radio events, see [Events](#events) |
| `IoCapability` | `None`, `DisplayOnly`, `KeyboardOnly`, `DisplayYesNo`, `KeyboardDisplay` | Input and output capability used for pairing, see [Parameters](#parameters) |

## Types

### Uuid

```cpp
struct Uuid {
    static constexpr uint8 maxSize = 16;
    uint8 bytes[maxSize];       // Most significant byte first
    uint8 size;                 // 2 or 16. 0 is an empty UUID
};
```

| Member | Description |
|--------|-------------|
| `Uuid()` | Empty UUID, `size` `0` |
| `Uuid(uint16 shortUuid)` | 16-bit UUID, `size` `2`. `bytes[0]` holds the high byte |
| `Uuid(const char (&text)[N])` | Implicit and `consteval`: a text literal. Takes 32 hex digits for a 128-bit UUID, or exactly 4 for a 16-bit one, such as `"2A6E"`. Dashes are ignored anywhere, and letter case does not matter. Any other literal, such as a wrong digit or length or an empty text, is a compile error. A literal is read by the compiler, so the text is not in the image |
| `static FromString(const char *text)` | `constexpr`. For a text known only at run time. Takes 32 hex digits. Dashes are ignored anywhere, and letter case does not matter. Any other input, including `nullptr`, a 4-digit text or a wrong digit count, gives an empty UUID. A valid string gives `size` `16` |
| `IsValid()` | `true` when `size` is `2` or `16` |
| `operator==`, `operator!=` | Compare `size` and the bytes |

Byte order: `bytes` holds the UUID in the order it is written. The literal `"6E400001-B5A3-F393-E0A9-E50E24DCCA9E"` gives `bytes[0]` = `0x6E`, and so does `Uuid::FromString()` on the same text. The ESP32 port converts to the byte order NimBLE uses, so the application always works in the written order.

### Address

```cpp
struct Address {
    MacAddress address;
    AddressType type = AddressType::Public;
};
```

| Field | Description |
|-------|-------------|
| `address` | Device address. `address.bytes[0]` is the first octet as printed. `MacAddress` is defined in `Adapter/Utilities/NetworkTypes.h` |
| `type` | `Public` or `Random` |

### Properties

```cpp
struct Properties {
    bool read = false;
    bool write = false;
    bool writeWithoutResponse = false;
    bool notify = false;
    bool indicate = false;
};
```

| Field | Description |
|-------|-------------|
| `read` | Peers can read the value |
| `write` | Peers can write the value, with a response |
| `writeWithoutResponse` | Peers can write the value, without a response |
| `notify` | The value can be sent as a notification |
| `indicate` | The value can be sent as an indication |

All fields default to `false`.

### Security

Access requirement of a characteristic. `readSecurity` guards everything that sends the value: a read, and the subscription to notifications and indications. A peer that subscribes over a link that is not good enough is refused. `writeSecurity` applies when `properties.write` or `properties.writeWithoutResponse` is set.

| Value | Requirement |
|-------|-------------|
| `Open` | None. The default |
| `Encrypted` | A bonded or paired link |
| `Authenticated` | A bonded or paired link, and the pairing was protected against a man in the middle |

### Characteristic

```cpp
class Characteristic : public AttributeValue {
public:
    Uuid uuid;
    Properties properties;
    Security readSecurity = Security::Open;
    Security writeSecurity = Security::Open;
    Callback::Function<void(ConnectionHandle connection)> onRead;
    Callback::Function<void(ConnectionHandle connection)> onWrite;
    Callback::Function<void(ConnectionHandle connection, bool notify, bool indicate)> onSubscribe;

    Characteristic(Uuid uuid, Properties properties, uint8 *buffer, uint16 capacity);
    Characteristic(Uuid uuid, Properties properties, const uint8 *value, uint16 size);

    void AddDescriptor(Descriptor& descriptor);
};
```

The value is stored in the caller's buffer. The buffer must outlive the characteristic.

The second constructor makes a constant value: read-only bytes, such as a `const` array in flash. The characteristic has no writable storage. A table that gives it the `write` or `writeWithoutResponse` property is refused by `SetParameters()` with `invalidParameter`. `SetValue()` and `Set()` return `notSupported`, and `GetStorage()` returns `nullptr`. `GetValue()` and `GetLength()` work as usual and read the flash bytes.

`AddDescriptor()` appends a descriptor to the characteristic. Adding the same descriptor again does nothing. See [Descriptor](#descriptor).

| Field | Description |
|-------|-------------|
| `uuid`, `properties` | Set by the constructor |
| `readSecurity`, `writeSecurity` | Access requirement, see [Security](#security) |
| `onRead` | Runs before the value is sent to the peer. It can call `Set()` to refresh the value |
| `onWrite` | Runs after a remote write is stored |
| `onSubscribe` | Runs when a peer changes its subscription, when a bonded peer comes back with one, and with `false` for both when the connection of a subscribed peer ends. `notify` and `indicate` are the flags the peer now has set |

| Method | Return | Description |
|--------|--------|-------------|
| `SetValue(const uint8 *data, uint16 size)` | `ResultStatus` | Store `size` bytes. `outOfRange` when `size` is above the capacity. `invalidParameter` when `data` is `nullptr` and `size` is above `0`. A `size` of `0` empties the value |
| `Set<T>(const T& value)` | `ResultStatus` | Store the bytes of a trivially copyable object. Same statuses as `SetValue()` |
| `GetValue()` | `const uint8 *` | The buffer. Only the first `GetLength()` bytes are valid |
| `GetLength()` | `uint16` | Length of the stored value |
| `GetCapacity()` | `uint16` | Size of the buffer |
| `Get<T>()` | `Result<T>` | The stored value as `T`. `invalidData` when the stored length is not `sizeof(T)` |
| `IsConstant()` | `bool` | `true` for a constant value |

The port also uses `GetStorage()`, `SetLength()`, `valueHandle`, `next` and `descriptors`. Applications do not call them.

### CharacteristicStatic

```cpp
template<uint16 Capacity>
class CharacteristicStatic : public Characteristic {
public:
    CharacteristicStatic(Uuid uuid, Properties properties);
};
```

Same as `Characteristic`, but the buffer of `Capacity` bytes is part of the object. The object must still outlive the radio, so keep it static or in a long-lived object.

```cpp
static ABle::CharacteristicStatic<4> level(ABle::Uuid(0x2A6F), { .read = true, .notify = true });
```

### Descriptor

```cpp
class Descriptor : public AttributeValue {
public:
    struct Permissions {
        bool read = false;
        bool write = false;
    };

    Uuid uuid;
    Permissions permissions;
    Security readSecurity = Security::Open;
    Security writeSecurity = Security::Open;
    Callback::Function<void(ConnectionHandle connection)> onRead;
    Callback::Function<void(ConnectionHandle connection)> onWrite;

    Descriptor(Uuid uuid, Permissions permissions, uint8 *buffer, uint16 capacity);
    Descriptor(Uuid uuid, Permissions permissions, const uint8 *bytes, uint16 size);
};
```

A descriptor of a characteristic, such as the user description (`0x2901`) or the presentation format (`0x2904`). It has the same value storage as `Characteristic`, and the same methods: `SetValue()`, `Set()`, `GetValue()`, `GetLength()`, `GetCapacity()`, `Get<T>()` and `IsConstant()`. `readSecurity` applies when `permissions.read` is set, and `writeSecurity` applies when `permissions.write` is set. `onRead` runs before the value is sent, and `onWrite` runs after a remote write is stored. Both run in the host task.

Attach the descriptor with `Characteristic::AddDescriptor()`. The descriptor must outlive the radio, like the characteristic.

The stack owns the Client Characteristic Configuration descriptor (`0x2902`): notify and indicate add it themselves. A table that holds it is refused by `SetParameters()` with `invalidParameter`.

The second constructor makes a constant descriptor, with the same rules as a constant characteristic. A constant descriptor with `permissions.write` is refused by `SetParameters()` with `invalidParameter`.

```cpp
static uint8 userDescription[16];
static ABle::Descriptor description(ABle::Uuid(0x2901), { .read = true, .write = true }, userDescription, sizeof(userDescription));

level.AddDescriptor(description);
```

### Service

```cpp
class Service {
public:
    Uuid uuid;
    explicit Service(Uuid uuid);
    void AddCharacteristic(Characteristic& characteristic);
};
```

| Member | Description |
|--------|-------------|
| `uuid` | Service UUID |
| `AddCharacteristic()` | Appends the characteristic to the service. A characteristic belongs to one service. Adding one that is already in the list does nothing. No status is returned |

The `characteristics` and `next` members are used by the port.

### Parameters

```cpp
struct Parameters {
    const char *deviceName = "VHAL";
    uint16 appearance = 0;
    bool bonding = false;
    bool secureConnections = true;
    bool mitm = false;
    IoCapability ioCapability = IoCapability::None;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `deviceName` | `"VHAL"` | GAP device name. `nullptr` sets no name and advertises none |
| `appearance` | `0` | GAP appearance code |
| `bonding` | `false` | Keep the keys of a paired peer, so it can reconnect with encryption |
| `secureConnections` | `true` | Use LE Secure Connections for pairing |
| `mitm` | `false` | Request protection against a man in the middle. The device must show or take a number for it: with `ioCapability` `None`, `SetParameters()` returns `invalidParameter` |
| `ioCapability` | `None` | Input and output capability of this device. Only the passkey display action is handled, see [Callbacks](#callbacks) |

### AdvertisingConfig

```cpp
struct AdvertisingConfig {
    bool connectable = true;
    uint16 intervalMinMs = 100;
    uint16 intervalMaxMs = 150;
    uint32 durationMs = 0;
    bool includeName = true;
    const Uuid *serviceUuids = nullptr;
    uint8 serviceUuidCount = 0;
    const uint8 *manufacturerData = nullptr;
    uint8 manufacturerDataSize = 0;
    std::span<const uint8> advertisingData = {};
    std::span<const uint8> scanResponseData = {};
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `connectable` | `true` | `false` advertises without accepting connections |
| `intervalMinMs` | `100` | Shortest advertising interval, in milliseconds. The ESP32 range is in [ESP32 Port](#limits) |
| `intervalMaxMs` | `150` | Longest advertising interval, in milliseconds |
| `durationMs` | `0` | Advertising time, in milliseconds. `0` advertises until stopped. A value above the NimBLE limit `BLE_HS_FOREVER` also runs without a limit |
| `includeName` | `true` | Advertise the device name. It goes into the scan response when it does not fit the advertisement |
| `serviceUuids` | `nullptr` | Service UUIDs to advertise. Only needed during the call |
| `serviceUuidCount` | `0` | Number of entries in `serviceUuids`. Limit: `maxAdvertisedUuids` |
| `manufacturerData` | `nullptr` | Manufacturer-specific data. Only needed during the call |
| `manufacturerDataSize` | `0` | Length of `manufacturerData` |
| `advertisingData` | empty | Raw advertising data, sent as given. At most 31 bytes. When it is not empty, `includeName`, `serviceUuids` and `manufacturerData` are ignored, because the caller has built the whole structure |
| `scanResponseData` | empty | Raw scan response data, sent as given. At most 31 bytes. Empty sends no scan response. When it is not empty, it replaces the response that the port builds from the name |

The raw fields are for an application that builds its own advertising structures, such as a beacon frame. Without them, the port builds the fields from the other members as before:

```cpp
const uint8 advertisement[] = { 0x02, 0x01, 0x06, 0x03, 0x03, 0x0F, 0x18 };
ble.StartAdvertising({ .advertisingData = advertisement });
```

### ScanConfig

```cpp
struct ScanConfig {
    bool active = false;
    uint16 intervalMs = 100;
    uint16 windowMs = 50;
    uint32 durationMs = 0;
    bool filterDuplicates = true;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `active` | `false` | `true` for an active scan, `false` for a passive scan |
| `intervalMs` | `100` | Time between the starts of two scan windows, in milliseconds |
| `windowMs` | `50` | Length of one scan window, in milliseconds. Must not be above `intervalMs` |
| `durationMs` | `0` | Scan time, in milliseconds. `0` scans until stopped. As for advertising, a value above `BLE_HS_FOREVER` runs without a limit |
| `filterDuplicates` | `true` | Report each device once, not once per advertisement |

### ScanResult

```cpp
struct ScanResult {
    Address address;
    int8 rssi = 0;
    const uint8 *data = nullptr;
    uint8 dataSize = 0;
    bool connectable = false;
    bool scanResponse = false;
};
```

| Field | Description |
|-------|-------------|
| `address` | Address of the advertising device |
| `rssi` | Signal strength in dBm |
| `data` | Advertising data. Valid only during the callback. Copy it to keep it |
| `dataSize` | Length of `data` |
| `connectable` | `true` for connectable advertising |
| `scanResponse` | `true` when the report is a scan response |

### FindAdvertisingField

```cpp
static bool FindAdvertisingField(const uint8 *data, uint8 dataSize, uint8 type, const uint8 *&field, uint8 &fieldSize);
```

Walks the length, type and value structures of advertising data and returns the first field of `type`. `field` points into `data`, and `fieldSize` is the length of the value without the type byte. It returns `false` when the field is not there, at the zero-length padding, or when a structure runs past `dataSize`. The function is portable, so it works on every port.

```cpp
static bool AdvertisesService(const uint8 *data, uint8 dataSize, const Uuid& service);
```

`true` when the data lists the service, as a 16-bit or a 128-bit UUID, in a complete or an incomplete list. A UUID goes over the air with its least significant byte first, so do not compare the field's bytes with `Uuid::bytes`: use this function, for example in the scan callback: `if (BleAdapter::AdvertisesService(result.data, result.dataSize, "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"))`.

| Constant | Value | Field |
|----------|-------|-------|
| `fieldIncompleteUuids16`, `fieldCompleteUuids16` | `0x02`, `0x03` | List of 16-bit service UUIDs |
| `fieldIncompleteUuids128`, `fieldCompleteUuids128` | `0x06`, `0x07` | List of 128-bit service UUIDs |
| `fieldShortName` | `0x08` | Shortened local name |
| `fieldCompleteName` | `0x09` | Complete local name |
| `fieldManufacturerData` | `0xFF` | Manufacturer-specific data |

## Events

`onEvent` receives an `Event` and a connection handle. `invalidConnection` (`0xFFFF`) is passed when no connection is involved.

| Event | Raised when (ESP32 port) |
|-------|--------------------------|
| `Connected` | A connection was established |
| `Disconnected` | A connection ended |
| `AdvertisingStopped` | NimBLE reports that advertising ended. Connection is `invalidConnection` |
| `ScanStopped` | The scan completed. Connection is `invalidConnection` |
| `MtuChanged` | The ATT MTU of a connection changed |
| `SecurityChanged` | A pairing or an encryption has succeeded. `GetSecurity()` gives the level of the link |
| `PairingFailed` | A pairing or an encryption has failed. The link stays as it was |
| `ConnectFailed` | A `Connect()` attempt ended without a connection: the timeout ran out, the stack refused it, or the peer did not answer the first packets. The last one happens now and then on any radio link, so an application tries again. Connection is `invalidConnection` |
| `ConnectCancelled` | A `Connect()` attempt was ended by `CancelConnect()`. Connection is `invalidConnection` |

A connection the central opens raises `Connected` with its handle, the same as a connection a peer opens. A central connection that ends raises `Disconnected`.

The adapter does not restart advertising after a disconnect. The application calls `StartAdvertising()` again when it wants the device to be visible.

### Listeners

`onEvent` is one callback, set by the application. `AddEventListener()` links further listeners into the adapter: the application owns each `EventListener` node, and the adapter links it, without allocating. Every event runs `onEvent` first, then each linked listener in the order it was added.

| Method | Return | Description | Statuses |
|--------|--------|-------------|----------|
| `AddEventListener(EventListener& listener)` | `ResultStatus` | Link the listener at the end of the list. Adding one already linked does nothing. A removal of it that is still pending is cancelled | `ok` |
| `RemoveEventListener(EventListener& listener)` | `ResultStatus` | Unlink the listener | `ok`, `notExist` when it is not linked |

Rules during dispatch: a listener removed from a callback during an event is not called for that event, and its node stays linked, so `IsLinked()` reports `true`, until that event ends. A listener added during an event joins the end of the list; the event already running has passed the end, so the new listener is first called for the next event. Listener changes are safe from any task, and they are guarded by a critical section.

## API

| Method | Return | Description | Statuses |
|--------|--------|-------------|----------|
| `AddService(Service& service)` | `ResultStatus` | Append the service to the GATT table. Adding one already registered does nothing | `ok`, `busy` after start |
| `SetParameters(Parameters val)` | `ResultStatus` | Store the parameters, build the GATT table and start the radio | See [Return Values](#return-values) |
| `GetParameters()` | `const Parameters&` | Current parameters | None |
| `IsStarted()` | `bool` | `true` after the radio has started | None |
| `Stop()` | `ResultStatus` | Turn the radio off | `notSupported` on ESP32 |
| `StartAdvertising(const AdvertisingConfig& config)` | `ResultStatus` | Start advertising | `noInit`, `invalidParameter`, `outOfRange`, `busy`, `error`, `outOfMemory` |
| `StopAdvertising()` | `ResultStatus` | Stop advertising. `ok` when not advertising | `noInit`, `error`, and the NimBLE mapping |
| `Notify(Characteristic& characteristic)` | `ResultStatus` | Send the current value to every subscribed peer, as a notification or an indication according to the peer's subscription | `ok`, `noInit`, `notExist`, and the ESP32 statuses in [Return Values](#return-values) |
| `Disconnect(ConnectionHandle connection)` | `ResultStatus` | Terminate a connection | `noInit`, `noConnection`, `invalidParameter`, `error` |
| `GetRssi(ConnectionHandle connection)` | `Result<int8>` | Signal strength of a connection, in dBm | `noInit`, `noConnection`, `invalidParameter`, `error` |
| `GetMtu(ConnectionHandle connection)` | `Result<uint16>` | ATT MTU of a connection | `noInit`, `noConnection` |
| `GetAddress()` | `Result<Address>` | The device's own identity address | `noInit`, `error` |
| `GetPeerAddress(ConnectionHandle connection)` | `Result<Address>` | The identity address of the peer of a connection | `noInit`, `error`, and the NimBLE mapping |
| `GetSecurity(ConnectionHandle connection)` | `Result<Security>` | How well the link is protected now: `Open`, `Encrypted` or `Authenticated` | `noInit`, `noConnection`, and `notSupported` on a port that cannot tell |
| `StartScan(const ScanConfig& config, onResult)` | `ResultStatus` | Start a scan. `onResult` runs for every advertising report until the scan stops | `noInit`, `invalidParameter`, `busy`, `error` |
| `StopScan()` | `ResultStatus` | Stop the scan. `ok` when no scan is running | `noInit`, `error`, and the NimBLE mapping |
| `SetTxPower(int8 dBm)` | `ResultStatus` | Set the default transmit power, see [Value Ranges](#value-ranges) | `noInit`, `outOfRange`, `error` |
| `Process()` | `void` | Poll a radio that has no task of its own. Empty on ESP32 | None |

### Central and GATT Client

These methods are virtual with a `notSupported` default. The ESP32 port implements all of them.

| Method | Return | Description | Statuses |
|--------|--------|-------------|----------|
| `Connect(const Address& peer, const ConnectConfig& config)` | `ResultStatus` | Start a connection attempt and return at once. `config.timeoutMs` (default `10000`, at most `maxConnectTimeoutMs` `60000`) bounds the attempt. Ends with `Connected`, `ConnectFailed` or `ConnectCancelled` | `ok`, `busy` while an attempt runs, `invalidParameter` for a timeout of `0` or above the maximum, `error` |
| `CancelConnect()` | `ResultStatus` | End the running attempt. `ok` when none runs | `ok`, `error` |
| `DiscoverServices(ConnectionHandle, std::span<RemoteService>, CountCallback)` | `ResultStatus` | Store the services of the peer in the span. The callback gets the count | `ok`, `busy`, `bufferOverflow` when the span is too small (it holds what fits), `timeout`, `noConnection` |
| `DiscoverService(ConnectionHandle, const Uuid&, std::span<RemoteService>, CountCallback)` | `ResultStatus` | As `DiscoverServices()`, for the services with the UUID | As `DiscoverServices()` |
| `DiscoverCharacteristics(ConnectionHandle, const RemoteService&, std::span<RemoteCharacteristic>, CountCallback)` | `ResultStatus` | Store the characteristics of a service. Each one's `endHandle` is set | As `DiscoverServices()` |
| `DiscoverDescriptors(ConnectionHandle, RemoteCharacteristic&, std::span<RemoteDescriptor>, CountCallback)` | `ResultStatus` | Store the descriptors after the value handle, and set `clientConfigurationHandle` when the 0x2902 descriptor is found | As `DiscoverServices()`, and `notExist` at once when the characteristic has no handles after its value |
| `ReadCharacteristic(ConnectionHandle, const RemoteCharacteristic&, std::span<uint8>, CountCallback)` | `ResultStatus` | Copy the value into the buffer. The callback gets the bytes copied | `ok`, `busy`, `bufferOverflow` when the value does not fit (the buffer holds the start), `notSupported` without the read property, and the statuses above |
| `WriteCharacteristic(ConnectionHandle, const RemoteCharacteristic&, std::span<const uint8>, CompletionCallback)` | `ResultStatus` | Write with a response. The callback gets the peer's answer | `ok`, `busy`, `notSupported` without the write property, and the statuses above |
| `WriteCharacteristicWithoutResponse(ConnectionHandle, const RemoteCharacteristic&, std::span<const uint8>)` | `ResultStatus` | Queue a write without a response. Has no callback and takes no operation slot | `ok`, `notSupported` without the write-without-response property, and the NimBLE mapping in [Status Mapping](#status-mapping) |
| `Subscribe(ConnectionHandle, RemoteCharacteristic&, bool indicate, CompletionCallback)` | `ResultStatus` | Write the Client Characteristic Configuration: notifications, or indications when `indicate` is set. Notifications for the characteristic reach its `onNotify` | `ok`, `busy`, `notExist` when discovery found no configuration, `notSupported` without the property |
| `Unsubscribe(ConnectionHandle, RemoteCharacteristic&, CompletionCallback)` | `ResultStatus` | Clear the configuration, and stop the notifications when the write completes | `ok`, `busy`, `notExist` when discovery found no configuration |

The `Remote*` types hold only what discovery found. `RemoteCharacteristic` has no value storage: a read copies into the caller's buffer, and a notification is valid only during its `onNotify` call.

`Process()` is always safe to call. The ESP32 port runs NimBLE on its own task, so `Process()` does nothing there.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onEvent` | `Callback::Function<void(Event event, ConnectionHandle connection)>` | Event, see [Events](#events) |
| `onPasskeyDisplay` | `Callback::Function<void(ConnectionHandle connection, uint32 passkey)>` | A passkey the device must show to the peer during pairing |
| `Characteristic::onRead`, `onWrite`, `onSubscribe` | See [Characteristic](#characteristic) | Access and subscription events of one characteristic |
| `StartScan()` `onResult` | `Callback::Function<void(const ScanResult& result)>` | One advertising report |

Context rules: the callbacks run in the context of the BLE host task, not the caller's. Do not block in them. The value of a characteristic is not locked, so the application must not call `SetValue()` or `Set()` while a remote write to the same characteristic can be in progress, unless it synchronises the two itself.

## Helpers

The helpers over this contract are in `Common/Protocols/Ble/`: a typed characteristic, the user description and presentation format descriptors, an advertising data builder, iBeacon and Eddystone frames, the Device Information and Battery services, and a byte stream on the UART service. They are headers, so an application pays only for the ones it includes. See [BLE helpers](../../Common/Protocols/Ble/README).

## ESP32 Port

`ABle` is `BleAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/BleAdapterESP.h`), built on the NimBLE host over the ESP32 Bluetooth controller. The radio is one, so the application holds one instance. Enabled by `#define VHAL_ESP32_BLE`.

Header: `#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>`

The port is checked by compile only, with the call list in the harness check `CheckBle.cpp`. The behaviour on this page comes from the source. It has not been run on hardware.

### Constructor

```cpp
BleAdapterESP();
```

The copy constructor and copy assignment are deleted. The destructor calls `Deinitialization()` for an initialized adapter, then clears the instance that the NimBLE callbacks use.

### SetParameters

`SetParameters()` stores the parameters, then runs the port initialization:

1. `beforePeripheryInitialization` runs, if set. A non-`ok` result is returned and nothing else is done.
2. If the radio is already started, `busy` is returned.
3. The GATT table is built from the registered services. This only touches memory, so a table that is too large is refused before the radio is initialized.
4. `nvs_flash_init()` and `nimble_port_init()` run. The NVS result is not checked.
5. The host is configured: reset and sync callbacks, IO capability, bonding, MITM protection and Secure Connections. The bond store is installed with `ble_store_config_init()`, so pairing is accepted. With `bonding`, the encryption and identity keys are distributed in both directions.
6. The GATT services are registered. The device name is set, unless it is `nullptr`, and then the appearance is set.
7. The NimBLE host task starts. The call waits up to 5000 ms for the host to sync with the controller, and returns `timeout` if it does not.
8. The own address type is chosen with `ble_hs_id_infer_auto()`. Advertising, scanning and `GetAddress()` use it.
9. The radio is marked as started, and `afterPeripheryInitialization` runs, if set.

A step that fails after `nimble_port_init()` releases the stack again, with the same release as `Deinitialization()`. The call returns the error of the failed step, and no deinitialization hook runs. A retry then starts clean. See [Deinitialization](#deinitialization).

### Deinitialization

`Deinitialization()` turns the radio off. It is the way to stop the stack, because `Stop()` is not supported:

1. `beforePeripheryDeinitialization` runs, if set. A non-`ok` result is returned and nothing else is done.
2. If the radio was started, `nimble_port_stop()` stops the NimBLE host. A failure returns its error, and nothing else changes.
3. The adapter waits for the host task to leave `nimble_port_run()`, for up to 1000 ms. The task sets a flag as it leaves. A task that does not leave in time makes the call return `timeout`, and nothing is deinitialized.
4. `nimble_port_deinit()` deinitializes the NimBLE host and the controller. A failure returns `error`.
5. The subscriptions, the scan callback and the host sync flag are cleared. The state becomes `deinitialized`, and `afterPeripheryDeinitialization` runs.

After a successful call, every operation that returns a status returns `noInit` until the next successful `SetParameters()`, except `AddService()`. It only changes the table in memory, so it works after `Deinitialization()` and returns `busy` only while the radio is started. A service added then is served by the next start. `Stop()` keeps returning `notSupported`.

The stop and the wait come before the deinitialization, because `nimble_port_stop()` waits for the host task to service the stop event, and the controller must not go down under a host task that is still running. The ESP-IDF memory-release example calls `nimble_port_deinit()` right after `nimble_port_stop()` without waiting for the task. This port adds the wait.

The adapter releases the stack when a start fails after `nimble_port_init()`. If the host task was created, it is stopped and waited for first. If the failure came before the task existed, only `nimble_port_deinit()` runs.

Classic Bluetooth memory: on the original ESP32, `nimble_port_init()` releases the classic-Bluetooth controller memory on every call, and ignores the result. ESP-IDF documents that this release cannot be reversed. The memory therefore stays released for good from the first start, and no later restart gets it back.

Restart: a `SetParameters()` after `Deinitialization()` follows the same ESP-IDF sequence as the first start. It is not yet checked on hardware (#121).

### ESP-IDF Components

Add these to `REQUIRES` in the component `CMakeLists.txt`:

```cmake
REQUIRES bt nvs_flash
```

`bt` provides the NimBLE host and the controller API (`esp_bt.h`). `nvs_flash` is needed because the port calls `nvs_flash_init()`.

### sdkconfig Options

| Option | Value | Checked by |
|--------|-------|------------|
| `CONFIG_BT_ENABLED` | `y` | Named in the `#error` message. Not tested by a condition |
| `CONFIG_BT_NIMBLE_ENABLED` | `y` | `#error` in `Platform.h` when it is off |
| `CONFIG_BT_NIMBLE_GAP_SERVICE` | `y` | `#error` in `Platform.h` when it is off |

The compile-only check's `sdkconfig.defaults` also sets the controller to BLE only (`CONFIG_BTDM_CTRL_MODE_BLE_ONLY=y`, `CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY=n`, `CONFIG_BTDM_CTRL_MODE_BTDM=n`), and turns Bluedroid off (`CONFIG_BT_BLUEDROID_ENABLED=n`). Its comments say that the NimBLE host and Wi-Fi do not fit a 1.5 MB app partition, so it uses 8 MB flash and size optimisation. They also say that Wi-Fi and BLE in one image overflow IRAM by about 18 KB.

### Limits

| Limit | Value | Enforced by |
|-------|-------|-------------|
| `maxServices` | `8` | `SetParameters()`, `outOfRange` |
| `maxCharacteristics` | `32`, all services together | `SetParameters()`, `outOfRange` |
| `maxDescriptors` | `32`, all characteristics together | `SetParameters()`, `outOfRange` |
| `maxAdvertisedUuids` | `8` | `StartAdvertising()`, `outOfRange` |
| Raw advertising data | `31` bytes each for `advertisingData` and `scanResponseData` | `StartAdvertising()`, `invalidParameter` |
| Advertising interval | `minIntervalMs` `20` to `maxIntervalMs` `10240`, and `intervalMinMs` not above `intervalMaxMs` | `StartAdvertising()`, `invalidParameter` |
| Scan interval | Not above `10240` ms | `StartScan()`, `invalidParameter` |
| Scan window | Not `0`, and not above the interval | `StartScan()`, `invalidParameter` |
| Device name in advertising | Not above 255 bytes | `StartAdvertising()`, `invalidParameter` |
| Host sync | 5000 ms | `SetParameters()`, `timeout` |
| Host task exit after stop | 1000 ms | `Deinitialization()`, `timeout` |
| Subscriptions | `maxSubscriptions` `16`, one per connection and value handle | Not reported: a subscription beyond the table is not reached by `Notify()`, see [Behaviour](#behaviour) |
| Notification value | `512` bytes, `BLE_ATT_ATTR_MAX_LEN` | `Notify()`, `outOfRange` |

The static limits are `BleAdapterESP::maxServices`, `maxCharacteristics`, `maxDescriptors`, `maxAdvertisedUuids`, `maxSubscriptions`, `minIntervalMs` and `maxIntervalMs`. The legacy size of the raw data is `BleAdapter::maxLegacyDataSize`, `31`.

### Value Ranges

| Value | Range | Checked by |
|-------|-------|------------|
| `SetTxPower()` | Not below `-12` dBm | `outOfRange` |

The controller takes eight levels: `-12`, `-9`, `-6`, `-3`, `0`, `3`, `6` and `9` dBm. `SetTxPower()` selects the highest level that is not above the request. A request above `+9` dBm selects `+9` dBm, and the power is never raised above the request. The level applies to the default power type.

### Status Mapping

Some calls return the NimBLE result through this mapping:

| NimBLE error | `ResultStatus` |
|--------------|----------------|
| None | `ok` |
| `BLE_HS_EALREADY`, `BLE_HS_EBUSY` | `busy` |
| `BLE_HS_ENOTCONN` | `noConnection` |
| `BLE_HS_EINVAL`, `BLE_HS_EMSGSIZE` | `invalidParameter` |
| `BLE_HS_ENOMEM` | `outOfMemory` |
| Any other | `error` |

### Return Values

| Method | Status | When |
|--------|--------|------|
| `SetParameters()` | Hook status | `beforePeripheryInitialization` returns a non-`ok` status |
| | `busy` | The radio is already started |
| | `outOfRange` | More than 8 services, more than 32 characteristics, or more than 32 descriptors |
| | `invalidParameter` | A UUID is neither 2 nor 16 bytes, or NimBLE rejects a call through the mapping. A table with a `0x2902` descriptor, a constant characteristic or descriptor with a write property or permission, is refused before the radio starts |
| | `timeout` | The host did not sync within 5000 ms |
| | `error` | `nimble_port_init()` failed, or NimBLE returned an unmapped error |
| `AddService()` | `busy` | The radio is started. UUIDs are not checked here, but in `SetParameters()` |
| `StartAdvertising()` | `noInit` | The radio is not started |
| | `invalidParameter` | Interval outside 20 to 10240 ms, or minimum above maximum. A UUID is neither 2 nor 16 bytes. `serviceUuids` is `nullptr` with a count above `0`. `manufacturerData` is `nullptr` with a size above `0`. The device name is longer than 255 bytes and is advertised. `advertisingData` or `scanResponseData` is longer than 31 bytes, checked before the controller is changed |
| | `outOfRange` | `serviceUuidCount` is above 8 |
| | `busy` | NimBLE returns `EALREADY` or `EBUSY` |
| `StopAdvertising()` | `noInit` | The radio is not started |
| | `ok` | Not advertising |
| `Notify()` | `noInit` | The radio is not started |
| | `notExist` | The characteristic has no value handle yet, because it is not in the table |
| | `outOfRange` | The stored value is longer than 512 bytes |
| | `outOfMemory` | No mbuf for a PDU, or the stack returns `BLE_HS_ENOMEM` |
| | `busy` | The stack returns `EALREADY` or `EBUSY`. For an indication, the peer has one not yet confirmed |
| | `invalidParameter` | The stack returns `EINVAL` or `EMSGSIZE`, for example a value that does not fit the MTU |
| | `noConnection` | The stack returns `ENOTCONN` |
| | `error` | Any other NimBLE error |
| | `ok` | No peer is subscribed, or the PDU of every subscribed peer was accepted by the stack |

Every subscribed peer is tried, even after a failure. The status returned is the first failure, so one failing peer does not stop the others.
| `Disconnect()` | `noInit` | The radio is not started |
| `GetMtu()` | `noInit` | The radio is not started |
| | `noConnection` | No MTU for the connection handle |
| `StartScan()` | `noInit` | The radio is not started |
| | `invalidParameter` | `onResult` is `nullptr`, interval or window is `0`, window is above interval, or interval is above 10240 ms |
| | `busy` | A scan is already running |
| `StopScan()` | `noInit` | The radio is not started |
| | `ok` | No scan is running |
| `SetTxPower()` | `noInit` | The radio is not started |
| | `outOfRange` | Below `-12` dBm |
| | `error` | `esp_ble_tx_power_set()` failed |
| `Stop()` | `notSupported` | Always |
| `Process()` | None | Does nothing |
| `Deinitialization()` | Hook status | `beforePeripheryDeinitialization` returns a non-`ok` status |
| | `timeout` | The host task did not leave `nimble_port_run()` within 1000 ms. Nothing is deinitialized |
| | `error` | `nimble_port_stop()` or `nimble_port_deinit()` failed |
| | `ok` | The radio is off, or it was never started |

### Behaviour

- `Stop()` is not supported. `Deinitialization()` stops the radio, see [Deinitialization](#deinitialization). The restart path follows the ESP-IDF sequence and is not yet checked on hardware (#121).
- After a failed start, the stack is released, and `SetParameters()` can be called again.
- The NimBLE tables point at the application's `Service`, `Characteristic` and `Descriptor` objects. They are built once, before the host starts, so those objects must outlive the radio.
- Descriptors are served by the same access callback as characteristic values. The stack checks the `read` and `write` permissions of a descriptor, and the security levels apply as for a characteristic.
- A constant value is read from flash on every read. It has no storage, so a remote write cannot reach it: the port refuses the write properties when it builds the table.
- Raw advertising data is sent as given. An empty `scanResponseData` clears the scan response, so no response goes out.
- All callbacks run in the NimBLE host task. `onEvent`, `onPasskeyDisplay`, the characteristic callbacks and the scan callback are called from there.
- `SetParameters()` on a started radio returns `busy` and changes nothing: `GetParameters()` keeps reporting the parameters the radio uses, and `beforePeripheryInitialization` does not run.
- A device name that does not fit the advertisement is sent in the scan response. The advertisement carries the flags for general discovery, with BR/EDR not supported.
- A write longer than the characteristic's capacity is refused with an ATT error. The stored value is not changed. A shorter or equal write is stored straight into the buffer.
- `Notify()` queues the current bytes immediately: one PDU per subscribed connection. Each PDU holds a copy of the value taken at the call, so a later `SetValue()` does not change it. Consecutive calls each send their own PDU, and none replaces another.
- A subscription is served as a notification when the peer subscribed to notifications, and as an indication when it subscribed only to indications. A peer subscribed to both gets a notification.
- Subscriptions come from the stack's subscribe events. A subscription is removed when the peer clears its flags, and when the connection ends.
- The subscription table holds `maxSubscriptions` (16) entries. A subscription that does not fit is counted in a private counter, and `Notify()` does not reach that peer. The other peers are unaffected, and no status reports it.
- The value is copied once per call, before any PDU is built, so every peer gets the same bytes. The copy takes 512 bytes of stack in the calling task. The port does not lock `SetValue()`, so a `SetValue()` from another task during the copy can still leave a mix of old and new bytes. Within one task that cannot happen.
- The stack allows one indication in flight per connection. A `Notify()` to an indicating peer while its earlier indication is not yet confirmed returns `busy` for that peer, and the PDU is not queued. Use notifications for bursts of data.
- `Disconnect()` terminates the connection with the reason "remote user terminated connection".
- `GetPeerAddress()` returns the peer's identity address, not its over-the-air address.
- Passkey: only the display action is handled. The port generates a random number below 1000000, injects it into the pairing, and reports it through `onPasskeyDisplay`. Numeric comparison, keyboard entry and out-of-band data are not handled, so a pairing that needs them waits until the stack times out.
- A peer that pairs again replaces its old bond. This is the NimBLE example policy. It gives up the protection of the old bond, so that a peer which lost its keys can reconnect.
- Only one scan runs at a time. `StartScan()` returns `busy` while one runs. The scan callback is cleared when the scan completes.
- NVS is initialized to speed up radio calibration at boot. It is never erased.
- Bonds: the port installs NimBLE's bond store (`ble_store_config_init()`), so pairing works. The bonds live in RAM and are lost at reset, unless the application's sdkconfig sets `CONFIG_BT_NIMBLE_NVS_PERSIST=y`. Then NimBLE keeps the bonds in NVS, and restores them when the store is installed at start. The port does not set this option.

### Limitations

- The central role connects to one peer at a time: a second `Connect()` returns `busy` until the attempt ends.
- The GATT client runs one operation per connection. A second operation on the same connection returns `busy` until the first completes. `WriteCharacteristicWithoutResponse()` takes no slot, and it has no callback.
- Discovery stores what fits in the span and completes with `bufferOverflow`. Pass a span as large as the peer's table to avoid it.
- `Deinitialization()` drops an operation that is in flight without calling its callback.
- `DiscoverDescriptors()` completes at once with `notExist` for a characteristic whose value is its last handle, so no callback runs for that call.
- `Stop()` is not supported. Use `Deinitialization()` to stop the radio. The GATT table cannot be changed while the radio runs.
- Only the passkey display pairing action is handled.
- The adapter does not restart advertising after a disconnect.
- Only one scan at a time.
- Indications are one in flight per connection. A burst of `Notify()` to an indicating peer returns `busy` for every PDU after the first, until the peer confirms. Notifications have no such limit.
- The limits in [Limits](#limits) are fixed.

## Zephyr Port

`ABle` is `BleAdapterZephyr` (`Periphery/Adapter/Port/Zephyr/BleAdapterZephyr.h`), built on the Zephyr Bluetooth host with Zephyr's open controller. The radio is one, so the application holds one instance. Enabled by `CONFIG_VHAL_BLE=y` in the application's `prj.conf`, with the VHAL Zephyr module.

Header: `#include <Adapter/Port/Zephyr/BleAdapterZephyr.h>`, which `Adapter/Port/Zephyr/Adapter.h` includes under `CONFIG_VHAL_BLE`.

The roles are Zephyr's own options, set by the application:

| Option | Role | Without it |
|--------|------|------------|
| `CONFIG_BT_PERIPHERAL` | Advertising, GATT table, `Notify()` | `AddService()` keeps the service, which is never registered with the host. `StartAdvertising()`, `StopAdvertising()` and `Notify()` return `notSupported` |
| `CONFIG_BT_OBSERVER` | `StartScan()`, `StopScan()` | Both return `notSupported` |
| `CONFIG_BT_CONN` | Connections, `Disconnect()`, `GetMtu()`, `GetPeerAddress()`, `GetSecurity()`, `Connected` and `Disconnected` events | Selected by `CONFIG_BT_PERIPHERAL` and `CONFIG_BT_CENTRAL`. Without it the methods return `notSupported` |
| `CONFIG_BT_SMP` | Pairing, `Encrypted` and `Authenticated` characteristics, `SecurityChanged`, `PairingFailed` | See [Security](#security-zephyr) |
| `CONFIG_BT_CENTRAL` | `Connect()`, `CancelConnect()`. It selects `CONFIG_BT_OBSERVER` | Both return `notSupported` |
| `CONFIG_BT_GATT_CLIENT` | Discovery, reads, writes and subscriptions of a peer's table, see [Central and GATT Client](#zephyr-port-central-and-gatt-client) | The operations return `notSupported` |

An observer-only build has no GATT server and no connections, so its image is smaller.

### Zephyr Constructor and Parameters

```text
BleAdapterZephyr();    // default: the adapter is not started
```

The copy constructor and copy assignment are deleted. The destructor calls `Deinitialization()` for an initialized adapter, then clears the instance that the host callbacks use.

The callback structures of the host (connection, GATT, authentication) are static and registered once for the program. The host keeps them after an adapter is destroyed, and the GATT one has no unregister call. The static instance decides whether a callback does anything, so one adapter can be destroyed and another one made. A second adapter gets `busy` from `SetParameters()` while the first is started. Each start clears the authentication callbacks of the last start before it sets its own.

`SetParameters()` checks the parameters, then starts the radio:

1. If the radio is already started, `busy` is returned and nothing changes. `GetParameters()` keeps reporting the parameters the radio uses.
2. `beforePeripheryInitialization` runs, if set. A non-`ok` result is returned and nothing else is done. If another adapter owns the host, `busy` is returned.
3. The security parameters are checked against this build, see [Security](#security-zephyr). `notSupported` or `invalidParameter` is returned before the radio is touched.
4. The GATT table is built from the registered services, with memory only. A table that is too large returns `outOfRange`, a UUID of another size or an invalid combination returns `invalidParameter`. With `CONFIG_BT_PERIPHERAL` the table is then registered with the host, before the host starts, since the host refuses a service after the start and before the settings are loaded (`gatt.c`, `bt_gatt_service_register`).
5. The host's connection and GATT callbacks are registered once.
6. `bt_enable(NULL)` starts the host and the controller and waits for them. The call runs in a thread. A failure returns its mapped status and takes the table out again.
7. With `CONFIG_BT_SETTINGS`, `settings_load()` runs. The application chooses the storage backend (ZMS or NVS).
8. The device name (`bt_set_name()`) and the appearance (`bt_set_appearance()`) are set.
9. With `CONFIG_BT_SMP`, the pairing parameters are applied and bonding is set (`bt_set_bondable()`).
10. The radio is marked as started, and `afterPeripheryInitialization` runs, if set.

A failing step after step 6 turns the host off and takes the table out again, and returns the status of the failed step. `SetParameters()` can then be called again, and `GetParameters()` reports the parameters from before the failed call.

### Stop and Deinitialization

`Stop()` turns the radio off and leaves the adapter ready for another `SetParameters()`:

1. A call from a duration handler (see [Durations](#durations-zephyr)) returns `busy`: the handler is the thread that `Stop()` would wait for. Stop from an event of that handler is such a call.
2. When the radio is not started, `ok` is returned. While another `Stop()` runs, `busy` is returned.
3. The advertising and scan durations are cancelled, and a handler that is running is waited for.
4. `bt_disable()` turns the controller off and ends every connection. The host supports `bt_disable()` from its own callbacks (`hci_core.c`, `bt_disable()`).
5. The services are taken out of the host, and the auth callbacks are removed (`CONFIG_BT_SMP`).
6. A connect attempt that runs ends with `ConnectCancelled`. The operations of the GATT client that run complete with `noConnection`.
7. The events that still wait are raised in their order, with a `Disconnected` for each connection that ended here. No callback of the adapter runs after `Stop()` returns.

From another thread, `Stop()` waits for the callback that runs. From a callback, `Stop()` raises the remaining events itself, so `onEvent` is entered again inside that callback. The callbacks that `Stop()` raises find the adapter stopped: a call from them, such as `StartAdvertising()` in `Disconnected`, returns `noInit`. Do not destroy the adapter in one of its own callbacks.

After a stop, `SetParameters()` starts the same adapter again. This is tested on the simulated radio, with stops from the main thread, from an event and from the completion of a read.

`Stop()` returns `error` or the mapped host status when `bt_disable()` fails. The radio then stays started, and the call can be repeated.

`Deinitialization()` runs `beforePeripheryDeinitialization`, then `Stop()`, sets the state to deinitialized and runs `afterPeripheryDeinitialization`. After a successful call every operation returns `noInit` until the next successful `SetParameters()`, except `AddService()`. `Stop()` and `Deinitialization()` on a radio that is not started return `ok`.

### Kconfig Options

`CONFIG_VHAL_BLE` is selected by the application. It selects `BT`, `BT_DEVICE_NAME_DYNAMIC` and `BT_DEVICE_APPEARANCE_DYNAMIC`, selects `BT_GATT_DYNAMIC_DB` with `BT_CONN`, and implies `BT_CTLR_CONN_RSSI` and `BT_CTLR_TX_PWR_DYNAMIC_CONTROL`.

| Option | Default | Range | Limit it sets |
|--------|---------|-------|---------------|
| `CONFIG_VHAL_BLE_SERVICES` | `4` | 1 to 255 | Services in the table |
| `CONFIG_VHAL_BLE_CHARACTERISTICS` | `12` | 1 to 255 | Characteristics of all services together |
| `CONFIG_VHAL_BLE_DESCRIPTORS` | `8` | 1 to 255 | Descriptors of all characteristics together. The Client Characteristic Configuration is not counted: the adapter adds one for each characteristic with notify or indicate |
| `CONFIG_VHAL_BLE_REMOTE_SUBSCRIPTIONS` | `4` | 1 to 255, with `CONFIG_BT_GATT_CLIENT` | Remote characteristics the GATT client subscribes to at once |

The arrays of the adapter have exactly these sizes, so the RAM grows only with what the application asks for. A table that does not fit is refused by `SetParameters()` before the radio starts.

The host options that bound the adapter's own limits are set by the application: `CONFIG_BT_MAX_CONN` (the connection table), and `CONFIG_BT_ATT_TX_COUNT` (the ATT buffer pool that the notification count reserves from).

### Limits (Zephyr)

| Limit | Value | Enforced by |
|-------|-------|-------------|
| Services, characteristics, descriptors | The Kconfig sizes above | `SetParameters()`, `outOfRange` |
| Advertising data and scan response | `maxLegacyDataSize`, `31` bytes each | `StartAdvertising()`, `invalidParameter` |
| Service UUIDs in the advertisement | `maxAdvertisedUuids`, `8` | `StartAdvertising()`, `outOfRange` |
| Advertising interval | `minIntervalMs` `20` to `maxIntervalMs` `10240`, minimum not above maximum | `StartAdvertising()`, `invalidParameter` |
| Scan interval | Not above `10240` ms, window not `0` and not above the interval | `StartScan()`, `invalidParameter` |
| Notification or indication value | Above `512` bytes (`BT_ATT_MAX_ATTRIBUTE_LEN`): `outOfRange`. Above `CONFIG_BT_L2CAP_TX_MTU` minus 3 (the largest ATT MTU of this build, minus the header): `invalidParameter`, nothing copied. For a peer whose MTU is smaller, `invalidParameter` for that peer only | `Notify()`, `outOfRange` or `invalidParameter` |
| Notifications and indications in flight | Together with the other buffers of the ATT pool, `CONFIG_BT_ATT_TX_COUNT` minus one | `Notify()`, `outOfMemory` |

### Status Mapping (Zephyr)

`BleConversions::MapError()` maps the negative errno of a host call:

| Host error | `ResultStatus` |
|------------|----------------|
| `0` | `ok` |
| `-EALREADY`, `-EBUSY`, `-EAGAIN` | `busy` |
| `-ENOTCONN` | `noConnection` |
| `-EINVAL`, `-EMSGSIZE` | `invalidParameter` |
| `-ENOMEM`, `-ENOBUFS` | `outOfMemory` |
| `-ENOTSUP`, `-ENOSYS` | `notSupported` |
| `-ENOENT` | `notExist` |
| Any other | `error` |

### Callback Contexts (Zephyr)

| Callback | Runs in | Notes |
|----------|---------|-------|
| `onEvent`: `Connected`, `MtuChanged`, `SecurityChanged`, `PairingFailed`, `ConnectFailed`, `ConnectCancelled` | The Bluetooth receive work queue (`bt_workq`, `hci_core.c`) | An event that comes while another callback runs waits in the queue, and the thread of that callback raises it, see [Event Order](#event-order-zephyr) |
| `onEvent`: `Disconnected` | The system work queue | Raised after the host has freed the connection object (`conn.c`, `notify_recycled_conn_slot`), so `StartAdvertising()` works inside it. It can come after the disconnect |
| `onEvent` and completions during `Stop()` | The thread that calls `Stop()`, or the one whose callback runs | See [Stop and Deinitialization](#stop-and-deinitialization) |
| `onEvent`: `AdvertisingStopped`, `ScanStopped` | The system work queue | Raised by the duration handlers |
| `Characteristic::onRead`, `onWrite`, `Descriptor::onRead`, `onWrite` | The Bluetooth receive work queue | Access events of the peer's request |
| `Characteristic::onSubscribe` | The system work queue after a write of the peer. For a restored subscription and for the end of a connection, the thread that raises the events, see [Event Order](#event-order-zephyr) | The host has stored the new flags, so `Notify()` works inside it. A write right after a subscription can be answered before `onSubscribe` runs |
| `Notify()` sent and indication callbacks | The Bluetooth receive work queue | Release the reservation of the buffer |
| `StartScan()` `onResult` | The Bluetooth receive work queue | A report, valid only during the call |
| `onPasskeyDisplay` | The Bluetooth receive work queue | The host's pairing code (`smp.c`) |

Do not block in any of these. Between `Notify()` and the callbacks there is no lock: the application must not call `SetValue()` or `Set()` on a characteristic while a remote write to it can be in progress.

### Event Order (Zephyr)

Events and subscription changes go through one queue of a fixed size, and one thread at a time raises them. So the application gets them in the order in which they happened, and never two at once.

- A connection index has its own share of the queue: `10` entries and one for each characteristic of `CONFIG_VHAL_BLE_CHARACTERISTICS`. One peer cannot push out an event of another one.
- `MtuChanged`, `SecurityChanged` and `PairingFailed` that still wait for the same connection are raised once. A subscription change that still waits takes the newest flags.
- `MtuChanged`, `SecurityChanged` and a change of a subscription are left out when their connection has ended before they were raised. `PairingFailed` is still raised, before the `Disconnected`.
- A bonded peer that comes back has its subscriptions again without writing them. `onSubscribe` runs for each one after `Connected`, or after `SecurityChanged` when the characteristic's `readSecurity` asks for a protected link.
- Before `Disconnected`, `onSubscribe` runs with `false` for both flags for each characteristic that the peer was subscribed to.
- While a callback blocks, a peer can connect and leave again and again. When the share is full, a connection whose `Connected` and `Disconnected` both still wait is taken out whole: the application never hears of it. A connection that this device asked for with `Connect()` is never taken out.

### Durations (Zephyr)

`durationMs` of `AdvertisingConfig` and `ScanConfig` runs a delayable work item of the adapter in the system work queue. At its end the adapter stops the advertising, or the scan, and raises `AdvertisingStopped`, or `ScanStopped`. A connection ends the advertising without an event, and `StopAdvertising()` does too. `StopScan()` also ends the scan without an event. `Stop()` cancels the items and waits for a running one. A call to `Stop()` from one of its handlers returns `busy`.

### Security (Zephyr)

Without `CONFIG_BT_SMP`, a parameter that needs pairing is refused: `bonding`, or a characteristic or a descriptor with a read or write security other than `Open`. `SetParameters()` then returns `notSupported`. A link is always `Open`.

With `CONFIG_BT_SMP`:

| Parameter | Behaviour |
|-----------|-----------|
| `ioCapability` `None` | The stack pairs without a passkey (`NoInputNoOutput`) |
| `ioCapability` `DisplayOnly` | The stack asks the adapter to show a passkey, which is reported through `onPasskeyDisplay`. The I/O capability is the one of the registered auth callbacks (`smp.c`, `get_io_capa`) |
| `ioCapability` `KeyboardOnly`, `DisplayYesNo`, `KeyboardDisplay` | `notSupported`: the contract has no way to enter or confirm a number |
| `bonding` | Passed to `bt_set_bondable()` after `bt_enable()` and before the first pairing. Tested on the simulated radio: after one pairing, five reconnections of a bonded central were encrypted without a new pairing, each with one `SecurityChanged`. With `bonding = false`, each reconnect pairs again. Keys are kept in RAM, so they are lost when the program restarts. Keeping them across a restart needs `CONFIG_BT_SETTINGS` (ZMS or NVS, the application's storage). That restart is not tested yet |
| `mitm` | Accepted only with `CONFIG_BT_SMP_ENFORCE_MITM=y`. The host requests MITM protection per link from the link's required level, so without that option the adapter cannot force it (`smp.c`, the auth requirement). The option is on by default in Zephyr, and with `DisplayOnly` it then asks for the protection in every pairing, also without `mitm`. A bond that was made without a passkey does not satisfy it, and the peer has to pair again. Set `CONFIG_BT_SMP_ENFORCE_MITM=n` when such bonds are wanted. `mitm` with `ioCapability` `None` is refused by `SetParameters()` on every port |
| `secureConnections` | Accepted. Zephyr chooses Secure Connections at build time, so the value does not change the build |

`GetSecurity()` gives the level of a link: level 1 `Open`, level 2 `Encrypted`, levels 3 and 4 `Authenticated` (`bt_security_t`, `conn.h`). `Notify()` checks the link against the characteristic's `readSecurity` before a peer is sent to, with the same mapping. A peer whose link does not reach that level is skipped and counts as not subscribed, so the call does not fail for it. The CCC of a characteristic is written under the characteristic's `readSecurity`, so an encrypted characteristic cannot be subscribed to over an open link. Reading the configuration stays open.

`SecurityChanged` is raised when a pairing or an encryption succeeds. `PairingFailed` is raised when an attempt fails, once for each failed attempt. A failed pairing without keys distributed makes the host call `security_changed` with the error and then `pairing_failed` with the same error (`smp.c`, `smp_pairing_complete`): the second call is skipped by matching its reason to the first one, which is kept per connection. A pairing with keys already distributed calls only `pairing_failed`, and that one is raised. An encryption that fails with no pairing calls `security_changed` only, and it raises `PairingFailed` too. Stop() and the end of a connection clear the record.

Known residual case: an encryption that fails with no pairing leaves its record, and a later pairing in the same connection that distributed its keys and failed with the same error then loses its `PairingFailed`. The host gives no call that marks the end of an attempt.

### Notification Reservation (Zephyr)

The ATT buffers of the host are one pool, `CONFIG_BT_ATT_TX_COUNT` buffers for all connections (`att.c`, `att_pool`). A send from an application thread waits for a buffer without a limit (`att.c`, `bt_att_chan_create_pdu`). So `Notify()` counts each notification and each indication it has queued, and returns `outOfMemory` when one more would leave the host no buffer for its own answers. A notification is released when its sent callback runs. A host that drops a notification at a disconnect does not call its callback, so the count of the connection is set to zero at that disconnect. An indication holds its buffer until its confirmation, or until the send fails, or until the connection ends, whichever comes first. One indication is in flight per connection, and a second one returns `busy`. The writes without response of the GATT client take their buffers from the same pool, and both are counted together.

### Differences to the ESP32 Port

| Topic | ESP32 (`BleAdapterESP`) | Zephyr (`BleAdapterZephyr`) |
|-------|-------------------------|-----------------------------|
| Host | NimBLE | Zephyr Bluetooth host, Zephyr's open controller |
| `Stop()` | `notSupported` | Turns the radio off. See [Stop and Deinitialization](#stop-and-deinitialization) |
| `Deinitialization()` | Stops NimBLE and waits up to 1000 ms | `bt_disable()` |
| Start after `Deinitialization()` | Follows the ESP-IDF sequence, not checked on hardware | `SetParameters()` starts the host again, tested on the simulated radio, not checked on hardware |
| `GetRssi()` | Reads the RSSI of the connection | Reads it from the controller with `BT_HCI_OP_READ_RSSI`. Needs `CONFIG_BT_CTLR_CONN_RSSI`, otherwise `notSupported`. The HCI handle comes from `bt_hci_get_conn_handle()` |
| `SetTxPower()` | Eight levels, `-12` to `+9` dBm | The controller's levels, which it chooses by flooring the request: a request is set to the largest level it does not exceed. A request below the lowest level is `outOfRange`. Needs `CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL`, otherwise `notSupported`. Set for the advertising and every open connection, and kept for the connections that begin later |
| `AdvertisingStopped` on `StopAdvertising()` | Raised | Not raised. The application asked for the stop. Raised only when the duration ends |
| `ScanStopped` on `StopScan()` | Raised | Not raised. The application asked for the stop. Raised only when the duration ends |
| `Disconnected` context | The NimBLE host task, at the disconnect | The system work queue, from `recycled`. It can come after the disconnect. When the host reuses the connection index before it runs, the `Connected` of the new connection and its earlier events wait behind it (tested with a slow `Disconnected` callback in the simulated radio). Residual: a GATT request of the new connection can be answered, and its callback run, before that `Connected` |
| Subscriptions | Kept by the adapter, up to 16 | Kept by the host (its CCC data). No limit in the adapter |
| `onSubscribe` | After the subscription changed | The same, and only when the flags change. After the host has stored them, so `Notify()` works inside it |
| `onRead` of a long read | Runs for each part | Runs at offset 0 only, so a long read gets one value |
| Writes at an offset | Stored when they fit | Refused, except the reassembled long write (offset 0) |
| `Notify()` | Copies the value per peer, one PDU each, never blocks | Copies the value once, one PDU each, never blocks: `outOfMemory` at the buffer limit |
| Indication in flight | One per connection | One per connection, and it holds a buffer until its confirmation |
| Passkey | Random passkey from the adapter | The host's passkey, reported through `onPasskeyDisplay` |
| I/O capabilities | All five | `None` and `DisplayOnly` only |
| `mitm` | Requested | Needs `CONFIG_BT_SMP_ENFORCE_MITM` |
| Bonds | Kept in RAM, or in NVS with `CONFIG_BT_NIMBLE_NVS_PERSIST` | Kept with `CONFIG_BT_SETTINGS` in the application's storage (ZMS or NVS) |
| Security of the link | Not reported | `GetSecurity()`, and `SecurityChanged` and `PairingFailed` |
| Ready check of the host | Blocks up to 5000 ms, `timeout` | `bt_enable(NULL)` blocks until ready, no timeout |
| Table | Built from the NimBLE tables before the start | Registered with the host before the start |

## Zephyr Port: Central and GATT Client

The central role is compiled with `CONFIG_BT_CENTRAL`, and the GATT client with `CONFIG_BT_GATT_CLIENT`. Without an option, its methods return `notSupported`. The methods keep the contract of [Central and GATT Client](#central-and-gatt-client), with these differences from the ESP32 port.

- Connect: the timeout is rounded up to the host's 10 ms units. `ConnectFailed` and `ConnectCancelled` are not told apart by the host: a cancel and a timeout both end the attempt with the same host code, so the port raises `ConnectCancelled` only when `CancelConnect()` was called before the end. A connection that the host reports and that ends before its first exchange comes as `Connected` followed by `Disconnected`.
- Connect and scan: `Connect()` returns `busy` while a scan runs, and `StartScan()` returns `busy` while an attempt runs. Stop the scan before the connect. `CONFIG_BT_SCAN_AND_INITIATE_IN_PARALLEL` allows both at once.
- Connect returns `outOfMemory` while the connection table is full, which includes a connectable advertisement that holds one connection object (`CONFIG_BT_MAX_CONN`), and `invalidParameter` for a peer that is already connected.
- Discovery: the host gives no error code at the end of a discovery. A peer's error and the end of the table look the same, so a discovery that ends while connected completes with `ok` (or `bufferOverflow` when the span was too small), and it completes with `noConnection` when the connection is gone. The ESP32 port reports the peer's errors.
- Reads and writes: an ATT error from the peer maps to `notExist`, `accessError`, `authenticationFailed`, or `error`. A request in flight when the connection ends completes with `noConnection`, once, before the `Disconnected` event. A value longer than one PDU is read whole. The read ends with `bufferOverflow` as soon as the value is longer than the buffer, or than the 512 bytes that the protocol allows, so a peer cannot keep it running. A write longer than MTU minus 3 is sent as a prepared write.
- Write without response: the call returns when the write is queued and does not wait for a buffer. It returns `outOfMemory` when the queued writes and the server's notifications of all connections together reach `CONFIG_BT_ATT_TX_COUNT` minus one, see [Notification Reservation](#notification-reservation-zephyr). Try again after a short time.
- Subscribe and unsubscribe: notifications of a subscription report whether they are indications. Unsubscribe delivers no value from the call on, and it completes through a write of the configuration that the peer always answers, so a refused clear completes with the peer's error. When the host cannot remove the subscription at the call, the call returns the error, and the subscription stays until the connection ends. A subscription is volatile: it ends with its connection, and the next connection subscribes again.
- Contexts: completions and notifications run in the Bluetooth work queue. The sent callback of a write without response runs in the system work queue and is not visible to the application.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static ABle ble;
};

// Bsp.cpp
ABle Bsp::ble;
```

## Usage Example

### Peripheral

A peripheral with one service. The service has a readable and notifying characteristic, and a writable one. The task starts the radio, advertises, and calls `Notify()` once a second. The objects are `static` inside `Execute()`, so they outlive the radio.

```cpp
// PeripheralTask.h
#pragma once
#include <Application.h>


class PeripheralTask : public ThreadStatic<4096> {
public:
    void Execute() override {
        static ABle::Uuid serviceUuid = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";

        // Readable and notifying: the application sets the value, peers subscribe to it.
        static ABle::CharacteristicStatic<1> level(ABle::Uuid(0x2A6F), { .read = true, .notify = true });

        // Writable: a peer writes into it. Read it with command.Get<uint8>().
        static ABle::CharacteristicStatic<1> command(ABle::Uuid(0x2A70), { .write = true });

        static ABle::Service service(serviceUuid);
        service.AddCharacteristic(level);
        service.AddCharacteristic(command);

        if (Bsp::ble.AddService(service) != ResultStatus::ok) {
            return;
        }

        if (Bsp::ble.SetParameters({ .deviceName = "VHAL-Sensor", .appearance = 0x0340 }) != ResultStatus::ok) {
            return;
        }

        if (Bsp::ble.StartAdvertising({
            .serviceUuids = &serviceUuid,
            .serviceUuidCount = 1
        }) != ResultStatus::ok) {
            return;
        }

        uint8 counter = 0;
        while (true) {
            level.Set<uint8>(counter);
            Bsp::ble.Notify(level);
            counter++;
            System::DelayMs(1000);
        }
    }
};
```

Create the task in the application's `Init()`, with the task object as a global, as in the Wi-Fi example: `Rtos::CreateThread(peripheralTask, ThreadPriority::normal, "ble");`. `SetParameters()` can block for up to 5 seconds while the host syncs, so it is called from the task, not from `Init()`.

### Central

Connect to a peer, find its Battery service (`0x180F`), read the level (`0x2A19`), and subscribe to its notifications. The callbacks run in the BLE host task, so each one only records its result and starts the next step.

```cpp
// BatteryClient.h
#pragma once
#include <Application.h>


class BatteryClient {
public:
    static void Start(const ABle::Address& peer);
    static void OnEvent(ABle::Event event, ABle::ConnectionHandle connection);
    static void OnLevel(ABle::ConnectionHandle connection, std::span<const uint8> value, bool indication);

private:
    static inline ABle::ConnectionHandle link = ABle::invalidConnection;
    static inline ABle::RemoteService service;
    static inline ABle::RemoteCharacteristic level;
    static inline uint8 levelBytes[1] = {};
};
```

```cpp
// BatteryClient.cpp
#include "BatteryClient.h"
#include <cstdio>


void BatteryClient::Start(const ABle::Address& peer) {
    // The radio must be started, see the Peripheral example.
    Bsp::ble.onEvent = OnEvent;
    Bsp::ble.Connect(peer, { .timeoutMs = 5000 });
}


void BatteryClient::OnEvent(ABle::Event event, ABle::ConnectionHandle connection) {
    if (event != ABle::Event::Connected) {
        return;
    }

    link = connection;
    Bsp::ble.DiscoverService(link, ABle::Uuid(0x180F), std::span(&service, 1), [](ResultStatus status, uint16 count) {
        if (status != ResultStatus::ok || count != 1) {
            return;
        }

        // The Battery service has one Battery Level characteristic. Discover them, then read the first.
        Bsp::ble.DiscoverCharacteristics(link, service, std::span(&level, 1), [](ResultStatus discovered, uint16 found) {
            if (discovered != ResultStatus::ok || found != 1) {
                return;
            }

            Bsp::ble.ReadCharacteristic(link, level, levelBytes, [](ResultStatus read, uint16 size) {
                if (read == ResultStatus::ok) {
                    printf("Battery %d%%\n", levelBytes[0]);
                }

                level.onNotify = OnLevel;
                Bsp::ble.Subscribe(link, level, false, [](ResultStatus subscribed) {
                    // A notification reaches OnLevel while the peer keeps the subscription.
                });
            });
        });
    });
}


void BatteryClient::OnLevel(ABle::ConnectionHandle /*connection*/, std::span<const uint8> value, bool /*indication*/) {
    printf("Battery %d%%\n", value[0]);
}
```

`Connect()` returns at once. The example's callbacks chain the steps one after another, since each operation takes the connection's one slot until it completes. A `ReadCharacteristic()` buffer and a `RemoteCharacteristic` must outlive the operation, so they are static here. A notification is valid only inside `OnLevel()`, so copy the bytes out if they are needed later.

### Observer

Scan for 5 seconds and print the name of each device that has one. This example uses the radio started by `PeripheralTask`, or starts it if it is not running yet.

```cpp
// ScanTask.h
#pragma once
#include <Application.h>
#include <cstdio>


class ScanTask : public ThreadStatic<4096> {
public:
    void Execute() override {
        if (!Bsp::ble.IsStarted() && Bsp::ble.SetParameters({}) != ResultStatus::ok) {
            return;
        }

        ResultStatus status = Bsp::ble.StartScan({ .active = true }, [](const ABle::ScanResult& result) {
            // Runs in the BLE host task: keep it short.
            const uint8 *name = nullptr;
            uint8 nameSize = 0;

            if (!ABle::FindAdvertisingField(result.data, result.dataSize, ABle::fieldCompleteName, name, nameSize) &&
                !ABle::FindAdvertisingField(result.data, result.dataSize, ABle::fieldShortName, name, nameSize)) {
                return;
            }

            printf("%.*s (%d dBm)\n", nameSize, name, result.rssi);
        });

        if (status != ResultStatus::ok) {
            return;
        }

        System::DelayMs(5000);
        Bsp::ble.StopScan();
    }
};
```
