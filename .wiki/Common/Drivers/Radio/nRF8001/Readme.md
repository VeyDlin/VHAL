# nRF8001 BLE adapter

`BleAdapterNRF8001` is the nRF8001 behind the `BleAdapter` contract (`Periphery/Adapter/BleAdapter.h`). The application uses it
the same way it uses any BLE port: register services, set the parameters, advertise, and call `Process()` in its loop.

Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.

```cpp
BleAdapterNRF8001 adapter(spi, requestPin, readyPin, resetPin, &bondStorage);
BatteryService battery(adapter);

battery.Register();

adapter.SetParameters({ .deviceName = "Battery sensor" });

BleAdapter::AdvertisingConfig advertising;
adapter.StartAdvertising(advertising);

void Loop() {
	adapter.Process();
}

void OnMeasured(int32 percent) {
	battery.SetLevel(percent);
}
```

`BatteryService` is in `Common/Protocols/Ble/BatteryService.h`. Register the services before `SetParameters()`: the table is sent to the
chip at start, and it stays fixed while the radio runs. Keep the services and characteristics alive for as long as the adapter runs.

## Wiring

| Signal | Direction | Notes |
|---|---|---|
| SPI | host is master | Mode 0, least significant bit first, clock polarity low, clock phase edge 1 (`utility/hal_aci_tl.cpp:305` to `:312`). The old driver set `maxSpeedHz = 2000` there; the chip's real limit is in Nordic's nRF8001 product specification, which is not in this repository, so the clock is the application's choice and is to be confirmed on the module. |
| REQN | host to chip | Output, idle high. Low asks the chip for an exchange. |
| RDYN | chip to host | Input with pull-up, or an interrupt on its falling edge with `SetReadyInterrupt()`. Low means the chip has an event or is ready. |
| RESET | host to chip | Output, idle high. Held low for 100 ms at start (`utility/hal_aci_tl.cpp:221` to `:227`). |

The SPI adapter's chip select is not used by the transport unless the port wires one: the transport holds the bus window with
`Continuous(true)` for each exchange.

## Limits of the chip

- One connection at a time. `GetPeerAddress()` and `GetMtu()` answer for handle 0 only.
- A value of a piped characteristic is at most 20 bytes (`utility/aci.h:68`). A longer characteristic is refused at start with
  `outOfRange`.
- `GetMtu()` reports 23, the Bluetooth default. The headers do not state an MTU; 23 is 20 bytes of data plus the 3-byte ATT header.
- Raw advertising data, more than one service UUID, manufacturer data and a caller's scan response are refused with `notSupported`.
  The chip builds the advertising data from its setup, and the setup carries the device name in the scan response.
- `StartAdvertising()` with `includeName` false is refused. The advertising interval is the minimum of the two given; the chip has
  one interval.
- `StopAdvertising()` returns `notSupported` while advertising: the headers have no command that stops advertising. Advertising
  ends by its timeout, which the adapter reports as `AdvertisingStopped`.
- No scanning (`StartScan` returns `notSupported`), no RSSI (`GetRssi` returns `notSupported`).
- `SetTxPower()` uses the greatest of the four levels (-18, -12, -6, 0 dBm, `utility/aci.h:146` to `:149`) at or below the request.
  Below -18 dBm is `outOfRange`.
- `onRead` is not called. The chip has no read-request event in the headers, so a read characteristic's value is pushed to the chip
  at `StartAdvertising()` and at each `Notify()`. A table with more read characteristics than the command queue holds is handled by
  draining the queue while the values are pushed.

## Advertising a service UUID

`StartAdvertising()` can advertise one service UUID: the UUID of one primary service of the table, 16-bit or 128-bit. The chip takes
the element from its setup, so the first `StartAdvertising()` with a UUID restarts the chip once: reset, setup and the stored bond,
as at a normal start. A later call with the same UUID does not restart it. A call with a different UUID restarts it again, and
`SetParameters()` clears the element. A call without a UUID after one was set advertises with the element still in the setup.

The setup carries the element's type, its length and the UUID in the block of base message 5, and the flags of the advertising data
in base messages 2 and 3. The bytes follow the old driver's `begin()` (`nRF8001.h:280` to `:305` at d693b65). Refused with
`notSupported`: two or more UUIDs, a UUID together with manufacturer data, and a UUID that is not a service of the table.

## GAP and GATT services

Before the application's table, the setup carries the five attributes that the old `BLEPeripheral` sent first
(`BLEPeripheral.h:55` to `:59` and `:457` to `:462` at d693b65). The application does not declare them.

| Handles | Attribute | Properties | Value |
|---|---|---|---|
| 1 | Generic Access service, 1800h | | |
| 2, 3 | Device Name, 2A00h | read | `Parameters::deviceName`, cut to 19 bytes and zero-filled to 19 |
| 4, 5 | Appearance, 2A01h | read | `Parameters::appearance`, 2 bytes, least significant byte first |
| 6 | Generic Attribute service, 1801h | | |
| 7, 8, 9 | Service Changed, 2A05h | indicate | 4 bytes, empty |

