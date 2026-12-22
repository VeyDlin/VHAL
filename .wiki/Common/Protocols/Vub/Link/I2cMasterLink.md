# Vub::I2cMasterLink

A packet link over the master port of an I2C adapter, to one slave address. It never blocks: `Send` and `Poll` only start asynchronous
transfers, and take their results in their next step. Header: `Common/Protocols/Vub/Link/I2cMasterLink.h`. The bus that shares the
port is `Common/Protocols/Vub/Link/I2cMasterBus.h`.

```cpp
template<typename Port, std::size_t MaxPacketBytes = 64, typename Pin = void>
class I2cMasterLink;

template<typename Port>
class I2cMasterBus;
```

`Port` is the master port of an I2C adapter with asynchronous calls (`I2cAdapter`, or any class with the same members). `MaxPacketBytes`
is the largest packet, which must be the same as the slave's. `Pin` is the optional ready line, see [The ready line](#the-ready-line).

The slave side of the wire is [Vub::I2cSlaveLink](I2cSlaveLink), and the wire is its page's table.

## Traits

- Framed: `MaxPacket(MaxPacketBytes)`, 64 by default. No framing goes above the link.
- Half duplex, and it starts its own transfers (`Initiator::Self`).
- Reports its state: up or down, which the stack's `LinkUp()` reads.
- Not reliable: a packet is dropped when the link goes down, and a received packet is dropped when it is too long. Put
  [Vub::Reliable](../Layer/Reliable) above the link when a packet must arrive.
- No `ConnectionIsPeer`: a router chain with an address block refuses it.

## One bus, one link per slave

A master port has one `onComplete` and one `onError` callback, so one `I2cMasterBus` owns the port's callbacks and runs one transfer at a
time for all the links on it. Each slave address gets its own link, and the links share the bus:

