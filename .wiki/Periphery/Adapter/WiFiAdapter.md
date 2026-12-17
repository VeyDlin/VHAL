# WiFiAdapter

Abstract adapter for Wi-Fi link control: scanning, joining an access point, running an access point, and link events. It carries no data. TCP, UDP and TLS go through [SocketAdapter](SocketAdapter.md), so the same application code runs over any link.

Header: `#include <Adapter/WiFiAdapter.h>`

## Not a Template

`WiFiAdapter` is a plain class, not a template. A board can hold a built-in radio and an external module at once, and portable code takes a `WiFiAdapter&` without knowing which one it got. An external module driver implements the same interface.

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Interface` | `Station`, `AccessPoint` | Interface selector for `GetMacAddress()` and `GetIpInfo()` |
| `Security` | `Open`, `WEP`, `WPA`, `WPA2`, `WPA2WPA3`, `WPA3`, `Enterprise`, `Unknown` | Access point security |
| `PowerSave` | `None`, `Minimum`, `Maximum` | Station power saving |
| `State` | `Stopped`, `Idle`, `Connecting`, `Linked`, `Ready` | Station state, see [State Machine](#state-machine) |
| `Event` | `Connected`, `Disconnected`, `GotIp`, `LostIp`, `AccessPointStarted`, `AccessPointStopped`, `ClientConnected`, `ClientDisconnected` | Link events, see [Callbacks](#callbacks) |
| `DisconnectReason` | `None`, `Requested`, `AuthenticationFailed`, `NotFound`, `ConnectionLost`, `Unknown` | Reason of the last disconnect |

## Parameters

```cpp
struct Parameters {
    PowerSave powerSave = PowerSave::Minimum;
    const char *hostname = nullptr;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `powerSave` | `Minimum` | Station power saving mode |
| `hostname` | `nullptr` | Station host name. `nullptr` keeps the port default |

## StationConfig

```cpp
struct StationConfig {
    const char *ssid = nullptr;
    const char *password = nullptr;
    const MacAddress *bssid = nullptr;
    Security minSecurity = Security::Wpa2;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `ssid` | `nullptr` | Network name, 1 to 32 bytes |
| `password` | `nullptr` | `nullptr` or `""` joins an open network. Otherwise 8 to 64 bytes |
| `bssid` | `nullptr` | Set to join one specific access point |
| `minSecurity` | `WPA2` | Weakest security accepted when a password is given. Ignored for an open network |

## AccessPointConfig

```cpp
struct AccessPointConfig {
    const char *ssid = nullptr;
    const char *password = nullptr;
    uint8 channel = 1;
    uint8 maxClients = 4;
    bool hidden = false;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `ssid` | `nullptr` | Network name, 1 to 32 bytes |
| `password` | `nullptr` | `nullptr` or `""` starts an open access point. Otherwise 8 to 63 bytes on the ESP32 port |
| `channel` | `1` | Radio channel. `0` is rejected |
| `maxClients` | `4` | Maximum number of stations. `0` is rejected |
| `hidden` | `false` | Do not broadcast the SSID |

## AccessPointInfo

Filled by `Scan()` for each access point found.

```cpp
struct AccessPointInfo {
    char ssid[maxSsidLength + 1] = {};
    MacAddress bssid;
    int8 rssi = 0;
    uint8 channel = 0;
    Security security = Security::Unknown;
};
```

| Field | Description |
|-------|-------------|
| `ssid` | Network name, null-terminated |
| `bssid` | Access point MAC address |
| `rssi` | Signal strength in dBm |
| `channel` | Primary channel |
| `security` | Access point security |

## IpInfo

```cpp
struct IpInfo {
    Ipv4Address address;
    Ipv4Address mask;
    Ipv4Address gateway;
};
```

| Field | Description |
|-------|-------------|
| `address` | IPv4 address |
| `mask` | Subnet mask |
| `gateway` | Default gateway |

`MacAddress` and `Ipv4Address` are defined in `Adapter/Utilities/NetworkTypes.h`. Both hold no heap memory and can be passed by value. `Ipv4Address` takes its octets in written order: `Ipv4Address(192, 168, 1, 10)`.

## State Machine

| From | To | Trigger |
|------|----|---------|
| `Stopped` | `Idle` | `SetParameters()` (first call, or after `Stop()`) |
| `Idle` | `Connecting` | `ConnectAsync()` |
| `Connecting` | `Linked` | Associated with the access point (`Connected` event) |
| `Linked` | `Ready` | IP address assigned (`GotIp` event) |
| `Ready` | `Linked` | IP address removed (`LostIp` event) |
| `Connecting`, `Linked`, `Ready` | `Idle` | Link lost or join failed (`Disconnected` event) |
| `Connecting`, `Linked`, `Ready` | `Idle` | `Disconnect()`. No event is raised |
| Any | `Stopped` | `Stop()` |

There is no automatic reconnect. After `Disconnected`, the application decides whether to call `ConnectAsync()` again.

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply parameters and initialize the port. Turns the radio on when it is `Stopped` |
| `GetParameters()` | `const Parameters&` | Current parameters |
| `SetTimeout(uint32 val)` | `void` | Limit for `Connect()`, in milliseconds (default `15000`) |
| `GetState()` | `State` | Current station state |
| `GetLastDisconnectReason()` | `DisconnectReason` | Reason of the last disconnect. `None` after a new join starts |
| `Connect(const StationConfig& config)` | `ResultStatus` | Join and block until `Ready`, failure or timeout |
| `ConnectAsync(const StationConfig& config)` | `ResultStatus` | Start a join and return. The outcome arrives through `onEvent` and `GetState()` |
| `Disconnect()` | `ResultStatus` | Leave the joined access point |
| `Scan(onResult)` | `Result<uint16>` | Blocking scan. Calls `onResult` once per access point and returns their number. `onResult` is a `Callback::Ref`, valid only for the call: the adapter does not keep it |
| `StartAccessPoint(const AccessPointConfig& config)` | `ResultStatus` | Start an access point next to the station |
| `StopAccessPoint()` | `ResultStatus` | Stop the access point. The station stays enabled |
| `Stop()` | `ResultStatus` | Turn the radio off. `SetParameters()` turns it on again |
| `GetRssi()` | `Result<int8>` | Signal strength of the joined access point, in dBm |
| `GetMacAddress(Interface interface = Station)` | `Result<MacAddress>` | MAC address of the interface |
| `GetIpInfo(Interface interface = Station)` | `Result<IpInfo>` | IP configuration of the interface |
| `SetPowerSave(PowerSave val)` | `ResultStatus` | Change the power saving mode |
| `SetTxPower(int8 dBm)` | `ResultStatus` | Set the maximum transmit power, see [Value Ranges](#value-ranges) |
| `Process()` | `void` | Poll a radio that has no task of its own. Empty on ports with their own task, safe to call always |

`Connect()` polls the state and calls `Process()` while it waits, so a port without its own task is driven by it.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onEvent` | `Callback::Function<void(Event event)>` | Link event |

Context rules for `onEvent`:

- It runs in the context of the radio stack: its own task or `Process()`, not in the caller's context.
- Do not block in it.
- Do not call `Connect()` or `Scan()` from it. Signal a thread instead.

| Event | Raised when |
|-------|-------------|
| `Connected` | Associated with the access point. State becomes `Linked` |
| `Disconnected` | The link was lost or the join failed. State becomes `Idle`. Read `GetLastDisconnectReason()` for the cause |

The events are raised by the ESP32 port. See [ESP32 Port](#esp32-port) for the details.
| `GotIp` | An IP address was assigned |
| `LostIp` | The IP address was removed |
| `AccessPointStarted` | The access point is running |
| `AccessPointStopped` | The access point stopped |
| `ClientConnected` | A station joined the access point |
| `ClientDisconnected` | A station left the access point |

## ESP32 Port

`AWifi` is `WiFiAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/WiFiAdapterESP.h`), built on the ESP-IDF `esp_wifi` driver. The chip has one radio, so the application holds one instance. Enabled by `#define VHAL_ESP32_WIFI`.

Header: `#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>`

### Constructor

```cpp
WiFiAdapterESP();
```

The copy constructor and copy assignment are deleted.

### SetParameters

`SetParameters()` runs the port initialization:

1. `beforePeripheryInitialization` runs, if set. A non-`ok` result is returned.
2. The driver is initialized once: NVS is initialized, the default event loop and the station network interface are created, the Wi-Fi driver is initialized with RAM storage, and the Wi-Fi and IP event handlers are registered. Later calls skip this step. The access point network interface is not created here, see [Access Point Netif](#access-point-netif).
3. `parameters.hostname` is applied to the station interface, if set.
4. If the state is `Stopped`, the station mode is set, the radio starts, and the state becomes `Idle`.
5. `parameters.powerSave` is applied.
6. `afterPeripheryInitialization` runs, if set.

On a running adapter `SetParameters()` does not restart the radio. It applies the host name and the power saving mode only.

### ESP-IDF Components

Add these to `REQUIRES` in the component `CMakeLists.txt`:

```cmake
REQUIRES esp_wifi esp_netif esp_event nvs_flash
```

### Chips Without Wi-Fi

A chip without its own radio, such as the ESP32-P4, uses the same adapter through a coprocessor. The project adds the managed components [espressif/esp_wifi_remote](https://github.com/espressif/esp-wifi-remote) and [espressif/esp_hosted](https://github.com/espressif/esp-hosted-mcu) (both Apache-2.0). `esp_wifi_remote` forwards the `esp_wifi` API to the coprocessor through esp_hosted, and `WiFiAdapterESP` makes the same `esp_wifi` calls as on a chip with a radio. The port accepts `VHAL_ESP32_WIFI` when the chip has a radio (`SOC_WIFI_SUPPORTED`) or when `CONFIG_ESP_WIFI_REMOTE_ENABLED` is set. A chip with neither fails the build with an error that names esp_wifi_remote.

### Behaviour

- The station interface stays enabled, so `Scan()` works while an access point runs.
- Credentials are kept in RAM only. The driver's NVS storage is off (`nvs_enable = 0`, RAM storage). NVS is initialized only to speed up radio calibration. It is never erased. Saving credentials is the application's job.
- Events are raised from the ESP-IDF default event loop task.
- `Process()` does nothing: the driver has its own task.
- `Disconnect()` settles the state and the reason itself. The driver raises no `Disconnected` event for it.
- A disconnect with reason `ASSOC_LEAVE` during `Connecting` is skipped only when `ConnectAsync()` dropped a link or a running join before it started: the driver reports that old link late, and that one event raises no event and does not fail the new attempt. Any other `ASSOC_LEAVE` during `Connecting` (for example the first join from `Idle`, where nothing was dropped) fails the attempt with `Disconnected`, and so does any other reason.
- There is no automatic reconnect.

### Disconnect Reasons

| Driver reason | `DisconnectReason` |
|---------------|--------------------|
| `AUTH_EXPIRE`, `AUTH_FAIL`, `4WAY_HANDSHAKE_TIMEOUT`, `HANDSHAKE_TIMEOUT` | `AuthenticationFailed` |
| `NO_AP_FOUND` | `NotFound` |
| `BEACON_TIMEOUT` | `ConnectionLost` |
| `ASSOC_LEAVE` | `Requested` |
| Any other | `Unknown` |

`Connect()` returns these statuses when the join ends in `Idle`:

| `DisconnectReason` | `ResultStatus` |
|--------------------|----------------|
| `AuthenticationFailed` | `authenticationFailed` |
| `NotFound` | `notFound` |
| `ConnectionLost` | `signalLost` |
| Any other | `noConnection` |

`Connect()` returns `timeout` when `SetTimeout()` expires. It calls `Disconnect()` first.

### Return Values

| Method | Status | When |
|--------|--------|------|
| `ConnectAsync()` | `noInit` | State is `Stopped` |
| | `invalidParameter` | SSID not 1 to 32 bytes, password not empty and not 8 to 64 bytes, or the driver rejects the configuration |
| | `error` | The driver failed to start the join. State returns to `Idle` |
| `Scan()` | `noInit` | State is `Stopped` |
| | `busy` | State is `Connecting` |
| | `error` | The driver scan failed |
| `StartAccessPoint()` | `noInit` | State is `Stopped` |
| | `invalidParameter` | SSID, password (empty or 8 to 63 bytes), `channel` `0` or `maxClients` `0`, or the driver rejects the configuration |
| | `outOfMemory` | The access point network interface could not be created. The station is untouched |
| | `error` | Changing the Wi-Fi mode failed |
| `StopAccessPoint()` | `ok` | No access point is running |
| | `noInit` | State is `Stopped` |
| `Stop()` | `ok` | State is already `Stopped` |
| `Disconnect()` | `noInit` | State is `Stopped` |
| `GetRssi()` | `noConnection` | State is not `Linked` or `Ready`, or no access point information |
| `GetMacAddress()` | `noInit` | Driver not initialized, before the first `SetParameters()`. The access point MAC is readable as soon as the driver runs, before any access point started |
| `GetIpInfo()` | `noInit` | Network interface not created: the station before `SetParameters()`, the access point before its first `StartAccessPoint()` |
| `SetPowerSave()` | `noInit` | Driver not initialized |
| `SetTxPower()` | `noInit` | State is `Stopped` |
| | `outOfRange` | Outside 2 to 20 dBm |
| `SetParameters()` | `invalidParameter` | The host name could not be set |
| | `outOfMemory` | The station network interface could not be created |

### Value Ranges

| Value | Range | Checked by |
|-------|-------|------------|
| SSID (station and access point) | 1 to 32 bytes | `invalidParameter` |
| Station password | empty, or 8 to 64 bytes | `invalidParameter` |
| Access point password | empty, or 8 to 63 bytes | `invalidParameter` |
| Access point `channel` | not `0` | `invalidParameter` |
| Access point `maxClients` | not `0` | `invalidParameter` |
| `SetTxPower()` | 2 to 20 dBm | `outOfRange` |

`SetTxPower()` rounds down to a level the radio supports. The driver counts in units of 0.25 dBm. The call is valid only while the radio is started.

## Deinitialization on ESP32

`Deinitialization()` stops the radio if it runs, calls `esp_wifi_deinit()`, unregisters the two event handlers (`WIFI_EVENT` and `IP_EVENT`), and destroys the station netif and the access point netif, if one was created, with `esp_netif_destroy_default_wifi()`. The order follows the ESP-IDF example that stops Wi-Fi (`examples/common_components/protocol_examples_common/wifi_connect.c`, `example_wifi_stop`: stop, deinit, then the netif). The example does not unregister handlers, because it registers none, so this adapter unregisters them before it destroys the netifs. Once the handlers are gone, no event reaches the adapter.

- If `esp_wifi_stop()` or `esp_wifi_deinit()` fails, the call returns `error`. The handlers, the netifs and the driver are still held, so a second call finishes the work.
- After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. `Stop()` returns `noInit` too.
- `SetParameters()` after a deinitialization starts the Wi-Fi driver again: it creates the station netif, initializes the driver and registers the two handlers. The access point netif is created again by the next `StartAccessPoint()`. A retry after a failed `SetParameters()` starts from the beginning, so no handler is registered twice.
- The restart path follows the same ESP-IDF sequence. It is not yet verified on hardware.
- Left running: the default event loop (`esp_event_loop_create_default()`), the lwIP TCP/IP stack and NVS (`nvs_flash_init()`). The adapter does not own them, and ESP-IDF cannot undo `esp_netif_init()`: `esp_netif_deinit()` returns `ESP_ERR_NOT_SUPPORTED` for lwIP (`components/esp_netif/lwip/esp_netif_lwip.c`).
- A `SetParameters()` that fails after it created the driver rolls the start back: the driver is deinitialized, both handlers and the station netif are released, and the adapter stays not initialized. The call returns the error of the failed step, and no hook of the deinitialization runs. A retry then starts clean. A failing step of a `SetParameters()` on a driver that was already running keeps the driver on.
- The destructor calls `Deinitialization()` for an initialized adapter and does nothing for one that is not initialized.

### Access Point Netif

The access point network interface is created by the first `StartAccessPoint()`, not by `SetParameters()`. A station-only application never creates it, and saves the about 580 bytes of heap the netif takes (ESP-IDF 5.5.2 on an ESP32, board measurement, #121).

ESP-IDF itself allocates one 20-byte block on each of the first 40 or so station connects, then stops: on the board, 200 connect cycles ended at the same heap as cycle 40. A heap check right after the first start therefore sees a fall that is not a leak. Compare after a few dozen cycles.

- `StartAccessPoint()` creates the netif if none exists, before it changes the Wi-Fi mode. If the creation fails, it returns `outOfMemory` and the station is untouched.
- `StopAccessPoint()` keeps the netif. A later `StartAccessPoint()` reuses it.
- The netif is destroyed by `Deinitialization()`, and only if it was created.
- Before the first `StartAccessPoint()`, `GetIpInfo(AccessPoint)` returns `noInit`. `GetMacAddress(AccessPoint)` returns the driver's MAC, because it does not depend on the netif.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AWifi wifi;
};

// Bsp.cpp
AWifi Bsp::wifi;
```

## Usage Example

Join a network from a `ThreadStatic` task, then scan. `Connect()` blocks, so it must not run in the event callback.

```cpp
// WifiTask.h
#pragma once
#include <Application.h>


class WifiTask : public ThreadStatic<4096> {
public:
    void Execute() override {
        Bsp::wifi.SetParameters({
            .powerSave = AWifi::PowerSave::Minimum,
            .hostname = "sensor-1"
        });

        AWifi::StationConfig config = {
            .ssid = "HomeNet",
            .password = "correct-horse-battery"
        };

        if (Bsp::wifi.Connect(config) != ResultStatus::ok) {
            // Check Bsp::wifi.GetLastDisconnectReason() and retry later
            return;
        }

        Result<uint16> count = Bsp::wifi.Scan([](const AWifi::AccessPointInfo& info) {
            // info.ssid, info.rssi (dBm), info.channel, info.security
        });

        if (count.IsErr()) {
            return;
        }
    }
};
```

The task is created in the application's `Init()` with `RTOS::CreateThread(wifiTask, ThreadPriority::normal, "wifi");`, as in the ESP32 demo. `Scan()` returns `busy` while the station is `Connecting`.
