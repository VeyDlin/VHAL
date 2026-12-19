# Vub::I2cSlaveLink

A packet link over the slave port of an I2C adapter. A device that sits on another device's I2C bus answers the master's commands
here. Header: `Common/Protocols/Vub/Link/I2cSlaveLink.h`.

```cpp
template<typename Port, std::size_t MaxPacketBytes = 64, typename Pin = void>
class I2cSlaveLink;
```

`Port` is the slave port of an I2C adapter (`I2cAdapter`, or any class with the same members). `MaxPacketBytes` is the largest packet,
the same on both ends of the link. `Pin` is the optional ready line, see [The ready line](#the-ready-line).

The master side of the same wire is [Vub::I2cMasterLink](I2cMasterLink).

## The wire

Every transaction starts with a write of one command byte. The master sends it first, then reads or writes the rest.

| Command | Byte | Transaction | Data |
|---------|------|-------------|------|
| status | `0x01` | write the command, repeated START, read 3 bytes | length (2 bytes, little-endian), flags |
| frame | `0x02` | write the command, repeated START, read `length` bytes | the slave's pending packet |
| packet | `0x03` | write the command and the packet, STOP | one packet, 1 to MaxPacket bytes |
| drop | `0x04` | write the command, STOP | none |

- **length** is the size of the pending packet, and 0 when none is pending.
- **flags** bit 0 is `receiveFree`: the slave can take a packet now. The other bits are 0, and the master ignores them.
- A command selects what the reads return, until the next command. After the listen starts, the selected command is status. A read past
  the data, a frame read with nothing pending, and a read after an unknown command return `0xFF`. The bytes of a write with an unknown
  command are ignored.

## The let-go rule

The slave holds its pending packet until the master has taken it. The rule is set by the spec (section 1 of the VUB I2C design), and
is quoted here as it stands:

> The slave keeps a flag, set at the match of a frame read of the pending packet. A command byte other than frame (status, packet, an
> unknown one) lets the packet go when the flag is set; drop lets it go always. A frame command keeps it.

So the packet goes at a command byte, never at the end of a read:

- A frame read that fails is retried with frame, and it gets the same bytes.
- The master sends its next command only after it has taken the frame.
- `drop` lets go of a packet the master cannot take: the master sends it when the status shows a length above the master's MaxPacket.
  Without it, the slave's send side would wait for ever.

The rule counts no bytes. That matters on a port that fills its transmit buffer ahead of the master's clock, such as the ESP32 and the
nRF52 TWIS: there the bytes a read takes are not the bytes the port served.

## Traits

- Framed: `MaxPacket(MaxPacketBytes)`, 64 by default. No framing goes above the link.
- Half duplex: the master starts every transfer, and the slave answers.
- Polled: the link starts nothing. A master starts each transfer.
- Not reliable: a packet is dropped when it is too long, when the receiver has no room, or when the port ends its write with an error.
  Put [Vub::Reliable](../Layer/Reliable) above the link when a packet must arrive.
- No state report: the slave cannot tell whether a master is there, so the link is always up.

The slave needs no hold and no clock stretching, so it runs on every slave port: STM32 F1, F4, G0 and G4, ESP32, nRF52 (TWIS) and ENS001.
On the ESP32, slave mode needs the IDF slave driver v2 (`CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2`) and a chip with `SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE`.
Otherwise `Mode::Slave` returns `ResultStatus::notSupported`, and the link cannot listen.

## Setup

The caller sets the port's mode and address (`Mode::Slave` and the address) before it builds the stack. The link does not set them. The
stack gives the link its receiver in its constructor, and the link installs the port's slave callbacks and starts the listen then. The
listen's status is kept in `ReceiveStatus()`.

## Device API

| Member | Used by | Context |
|---|---|---|
| `SetReceiver(Receiver)` | the stack's constructor and destructor | main |
| `ReceiveStatus()` | the caller | main |
| `Send(std::span<const uint8>)` | `Process` | main |
| `Ready()` | `Process` | main |
| `DroppedTooLong()`, `DroppedNoRoom()` | the caller | main |

- `Send(packet)`: 0 bytes, or more than MaxPacketBytes, is `invalidParameter`. A pending packet makes it `busy`, and the stack keeps its
  packet. Otherwise the link copies the packet, marks it pending, asserts the ready line, and returns `ok`.
- `Ready()`: true when no packet is pending, so the next `Send` is taken.
- `SetReceiver` with an attached receiver installs the port's callbacks, then starts the listen. An empty receiver (the stack's destructor
  gives it) stops the listen first, then removes the callbacks, then clears the receiver. No callback reaches the link once it returns.