- The bus is made once, on the port. Its constructor installs the port's callbacks, and its destructor clears them.
- While the bus lives, no other code uses the port's asynchronous calls. A blocking call of another user returns busy at once while a
  link's transfer runs on the ESP32 (`Periphery/Adapter/Port/ESP32/Common/I2cAdapterESP.h:214`) and on the STM32 G4
  (`Periphery/Adapter/Port/STM32/G4/I2cAdapterG4.h:795-797`). On the STM32 F4 it first waits while the port's BUSY flag is set, up to the
  adapter's timeout (1000 ms by default, `Periphery/Adapter/I2cAdapter.h:46`), and then returns busy
  (`Periphery/Adapter/Port/STM32/F4/I2cAdapterF4.h:510`, `:1269-1277`). A driver that makes blocking calls takes a hold first, see
  [Other chips on the bus](#other-chips-on-the-bus).
- A start claims the bus for its owner before the port's call. While the claim is held, every other start returns busy, and the link
  tries again at its next step. This counts nothing as a failure.
- A link is destroyed before its bus. The bus must outlive the transfers it started, since its destructor clears the port's callbacks.

The names of the bus's start calls and of its stuck state are in the header.

## Other chips on the bus

A driver for another chip on the same port takes a hold on the bus, and makes its blocking calls while the hold is kept:

```cpp
// A driver's blocking calls run inside a hold on the bus. The links start nothing on the port while the hold is kept.
template<typename Calls>
bool RunWithHold(Vub::I2cMasterBus<FakeI2cMasterPort>& bus, Calls&& calls) {
	if (Vub::I2cMasterBus<FakeI2cMasterPort>::HoldGuard hold = bus.Hold(20U); hold) {
		calls();
		return true;
	}

	return false;
}
```

`Hold(timeoutMs)` returns a `HoldGuard`. It is empty when the bus stays busy for `timeoutMs`, when the bus is stuck, and when it is called
in an interrupt. Keep the guard in a named variable, as the example does: a temporary in an `if` condition ends before the body, and the
conversion of an unnamed guard does not compile.

The rules of a hold:

- While a hold is kept, every start of a link returns busy, and a refused start counts nothing. The end of a transfer that ran before the
  hold does not end the hold; only the guard does.
- A waiting hold blocks new starts, so a link that starts again at once after an end does not keep the hold waiting.
- The wait yields to other tasks, so the running transfer can end while the hold waits. The wait is never run in an interrupt.
- Holds do not nest. A second hold from the same task finds the bus held, and returns empty after its own timeout.
- The guard must not outlive the bus. Do not reset the port (`Deinitialization()` or `SetParameters()`) while a hold is kept.
- A hold taken from the task that polls the links stops their deadlines for its wait, since the deadlines run only in `Poll` and `Send`.
- A hold does not prove that the port is idle. On the STM32 G4, a bus error, an overrun or an arbitration loss ends a transfer with no STOP
  (`Periphery/Adapter/Port/STM32/G4/I2cAdapterG4.h:1126-1135`), so the port can still report busy after the hold. A blocking call then
  waits the adapter's timeout and returns busy (`I2cAdapterG4.h:800-803`). Check the result of each blocking call. This is not verified
  on hardware.

How long a hold may be: the links wait while a hold is kept, and a start refused as busy counts nothing
(`Common/Protocols/Vub/Link/I2cMasterLink.h:466-487`). The timers of the layers above keep running while the connection is up, and
nothing is sent or timed while it is down ([Vub::Reliable](../Layer/Reliable) resends a packet when its `TimeoutMs` passes, 200 ms by
default, `.wiki/Common/Protocols/Vub/Layer/Reliable.md:256-258`, `:351`). A hold therefore counts toward that wait. Keep a hold to a few
I2C transactions. A driver that polls a flag with delays can wait long inside one call: the BQ27441 `WaitForFlag` makes up to 119 delays
of 10 ms (`Common/Drivers/Battery/BQ27441G1/BQ27441.h:13-16`, `:227-241`), so such a driver takes a hold for each transaction, not for its
whole poll loop. The effect of a hold on the session timeouts of the layers above is not verified.

## Settings

`I2cMasterLinkSettings` is a plain struct. Each field has a default, and the link takes it as its third argument.

| Field | Default | Meaning |
|---|---|---|
| `idlePollMs` | 2 | the gap between two status reads when nothing moves |
| `failuresBeforeDown` | 3 | failed transfers in a row before the link reports down |
| `transferTimeoutMs` | 100 | the link's deadline for one transfer (see [The deadline](#the-deadline)) |

`transferTimeoutMs` is the one to raise. A 256-byte frame at 100 kHz takes about 23 ms on the bus (9 clocks per byte), so a link that carries large packets,
or runs on a slow bus, needs a deadline above that. A deadline too short for the transfer makes every large transfer fail and marks the
bus stuck.

## The step

The link runs one step in `Poll`, and a shorter one in `Send`. The step is in this order:

1. **The end.** The stored result of the running transfer is taken. On success the failure count resets, and the link is up. A status
   stores the length and `receiveFree`. A frame is held, and the length becomes 0. A packet is sent, and `receiveFree` is cleared. A drop
   makes the length 0 and counts a too-long packet. A failed transfer is counted. A failed packet write clears `receiveFree`, and a failed
   frame keeps its length, so it is retried. A failed packet also stays queued, and it is sent again when the slave has room. When the
   failure came after the slave had taken the whole packet, the slave gets a second copy. A stack without Reliable can see that duplicate,
   and Reliable discards it. The link resends rather than lose the packet, since a lost packet is the worse outcome.
2. **Down.** The link goes down at `failuresBeforeDown` failures in a row, or while the bus is stuck. Going down reports the change, drops
   the outgoing packet and counts it, and clears the length and `receiveFree`. A held frame stays.
3. **Feed.** In `Poll` only: a held frame goes to the receiver when it has room.
4. **Start.** When no transfer of this link runs, the first of these that applies starts:
   - a drop, when the last status showed a length above MaxPacket;
   - a frame, when the last status showed a length above 0 and no frame is held;
   - a packet, when an outgoing packet waits and the last status showed `receiveFree`;
   - a status, when it is due.

   While down, only a status runs, and only when it is due by time. A start the bus refuses as busy is tried again at the next step.
   Any other refusal counts as a failed transfer.

A status is due when:

- no status has ended yet;
- `idlePollMs` has passed since the last status ended (compared wrap-safe, on `System::GetMs()`);
- while up, a status is owed (set by `Send`, by a transfer that moved a packet, and by a failed packet write), or the ready line is
  asserted over a status that showed no packet.

So after a status shows no room, or while a frame is held, the next status waits `idlePollMs`. The link does not hammer the bus.

## States

- The link is down until the first status read succeeds.
- It is up after any transfer that succeeds.
- It is down after `failuresBeforeDown` failed transfers in a row.
- The state is reported from `Poll` and `Send` (the stack's context): at `SetStateSink` and at each change.

Going down has two losses, and Reliable above recovers both:

- The outgoing packet is dropped and counted by `DroppedOnDown()`.
- A frame the slave had already served can be lost. While down only a status runs, and the status command lets the slave release the
  frame it served, so the frame is not read again.

## Device API

| Member | Used by | Context |
|---|---|---|
| `Send(std::span<const uint8>)` | `Process` | main |
| `Poll(Receiver)` | `Process` | main |
| `Ready()` | `Process` | main |
| `Up()` | the caller | main |
| `SetStateSink(StateSink)` | the stack's constructor | main |
| `DroppedOnDown()`, `DroppedTooLong()`, `FailedTransfers()`, `TransfersPastDeadline()` | the caller | main |

- `Send(packet)`: 0 bytes, or more than MaxPacketBytes, is `invalidParameter`. A link that is down, or that has an outgoing packet
  waiting, is `busy`. Otherwise the packet is copied behind its command byte, the step runs, and the result is `ok`.
- `Ready()`: true when the link is up and no outgoing packet waits.
- `Poll(receiver)` runs the step and feeds the receiver.

The counters are plain fields the step owns, and each counts one kind of event:

- `DroppedOnDown`: outgoing packets dropped when the link went down.
- `DroppedTooLong`: received packets longer than MaxPacket, which a drop let go of.
- `FailedTransfers`: transfers that failed, by an error, a refused start or a deadline. A failed packet write counts here too, and its
  packet is sent again, so one packet can reach the slave twice.
- `TransfersPastDeadline`: transfers given up at `transferTimeoutMs`.

## The deadline

The asynchronous master of the ports has no timeout, and the I2C adapter API has no abort. A slave that holds SCL low leaves a transfer
running for ever. The link therefore gives a transfer up itself:

- Past `transferTimeoutMs`, the link marks the bus stuck (`MarkStuck`). The transfer counts as failed and as past the deadline.
- If the end arrived at that moment, the link takes the end instead, and counts no timeout. While an end is on its way, the link starts
  nothing.
- If no end arrives within another `transferTimeoutMs`, which only happens when the `Recovered()` precondition below was broken, the link
  counts the transfer as failed, and the start of a new transfer is allowed again.

The link does not reset the port.

## The stuck bus

`IsStuck()` tells the application that the bus is stuck. While it is stuck, every start returns busy, and each link on it goes down at its
next step. A link whose outgoing packet waits drops it and counts it, as for any going down.

The application recovers the port itself, then tells the bus:

1. Reset the port: `Deinitialization()` and `SetParameters()`, or the port's own reset.
2. Call `Recovered()` on the bus. It frees a stuck bus at once.

The precondition of `Recovered()` is that the port has no transfer running: its end came, or the port was reset. If it does not hold, a
stale end of the old transfer can reach the next owner, since the bus cannot tell the two ends apart. A late end of a transfer that was
given up frees a stuck bus by itself, and the result is dropped.

## Lifetime

A link destroyed while its transfer runs abandons the transfer at the bus. The bus then reads as stuck, and the end of that transfer frees
it. The end is dropped.

The port still writes into the link's buffers until the end comes. So the memory of a link that is destroyed mid-transfer is in use until
then. Keep it alive, or do not destroy the link while a transfer runs. A real abort, which would stop the port first, is the subject of
#186. When it lands, the destructor aborts the transfer instead.

## The ready line

With a `Pin`, the constructor takes a `Pin&` after the settings: `I2cMasterLink(bus, address, settings, readyLine)`. The caller configures
the line as an input, and the link only reads it. The slave drives it high while it has a packet, so the link reads that as a hint to
poll status.

## MaxPacket

A link's `MaxPacket` must cover the builder's packet bound. Today the bound counts the 11-byte session header of `ReliableOf` even when the
layer is `Sessionless()`, which is issue #187. For example, 48 payload bytes with a sessionless Reliable and CRC-16 need `MaxPacket` 61,
though their packets are at most 56 bytes: 54 for a data packet, which has a 4-byte header, and 56 when it also carries an
acknowledgement and so the whole 6-byte header. The slave's `MaxPacket` must be the same.

## Contexts

- `Send`, `Poll`, `Ready`, `Up`, `SetStateSink` and the counters: main context (the stack's constructor and `Process`).
- The bus's completion: the port's interrupt, or the ESP32 worker task. It only stores the end, in a critical section, and the step reads
  it in its next run.

## Size

Each link holds an outgoing buffer of `MaxPacketBytes + 1` (byte 0 is the packet command, so the packet goes out as one write), a frame
buffer of `MaxPacketBytes`, a status buffer of 3 bytes and a drop byte. The bus holds the claim and the stuck flag.

## Snippet

The snippet is compiled in `TestVubLinkWiki.cpp`, where the port is `FakeI2cMasterPort` on a `FakeI2cBus` from `I2cDoubles.h`. On the
device, the port is the master port of the chip's I2C adapter, and each slave address is one link.

```cpp
// The master port of the device's I2C bus, and the bus that shares it. The bus owns the port's end callbacks.
FakeI2cBus i2cBus;
FakeI2cMasterPort masterI2c(i2cBus);
Vub::I2cMasterBus<FakeI2cMasterPort> masterBus(masterI2c);

// One link for each slave address on the bus. The first keeps the default settings. The second raises the deadline of a transfer to 200 ms.
using I2cLink = Vub::I2cMasterLink<FakeI2cMasterPort, 64>;

Vub::I2cMasterLinkSettings SlowSettings() {
	Vub::I2cMasterLinkSettings settings;
	settings.transferTimeoutMs = 200;
	return settings;
}

I2cLink linkToSlaveA(masterBus, 0x42);
I2cLink linkToSlaveB(masterBus, 0x43, SlowSettings());

// The router has a port on each link. Each port holds one slave, and the router reaches a slave by its address.
uint32 I2cRouterClock() {
	return static_cast<uint32>(System::GetMs() * 1000U);
}

void OnRouterPayload(const Vub::AddressMeta& meta, std::span<const uint8> payload) {
	(void)meta;
	(void)payload;
}

using Router = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return Vub::Hop().Link<I2cLink>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<I2cLink>();
		}>()
		.MaxPayload(32)
		.OnReceive<&OnRouterPayload>()
		.Clock<&I2cRouterClock>();
}>;

Router router(linkToSlaveA, linkToSlaveB);

void RouterI2cLoop() {
	router.Process();
}
```

The router's address block is one byte wide, and it keeps up to 8 routes. A packet for a slave goes out of the port whose link reaches
that slave's address.

## Tests

`TestVubI2cMasterLink.cpp` runs the link over `FakeI2cMasterPort`, and `TestVubI2cMasterBus.cpp` runs the bus with two links on one port.
The hold tests are the `TestHold*` functions in `TestVubI2cMasterBus.cpp`, with `TestWaitingHoldBlocksNewStarts`, `TestTimedOutHoldUnblocksStarts`,
`TestLateEndKeepsTheHold`, `TestBusBecomesStuckWhileAHoldWaits`, `TestSecondHold` and `TestGuardMoves`. `TestVubLinkWiki.cpp` compiles the
hold example of [Other chips on the bus](#other-chips-on-the-bus).
`TestVubI2cLinkChain.cpp` runs a master stack and a slave stack over the fake bus, and a router with two slaves on one bus.