The table's handles start at 10. The local pipes are 1 for the device name, 2 for the appearance and 3 for Service Changed; the
table's pipes start at 4.

## Data credits

The chip gives the link a number of data credits at start, and each `evtDataCredit` event gives some back. A send on a pipe spends one.

- `Notify()` returns `busy` when there is no credit or the command queue has no room. Nothing is sent and no credit is spent.
- The application keeps the value and calls `Notify()` again after `Process()` has handled the chip's events. No fixed sleep is
  needed: the credit comes back with an event, and `Process()` is where the events are read.
- A pipe error gives its credit back, except the peer's attribute error, which is the peer's answer and gives none. With bond
  storage, that attribute error also asks the chip for a bond security request (`nRF8001.h:1135` to `:1143` at d693b65).

The old driver lost a credit each time a send failed on a full command queue: it spent the credit before the send, and the send
failed (`nRF8001.h:1199` to `:1200`). A lost credit stayed lost for the connection, so `Notify()` ended up returning `busy` for
good. The adapter spends a credit only once its command is queued.

## Ready interrupt

By default the application calls `Process()` on a timer. `SetReadyInterrupt()` lets a task sleep until the chip needs it: RDYN
becomes an interrupt on its falling edge, and the handler runs on each edge.

- Call `SetReadyInterrupt()` before `SetParameters()`. The start sets RDYN up as `InterruptFalling` with a pull-up, and a restart of
  the chip (the advertising UUID restart) keeps the mode. A null handler keeps RDYN a plain input that `Process()` polls.
- The board supplies the pin's `interruptPeripheryInitialization`, which enables the vector. The vector calls the pin's `IrqHandler()`,
  and that calls the callback the adapter set.
- The handler runs in the interrupt, so it must only wake a task: call the task's `Signal()` and return. Do not call `Process()` from it.
- `Process()` reads the line level as before. If the line is still low at its end (the chip has more events than one call moves),
  `Process()` calls the handler again, because an event that is already there has no edge.
- A command that `Notify()` or `StartAdvertising()` queues lowers REQN at once, as the old transport did (`utility/hal_aci_tl.cpp:359`
  to `:383` at d693b65). The chip answers by lowering RDYN, so the handler wakes the task for the send without a `Process()` call first.
  The task still calls `Process()` on its fallback timeout as well as on the wake-up.

```cpp
class BleTask : public OS::ThreadStatic<512> {
public:
	void Execute() override {
		while (true) {
			adapter.Process();

			// Wakes on the chip's edge, or at the fallback timeout of one second.
			WaitForSignal(1000ms);
		}
	}
};

BleTask bleTask;

// Runs in the interrupt of the ready pin: it only wakes the task.
void OnReady() {
	bleTask.Signal();
}

void StartBle() {
	adapter.SetReadyInterrupt(OnReady);
	adapter.SetParameters(parameters);
}
```

## Bonding

The driver has no passkey, so `mitm` is refused: `SetParameters()` returns `notSupported`, and `invalidParameter` with `ioCapability` `None`.

Pass a `INrf8001BondStorage` to the constructor to keep bonds across resets. The adapter saves the bond when the chip reports a
successful bond, at the next disconnect, and writes the stored bond back at the next start. Without a storage, pairing works for
the current power cycle only. The bytes are opaque: the application stores what `Read` and `Write` pass through.

The value declaration of a table characteristic takes the bond bit (`0x08`) only when the characteristic has an encrypted or
authenticated requirement. The old driver set it on every table characteristic when bonding (`nRF8001.h:439` to `:444`), except
the three GAP attributes, which it never set.

## Hardware check

The old driver (`nRF8001.h`, `BLE*.h`, `utility/`) was removed; its last state is at commit d693b65. The hardware check of the
new driver is still due: the new driver has not run on a chip yet, and the host tests run against a model of the chip written
from the headers.

The check covers:

- The setup is accepted: `SetParameters()` returns `ok`, and the device advertises under the given name.
- A phone scanner shows the service UUID in the advertising data, not only the name.
- The status codes of the command responses match the continue, complete and error values the setup expects.
- A connection, a subscription, a notification, and a write from a phone each arrive at the right characteristic.
- The data credits: whether a data credit event adds the given number of credits back, as the adapter assumes, and whether a
  pipe error comes back for each send the chip does not complete.
- The peer address type values: the adapter maps 0 to public and anything else to random.
- The bits set for security (`0x08` in the value declaration), for bonding (base messages 1 and 4) and for the scan response name
  (base message 3) are the ones the chip needs. They follow the old driver and are not checked against the datasheet.
- A bond survives a reset: pair, reset the board, reconnect without pairing again.