## Receiving

A packet write ends at its stop, or at a repeated START, which is the next address match of the port. Its packet goes to the receiver
when `Room()` is above 0. Otherwise the link drops it.

- A packet longer than MaxPacketBytes is dropped and counted by `DroppedTooLong()`.
- A packet that finds no room is dropped and counted by `DroppedNoRoom()`.
- A write of the command alone has no packet, and counts nothing.
- A write that the port ends with an error is dropped, with no count, because no packet was received.
- A status read cut short by the master changes nothing. A frame read cut short still sets the let-go flag at its match, so the packet
  goes at the next command byte other than frame, and a retried frame read keeps it.

The status is a snapshot, taken at the match of a status read. `receiveFree` is set while the receiver has room at that moment.

## Sending

`Send` makes the packet pending. The master takes it with a frame read, and the packet lets go at the next command byte, under the rule
above. Until then `Send` returns `busy`, so the stack holds the packets it has. The link never drops a packet on a busy answer.

## The ready line

With a `Pin`, the constructor takes a `Pin&` after the port: `I2cSlaveLink(port, readyLine)`. The caller configures the line as an output.
The link drives it false when it is made, asserts it from `Send` while a packet is pending, and drives it false again when the packet
lets go. The master reads the line as a hint that a packet is waiting. The wire does not need it.

## Contexts

- `SetReceiver`, `Send`, `Ready`, `ReceiveStatus` and the counters: main context (the stack's constructor and `Process`).
- The port's callbacks: the port's interrupt. On the ESP32 the driver calls them from its ISR (`Periphery/Adapter/Port/ESP32/Common/I2cAdapterESP.h:589`,
  citing `i2c_slave.h:163`). The state that `Send` shares with them is changed in a critical section.

## Size

The link holds two buffers of `MaxPacketBytes`: one for the packet it sends and one for the packet it receives. It also holds a few bytes
of state and its two counters.

## Snippet

The snippet is compiled in `TestVubLinkWiki.cpp`, where the port is `FakeI2cSlavePort` from `I2cDoubles.h`. On the device, the port is the
slave port of the I2C adapter of the chip.

```cpp
// The port is the slave of the device's I2C bus. Its mode and its address are set before the stack is built.
FakeI2cSlavePort slaveI2c;

void OnSlavePayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

// No framing: the I2C link is a packet link, and each packet is one write or one read. The receive queue holds 4.
using SlaveI2c = Vub::Stack<+[] {
	return Vub::Builder()
		.Link<Vub::I2cSlaveLink<FakeI2cSlavePort, 64>>()
		.MaxPayload(48)
		.ReceiveQueue(4)
		.OnReceive<&OnSlavePayload>();
}>;

Vub::I2cSlaveLink<FakeI2cSlavePort, 64> slaveLink(slaveI2c);
SlaveI2c slaveStack(slaveLink);

void SlaveI2cLoop() {
	slaveStack.Process();
}
```

## Tests

`TestVubI2cSlaveLink.cpp` runs the link over `FakeI2cSlavePort` and checks the wire and the rules above. `TestVubI2cLinkChain.cpp` runs
it with a master link over a fake bus, with the Reliable and CRC layers and with faults.
