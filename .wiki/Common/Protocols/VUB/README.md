# VUB

VUB is a protocol stack built from blocks. A product's protocol is a chain of blocks, written in one builder and checked at compile
time. Each block has a small contract. The built-in blocks use only that contract, so a user block goes into the chain the same way.

VUB has the core: the five block contracts, the builder and its checks, the stack at run time, drop counters, a test kit, and the
built-in blocks: the CRC transform ([CRC](Transform/Crc)), the framings ([COBS](Framing/Cobs),
[length prefix](Framing/LengthPrefix) and [gap framing](Framing/Gap)), the delivery layer
([VUB::Reliable](Layer/Reliable)), and the keep-alive layer for a link that cannot report its state
([VUB::KeepAlive](Layer/KeepAlive)). A chain is made of these, of user blocks, and of the test kit's loopback.

The links are built for a microcontroller ([links](Link/README)): a UART, a USB CDC serial port, a USB vendor bulk interface and a USB
HID interface, each a template over the VHAL adapter or USB function. On a PC ([PC links](PC/README)): a serial port, TCP, USB bulk and
HID, on Windows and Linux, so the PC side of a product uses the same blocks. The [board check](.tool/board/README) runs each link between
an STM32G431 and a PC.

| Link | Header | Kind | Reliable | Reports its state | Receives |
|---|---|---|---|---|---|
| `VUB::UartLink` | `Link/UartLink.h` | stream, not framed | no | no | the receive interrupt |
| `VUB::CdcLink` | `Link/CdcLink.h` | stream | yes: the USB stack keeps the bytes in order | yes: configured and DTR | `Poll` from `Process` |
| `VUB::BulkLink` | `Link/BulkLink.h` | stream | yes: the USB stack keeps the bytes in order | yes: configured | `Poll` from `Process` |
| `VUB::HidLink` | `Link/HidLink.h` | packet, framed by its report | no | no | the output delegate, in the interrupt |
| `VUB::BleLink` | `Link/BleLink.h` | stream, 20-byte chunks over the GATT of a BLE peripheral | no: a lost chunk is sent again by Reliable above | yes: one central subscribed to TX | `Poll` from `Process` |

The link pages give the traits, the buffers and the receive path of each link; the table is the short choice. A stream link needs a
framing above it (COBS, length prefix or gap framing); a packet link has none.

A link can declare `ConnectionIsPeer`: each of its connections is a new peer, and a fall of the connection ends the peer's session on every
layer of the chain (`BleLink` declares it). The stack refuses the trait on a chain with an address block, which keeps one record per peer.
See [Reliable](Layer/Reliable#a-link-that-falls).

## The chain

A chain is written from the application down to the link. The smallest chain is a link, a payload size and a receive handler. The
link `BoardLink` and the handler `OnPacket` are defined under [Writing a block](#writing-a-block):

```cpp
using Board = VUB::Stack<+[] {
	return VUB::Builder()
		.Link<BoardLink>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>();
}>;
```

The application sends into the top, and the link is the last block. Each further call adds one feature; the table under
[The builder](#the-builder) gives what each call adds, its default and its RAM. A feature that is not in the chain has no code and no RAM.

## Names

Every type of VUB is in the namespace `VUB`, and the pages name each type with it: `VUB::Stack`, `VUB::Reliable`,
`VUB::Crc`. Inside the builder's lambda, `using namespace VUB;` shortens the chain. Write it there or in a `.cpp` file, not in
a header, so the short names do not reach the files that include the header:

```cpp
using Board = VUB::Stack<+[] {
	using namespace VUB;
	return Builder()
		.Layer<Reliable>().Retries(3).TimeoutMs(200)
		.Transform<Crc<Checksum::Crc16Modbus>>()
		.Link<BoardLink>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>()
		.Clock<&BoardClockUs>();
}>;
```

The CRC transform takes a CRC type of the shared CRC library (`Utilities/Checksum/CRC/Crc.h`), a `Checksum::Crc`. The library's presets, such
as `Checksum::Crc16Modbus`, are in `Utilities/Checksum/CRC/Preset/`. The library's class and the transform are both named `Crc`, so a file
that includes both writes the transform as `VUB::Crc` and the library's class as `Checksum::Crc`.

## The four kinds

| Kind | Concept | What it does | Members the concept needs |
|---|---|---|---|
| Link | `VUB::StreamLink`, `VUB::PacketLink` | the wire at the bottom | `traits`; `Write(span)` returning `Result<size_t>` (a byte stream), or `Send(span)` returning `ResultStatus` (whole packets). Optional, not both: `SetReceiver(Receiver)` for a link that receives in an interrupt (`VUB::ReceivingLink`), or `Poll(Receiver)` for a link that is polled from `Process` (`VUB::PollingLink`); see [receiving from a link](#receiving-from-a-link) |
| Framing | `VUB::FramingBlock` | finds packet boundaries in a byte stream | `usesTime`, `Growth(length)`, `Frame(meta, packet, out)`, `Push(byte, out, length)`; with `usesTime`: `Push(byte, nowUs, out, length)`, `Poll(nowUs, out, length)`, `Ready(nowUs)` and `Sent(nowUs, count)` (see [gap framing](Framing/Gap)) |
| Transform | `VUB::TransformBlock` | one packet into another, and back | `growth`, `fingerprint`, `Encode(meta, in, out)`, `Decode(meta, packet)` |
| Layer | `VUB::LayerBlock` | a header, state, time; may send packets of its own and make bulk packets | `header`, `fingerprint`, `usesTime`, `makesBulk`, `Add`, `Take`, `Process`, and `Next` when `makesBulk` is true |

A block that misses a member is a compile error. The message names the concept it does not satisfy, for example `the transform does not satisfy VUB::TransformBlock`, and the concept's notes follow it.

The link has three optional members, and the stack has no code for one it does not use. A link with `SetReceiver` feeds its data from an interrupt; a link with `Poll` is polled for its data by `Process`. A link with both is a compile error (see [receiving from a link](#receiving-from-a-link)). A packet link with `bool Ready() const` says whether its next `Send` will be taken; the stack asks it before a layer runs on a packet, so a chain on that link can have no send queue (see [Send and receive](#send-and-receive)).

## The builder

`VUB::Builder()` makes an empty builder. Each method that adds a block returns a builder with one more block in its type. The four
block methods take the block's type, and optionally an options value:

- `.Layer<T>()` or `.Layer<T>(options)`
- `.Transform<T>()` or `.Transform<T>(options)`
- `.Framing<T>()` or `.Framing<T>(options)`
- `.Link<T>()` (the link takes no options; its object is built by the user)

The options value of a block is passed to the block's constructor when the stack is built, unless the block declares `Configured` (see
[writing a block, options](#options)). Then the stack stores the block with the options as template arguments, and the block needs no
constructor. A block given options that does not declare `Configured` must have a constructor that takes them; otherwise the chain does
not compile. A block given no options is default-constructed.

Each call adds one feature. The table gives what it adds, its default, and the RAM it costs. The settings may be given anywhere in the chain.

| Call | What it adds | Default | RAM |
|---|---|---|---|
| `.Link<T>()` | the wire at the bottom; required, and the last block | required | the link's own members |
| `.Framing<T>()` | packet boundaries in a byte stream; one, right above a stream link | none; required on a stream link | the framing's buffers, sized by its growth |
| `.Transform<T>()` | a change of each packet, with its growth | none | the transform's buffers, sized by its growth |
| `.Layer<T>()` | a layer with a header, state or time | none | the layer's own state and its packet buffers |
| `.Address<T>()` | the address block of the node: one per chain, given as `Address<T>()` and not as a layer; a block of a width of 1 to 12 bytes and a peer table of 1 to 254 entries | none | the block's own members, checked when the block is named |
| `.Port<+[] { return VUB::Hop()...; }>()` | one hop of a chain with an address: a chain of its own with transforms, one framing on a stream link, and one link; two to 16 of them after the address, in place of the chain's link | none | one hop state per port, about 0.5 KB with the default buffers, and the port's blocks |
| `.Routes(n)` | the route table of a chain with two or more ports: for each address, the port its packets arrive on (see [ports, routes and forwarding](#ports-routes-and-forwarding)) | none | `n` entries, each the address width plus 6 bytes, rounded up |
| `.RouteIdleMs(ms)` | the idle time of a route; 0 never expires one | 0 | none |
| `MaxPayload(bytes)` | the largest application payload | required | every packet buffer is sized from it, with the headers and growths of the blocks |
| `ReceiveRing(bytes)` | the receive ring of a byte-stream link. A `Process` takes at most the ring's free bytes from the link, so the ring bounds the receive rate per `Process` call. The bulk chains use two whole frames (`BulkReceiveRingBytes`) | 256 bytes | the ring's bytes; a packet link has none |
| `ReceiveQueue(packets)` | the receive queue of a packet link | 4 packets | packets times the link's `MaxPacket`; a byte-stream link has none |
| `MaxReceive(bytes)` | the largest payload the stack receives; a byte-stream link's receive buffer holds one packet of this size | `MaxPayload` | the receive buffer of a byte-stream link |
| `SendQueue(packets)` | packets held for the link while it is busy (see [Send and receive](#send-and-receive)) | 0 where a stream link, or a packet link with `Ready()` and no bulk layer, allows it; otherwise 1 | the packets, each as large as the largest packet; none when 0 |
| `Concurrent()` | `Send` from another task, and the critical sections that guard the shared state (see [Concurrent](#concurrent-the-concurrent-option-and-the-concurrent-flag)) | off | no storage; the code of the sections, only in a concurrent chain |
| `StageQueue(packets)` | the staging ring that another task's `Send` fills; needs `Concurrent()` | 0, which gives no ring | `(packets + 1) * (MaxPayload + 3) + 4` bytes, rounded up to an even count |
| `Memory<Policy>()` | where the stack's buffers are kept: `Memory::Inside`, or `Memory::PinnedFromHeap<heap>` (see [Memory](#memory)); one step per stack | `Memory::Inside` | in the stack object, or in the heap with `PinnedFromHeap` |
| `CountDrops()` | the drop counters and `Drops()` (see [Drop counters](#drop-counters)) | off | 16 bytes: eight 16-bit counters |
| `HighWater()` | the highest fill of the receive ring and of the control queue, for a layer that reads them (see [Counters](#counters-usescounters-counted-and-highwater)) | off | 2 bytes |
| `PerProcess(packets)` | the most packets one `Process` call sends; with ports, each port sends up to this many | 8 | none |
| `Clock<&Fn>()` | the clock, a function returning microseconds as `uint32` | required when a block uses time | none |
| `OnReceive<&Fn>()` | the receive handler, `void(const VUB::Meta&, std::span<const uint8>)` | required | none |
| `WhileDown(policy)` | what the packets do while the connection is down: `VUB::Down::Wait` or `VUB::Down::Fail` (see [Link state](#link-state)) | `Wait` | none; `Fail` needs a link that reports its state or a layer that reports its peer |
| `TurnaroundUs(us)` | the turnaround time of a half-duplex hop: it starts no frame until the echo of its last frame has come back or this time has passed (see [half-duplex lines and echoes](#half-duplex-lines-and-echoes)) | 1000 us | 8 bytes per half-duplex hop, and its first send buffer when the hop has no transform |

The builder checks, with ports: a port needs an address above it and holds hop blocks only (a link, a framing, a transform, or a layer that
declares `hopLevel`); a chain has a link or ports, not both; ports are two to 16 of them; with ports, a transform and a framing go into a
port, not into the chain above them; a port's link takes the chain's largest packet after that port's transforms and framing, so the
payload, the layer headers, the address header and the port's own growths add up to it. The other checks: one link, the link last; a byte-stream link has one framing right above it, a packet link has none; a link has
traits with `Framed()` only when it is a packet link, `HalfDuplex()` or `FullDuplex()`, and a non-zero `MaxPacket(n)`; the packet built
from the payload, the headers and the growths fits the link's `MaxPacket`; the sizes and the handler are given; a block that uses time
has a clock. The lengths and indexes are 16-bit: a packet, a framed packet and a link's `MaxPacket` are at most 65535 bytes, and the
ring and the queues hold at most 65535 entries. Each rule is a compile error with its message. A link with `ReportsState()` must take `SetStateSink`, and `WhileDown(VUB::Down::Fail)` needs
something that can report the connection down. A link with both `SetReceiver` and `Poll` is a compile error (see [receiving from a link](#receiving-from-a-link)).

Options after a block: `LastIs<Block>()`, `LastOptions()` and `WithLastOptions(value)` read and replace the options of the last block.
A built-in block that has options after it (for example `.Reliable().Retries(3)`) is a method on the builder that checks `LastIs` and
calls `WithLastOptions`. A user block does not need this.

## Send and receive

`Send(payload, meta)` encodes at once: the payload goes through the layers and transforms, from the top down. With a send queue
(`SendQueue(n)`, n of one or more) the result is put in the queue. With no send queue, the default on a stream link and on a packet
link with `Ready()`, the result is given to the link in the call. A stream link keeps the framed packet until the link has taken all
of it, so `Send` returns `busy` while a framed packet is not complete, and `Process` writes the rest. A packet link with `Ready()` is
asked first: `Send` returns `busy` when `Ready()` is false, and nothing is taken. The check comes before the layers run, so a layer
does not count a packet that the link then refuses. A packet link without `Ready()` needs a queue: `SendQueue(1)` or more.
The state of a link that reports it is read by `Process`: with no send queue, a `Send` before the first `Process` that has seen the
link up is refused as while the link is down (`busy` under `Down::Wait`, `noConnection` under `Down::Fail`), and with a queue the
packet waits in it. So a program that opens a link runs `Process` once before its first `Send`.
`Process()` does the rest, in this order:

1. reads the clock (`Process` reads it, and so does `Feed` in a chain whose framing uses time, see below);
2. with a staging ring and a send queue (a concurrent chain), moves the staged packets into the send queue;
3. polls the link, when the link has `Poll` (see [receiving from a link](#receiving-from-a-link));
4. samples the link's state, when the link reports one or a layer reports its peer (see [Link state](#link-state));
5. takes the received bytes or packets from the receive ring or queue, and decodes them from the bottom up: framing, transforms and
   layers (each layer removes its header), then the handler;
6. calls every layer's `Process(now, outbox)`, which may queue packets of its own, or pass a packet up (see [passing a packet up](#passing-a-packet-up-from-process));
7. applies the change of the connection, when the link has a state;
8. with a staging ring and no send queue, moves the staged packets to the link in this call;
9. sends.

`Feed(byte)` (byte-stream link) and `FeedPacket(packet)` (packet link) are called from the receive interrupt. They store the data;
everything else runs in `Process`. A byte-stream link's receiver takes a run of bytes into the ring in one copy, and `Process` gives the
framing the runs of the ring (see [LengthPrefix](Framing/LengthPrefix)); a timed framing still takes each byte with its time. `Send` runs the chain at once, so it is called from the task that calls `Process`. On a chain built
with `Concurrent()` and `StageQueue(n)`, `Send` from another task stages the payload, and `Process` runs the chain. A concurrent chain
without `StageQueue(n)` has no staging ring, and its `Send` does not compile: the message says so.

A layer that the application sends through is reached with `HandleAt<I>()`, or with `Requests()` for the layer that declares
`requestsLayer` (see "Optional members" under "Writing a block"). The handle's send enters the blocks below its layer, and it returns a
refusal to the caller without counting it. On a chain built with `Concurrent()` the handle's send refuses with `notSupported`: a layer keeps
what the application gives it and sends from its own `Process`. A chain whose framing uses time stores the time of each byte in `Feed`, so the clock is read there too.

`Find<Block>()` returns the block of that type in the chain, for the settings that change at run time, such as the gap framing's baud
rate: `stack.Find<VUB::Gap>().SetBaud(19200)`. A chain without that block does not compile the call. A chain with two blocks of that type
is allowed, but `Find` does not compile for it: it cannot tell the two apart, and the message says so.

### Rings, queues and the shared parts

The storage of a stack is built from the shared parts of `Utilities`, and each ring or queue is in the access mode of the contexts that use it (see `Utilities/Buffer`):

- The receive ring of a byte-stream link is a `RingBuffer` in `singleWriter` mode: the receive interrupt (`Feed`) writes it, and `Process` reads it. It holds `ReceiveRing(bytes)` bytes, with one spare slot in its storage. A chain whose framing uses time keeps the time of each byte in a second array on the same index core, in the same mode.
- The receive queue of a packet link is a `PacketQueue` in `singleWriter` mode: `FeedPacket` writes it, and `Process` reads it.
- The control queue and the own queue are `PacketQueue`s in `callerLocked` mode. They are written and read by the main context, which is the one that calls `Send` and `Process`, so the caller serializes them. The staging queue of `StageQueue(n)` is `callerLocked` as well: another task's `Send` pushes into it inside the stack's critical section, and `Process` pops it inside its own.
- `DropFlagged` reads the queue's head once and writes its count once, at the end of the call. A push that completes before the call, or after it, is kept. A push during the call is not: the stack's contract keeps the control queue and the own queue in one context, so no push runs during their call, and a `callerLocked` queue has no lock that would hold one back.

Deadlines and timeouts are compared with the wrap-safe `Ticks` of `Utilities/Time`. The little-endian fields of the headers use `ByteConverter`, and the drop counters add with the saturating `AddDrops`.

## Receiving from a link

A link hands its received data to the stack in one of three ways. The stack has code only for the way its link uses:

- `SetReceiver(VUB::Receiver)`: the link receives in an interrupt or another thread. The stack gives the link a receiver in its
  constructor and a null receiver in its destructor, so the link does not feed a stack that is gone; a stack with such a link is not
  copyable. The link calls `receiver.Feed(bytes)` (a byte-stream link) or `receiver.FeedPacket(packet)` (a packet link) from its
  interrupt. A UART is this kind.
- `Poll(VUB::Receiver)`: the link reads on request. `Process` calls `Poll` first, ahead of taking the received bytes or packets, so
  what the link feeds is handled in the same `Process`. `Poll` must not block, and it feeds no more than `receiver.Room()`. A USB class
  or a TCP connection is this kind.
- Neither: the application feeds the stack itself, with `Feed(byte)` or `FeedPacket(packet)`, from the receive interrupt or ahead of
  `Process`. Such a link has no receiver and no code for one.

A link with both `SetReceiver` and `Poll` is a compile error: two writers would share the receive ring or queue.

`Room()` says how much the stack takes at the time of the call: the free bytes of the receive ring of a byte-stream link, or the free slots of the receive
queue of a packet link. A byte or a packet that does not fit is dropped and counted as `Feed` and `FeedPacket` count it (`ringFull`,
`queueFull`, `tooLong`). A receiver with no stack behind it, a default one or the one a destroyed stack left in its link, has no room
and drops what it is given.

The snippet below has an interrupt link and a polled link. The interrupt feeds one COBS frame, `02 01 00`, one byte at a time, and
`Process` hands up its packet. The polled link has three packets and its queue holds two, so the first `Process` polls two of them
and takes them at once, and the third waits for the next call. The sample is in the test of the wiki snippets, with its checks.

```cpp
// A byte-stream link that receives in an interrupt. The stack gives it a receiver, and the interrupt feeds the receiver a byte at a time.
struct UartLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(64).HalfDuplex().Starts(VUB::Initiator::Either);

	// The stack gives its receiver here, and takes it back with a null receiver when it is destroyed.
	void SetReceiver(VUB::Receiver value) {
		receiver = value;
	}

	Result<std::size_t> Write(std::span<const uint8> bytes) {
		return bytes.size();
	}

	// Called from the receive interrupt. A byte that the ring has no room for is dropped and counted under ringFull.
	void OnByte(uint8 byte) {
		receiver.Feed(std::span<const uint8>(&byte, 1));
	}

	VUB::Receiver receiver;
};


// A packet link that is polled. Poll feeds the packets it has while the receive queue has room for them.
struct PollLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex();

	// Called from Process, ahead of the stack taking its received packets. Room is the number of free slots of the receive queue.
	void Poll(VUB::Receiver receiver) {
		while (packetsWaiting > 0 && receiver.Room() > 0) {
			std::array<uint8, 2> packet = {0x01, 0x02};
			receiver.FeedPacket(packet);
			packetsWaiting--;
		}
	}

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}

	std::size_t packetsWaiting = 0;
};


std::size_t receivedCount = 0;


void OnReceived(const VUB::Meta&, std::span<const uint8>) {
	receivedCount++;
}


using Uart = VUB::Stack<+[] {
	return VUB::Builder()
		.Framing<VUB::Cobs>()
		.Link<UartLink>()
		.MaxPayload(32)
		.ReceiveRing(64)
		.OnReceive<&OnReceived>();
}>;


using Polled = VUB::Stack<+[] {
	return VUB::Builder()
		.Link<PollLink>()
		.MaxPayload(32)
		.ReceiveQueue(2)
		.OnReceive<&OnReceived>();
}>;


UartLink uartLink;
Uart uart(uartLink);
PollLink pollLink;
Polled polled(pollLink);
```

A chain whose link has neither member is the same size as a chain without the receiver. Measured with `sizeof` on g++ (x86-64), the
packet stack of the link with neither member is 656 bytes and the stream stack 952 bytes (`TestVubReceiver.cpp` checks both). The rows of
the [size table](#size) are measured by `Size.cmake`.

## Backpressure and order

A link may refuse data for a while: a USB class takes only part of a write, a transmitter is busy. The stack never drops an outgoing
packet for that reason.

- A byte-stream link's `Write` returns how many bytes it took. The stack keeps the rest of the framed packet and writes it on the next
  `Process`.
- A packet link's `Send` returns `ok` when it took the packet, and `busy` when it has no room for it. The stack keeps the packet and
  tries again on the next `Process`. Any other status is an error: the packet is dropped and counted as `sendError`.
- A layer's packet that the link refuses as busy (a keep-alive ping, a resend, an acknowledgement, a response sent from `Process`) goes
  before the next packet of the application. While the layer's send is held, the application's `Send` returns `busy`; `Process` clears
  the hold at its start, before the layers run, so the hold lasts one `Process` at most. A chain with no layer has no hold.
- `Process` keeps sending while the link accepts, up to `PerProcess` packets, so one call can move many packets. A packet that the
  framing or the link refuses with an error counts toward `PerProcess` as well, so a bulk layer that always has data cannot hold a call.
- `Send` and the layers' `Process` queue packets on the control lane, up to `SendQueue` packets. When the queue is full, `Send` returns
  `busy` and nothing is queued; the caller sends again. With no send queue (the default on a stream link and on a packet link with
  `Ready()`), the packet goes to the link in the call, and `busy` is returned, with nothing taken, while the link cannot take it.
- In a chain with a layer that reports its peer, a layer's own packets (from its `Process` or its outbox) have a second queue of the same
  size, the own lane. The outbox's `Send` returns `busy` when that queue is full, and the layer keeps the packet and sends it again on the
  next `Process`. Any other chain puts the layers' packets on the control lane.

Order: in a chain with a layer that reports its peer, the layers' own packets go first, on the own lane. Then the control packets from the
application go, and then the bulk packets. In any other chain the layers' packets are control packets, so control packets (from the
application and from the layers' `Process`) go ahead of bulk packets. A layer that makes bulk packets (`makesBulk`) is asked for its next
packet through `Next` only when the link is free and no control packet waits. The stack asks the layers in chain order and takes the first
one that has data. The packet from `Next` is complete at the layer's level: the layer added its own header, and the blocks below add theirs.
On a chain with an address block the pulled slot keeps the peer of a packet that a block below its producer refused as busy, so the
packet is offered again to the same peer; a chain without an address block keeps no peer byte.

## Link state

A link may report that it is up or down: a USB device when it is configured, a BLE link when it is connected. The link declares
`ReportsState()` in its traits and reports through the sink the stack gives it. A link that cannot tell is always up, and a chain that
cannot see a down has none of this: no record, no `LinkUp()`, no code.

A layer may also declare its peer down or up from `Process`, with `outbox.SetPeer(up)`, when it has a keep-alive of its own. The
stack treats it as a change of the connection. The keep-alive for a link that cannot report is [VUB::KeepAlive](Layer/KeepAlive).

A layer that declares `reportsPeer` must be the lowest layer of the chain: no other layer is below it, though transforms and the framing
may be. A chain holds one such layer. The builder refuses a reporting layer with another layer below it, with the message "a layer that
declares reportsPeer must be the lowest layer of the chain: it is a hop-level block, below every other layer", and a second reporting layer, with the message "two layers declare reportsPeer: the stack keeps one peer state, and a second layer would overwrite the first". The
reason for the first: the layer's pings go through the layers below it. Above a delivery layer such as [VUB::Reliable](Layer/Reliable),
the pings go through a layer that holds back sending while the connection is down, so after a lost first session neither end can send its
ping, and both wait. Below it, the pings go out, and the delivery layer sees only the application's packets. The reason for the second: the
stack keeps one peer state, and the last `SetPeer` in a `Process` would overwrite the first.

A layer that declares `usesLinkState` asks the physical link's state from `Process` with `outbox.LinkUp()`. On a link that does not report
its state the answer is always true. A chain whose layers do not ask is unchanged.

On a chain with an address block, the outbox also answers `outbox.LinkUp(peer)`: the state of the link that the peer's packets use. The
delivery layer takes each record's link from it in `Process`, so a record whose link is down sends nothing while the other records go on.
A chain with one link answers the state of that link for every peer. A chain with ports answers the state of the port that the peer's
route names, or whether any port is up when no route is known: a port samples and applies its own link state, and a link that goes down
clears the routes of its port. `LinkUp()` answers whether any port's link is up. A chain without an address block has no `LinkUp(peer)`.

- The connection is up when the link is up and no layer has declared the peer down. `LinkUp()` says so as of the last `Process`, and
  `LinkDowns()` counts the falls from up to down. Both exist only when the link reports or a layer reports its peer.
- The interrupt only records the report, and `Process` acts on it. A link that goes down and up between two calls of `Process` is still
  a down, and it is counted.
- On a change, `Process` does these, in this order: the framing's partial frame is reset (`Reset()`, when the framing has it); on a
  down, the bytes in the receive ring are discarded and counted under `linkDown`, and the frame being written is dropped (`Fail`) or
  starts again from its first byte (`Wait`); each layer with an `OnLink(up, now)` is told, in chain order. A chain with ports gives the
  layer `OnLink(port, up, now)` instead, so it can tell which port changed; a layer that takes only the form without the port is still
  told, and a one-link chain keeps that form.
- A peer that is down is not a link that is down. While the link is up and only the peer is down, the layers' own packets (from their
  `Process` or their outbox) still go out, so a layer can ping the peer and the peer can come back. The application's packets and the
  bulk packets wait. While the link is down, nothing goes out, the layers' packets included. Whole packets in the receive queue still go
  up in every case.
- A layer's own packets go ahead of the application's queued packets, in a chain with a layer that reports its peer. Any other chain has
  one queue for both, in the order they were queued.
- A frame that is partly written when the connection goes down starts again from its first byte, under `Wait` and under `Fail`. Under
  `Fail` an application's frame is dropped instead, and counted under `linkDown`; so is a layer's own frame while the link is down. A
  layer's own frame that starts again while only the peer is down goes on while the peer is down. Under `Wait`, while the peer is down, an
  application's frame is not sent: it waits, and goes from its first byte when the peer is up.
- `WhileDown` sets what happens to the packets waiting to be sent:
  - `Wait` (the default): they stay queued. `Send` queues until the queue is full, then returns `busy`, and the packets go in order
    after the connection is up. A layer's own packet waits the same way while the link is down. With no send queue, `Send` returns
    `busy` while the connection is down, and takes nothing. Under a requests layer on Reliable, the
    copies of its packets that wait when the connection returns are dropped, with the part of a frame that was written, since Reliable sends each packet that is still wanted (see
    [Requests](Layer/Requests#loss-restart-and-link-down)); the other packets keep their order.
  - `Fail`: the queued packets are dropped (counted under `linkDown` with `CountDrops()`), and `Send` returns `noConnection` while the
    connection is down. With no send queue the packets are not queued, so only `Send` changes: it returns `noConnection`. When the peer goes down, the application's queued packets are dropped and the layers' own packets are kept; when the link goes
    down, the layers' own packets are dropped too. A layer's own packet gets `noConnection` only while the link is down. A refused
    `Send` is not counted: the caller has the status.
- `WhileDown(VUB::Down::Fail)` needs something that can report the connection down: a link with `ReportsState()`, or a layer with
  `reportsPeer`. Otherwise it is a compile error.
- Cost. A chain with a layer that reports its peer has a second send queue for the layers' own packets, of `SendQueue(n) + 1` slots of
  the packet size, with its lengths, flags and indexes, and a link record when the link does not report. Measured with `sizeof` on the
  Cortex-M4 for one layer that reports its peer (the same layer type with `reportsPeer` cleared and set), on a packet link that does not
  report, with `MaxPayload(40)` and the default queues: `sizeof` is 756 bytes without the report and 996 with it, so 240 bytes; `text`
  adds 230 bytes and `bss` 240. The method and the other figures are on the [keep-alive page](Layer/KeepAlive#cost). A chain without a
  layer that reports its peer has no second queue, and its size does not change.

The test kit can take a line down and up, see the [test kit](TestKit/README).

## Ports, routes and forwarding

A chain with an address block may have two to sixteen ports in place of its link: `.Port<+[] { return VUB::Hop()...Link<T>(); }>()`, one
hop per link (design 2.3). The stack keeps one hop state per port, and the blocks above the address exist once. A packet for this node is
delivered; a packet for another node is forwarded to the ports the routes name.

Each port holds its own hop chain: its transforms, one framing on a stream link, and its link. A packet that leaves the node on a port
goes through that port's transforms and framing; a forwarded copy is encoded by the outgoing port's chain, so two ports may use different
transforms and framings. A packet that arrives on a port is de-framed by that port's framing, decoded by its transforms, and only then
read by the address block. The transforms and the framing of a port cost only that port, and a chain without ports keeps its own chain
unchanged.

The route table (`.Routes(n)`, `.RouteIdleMs(ms)`) is keyed by the sender's address. A route is learned from each arrival whose verdict is
`own`, `forward` or `ownAndForward`: the source's address takes the port the packet arrived on and the time. A fresh route stays on its
port: an arrival of the same source on another port neither moves the route nor refreshes its time, so a route moves only after
`RouteIdleMs` has passed without an arrival on its port, or when its port goes down (a port that goes down clears its routes). A
legitimate move therefore waits at most `RouteIdleMs`, and a moved peer's first packets may be dropped until its route is learned again,
since routes are learned from arrivals only. With `RouteIdleMs(0)` a route never goes idle, so it moves only when its port goes down.

A full route table learns a new source only into an idle entry. When no entry is idle the new source is not learned, and the replies to it
go out on every port that is up, as an unknown unicast does.

A forwarder lowers a received packet's count to at most its own `TtlStart` before the hop, then forwards it with one less, so a header
cannot buy more hops than the forwarder's configuration allows. A forwarded copy goes to the ports the destination's route names, or to
every port but the one it arrived on; a port that is down takes no copy under `Down::Fail` and takes it in its queue under `Down::Wait`.
The forwarding failures have their own counters, described under [drop counters](#drop-counters).

An own packet goes out on the ports that are up: a control packet on every up port, with each down port skipped and counted `linkDown`; an
application packet on its route's port, or on every up port when it has no route, is a broadcast or a mask. When no port of that set is up,
a control packet is skipped, and an application packet waits on port 0 under `Down::Wait` or is refused `noConnection` under `Down::Fail`.
The admission is all or nothing: when a port that would take a copy has no room, the send returns `busy` and nothing is queued.

The ports take turns: one cursor advances on each `Process`, the ports are drained from it in their order, and the egress starts there
too, so two busy ports do not always put the same port first. Each port sends at most `PerProcess` packets in one `Process`, so a node
with two ports sends up to twice `PerProcess`.

### The trust model

VUB has no authentication. A node that can send on a link can claim any source address, as on Modbus or a CAN bus: the address header
says who sent a packet and for whom, and nothing proves it. A product that needs authentication adds it in a layer above the address.

### Trees and loops

Forwarding assumes a tree: a packet goes to every port but the one it arrived on, so in a tree each node receives one copy. VUB has no
duplicate suppression; a loop in the wiring is a misconfiguration, not something the stack detects. The count bounds its traffic: every
forward lowers it, the forwarder clamps it to its own `TtlStart` first, and a packet at count 0 is delivered but not forwarded, so a
loop ends after at most `TtlStart` hops and only that end is counted, as `layerError`.

### Half-duplex lines and echoes

A half-duplex line, such as an RS-485 bus, returns every frame to the node that sent it. A hop on such a link keeps the packet it encoded
last, in the send buffer of its last step, and compares each de-framed packet with it before any decode. A packet equal to that
reference is the hop's own echo: it is dropped at the hop, with no count, since an echo is expected on the line. A forwarded copy is
encoded by the outgoing hop, so its echo is dropped by that hop too.

The hop starts no new frame while its last frame has no echo and its `TurnaroundUs(us)` has not passed, so the reference stays valid.
The wait ends with the echo or with the turnaround time; a silent line is not an error and is not counted. A late echo after the
turnaround is a packet like any other, and an addressed chain drops it as a loop (its source is this node). The echo code exists on a
half-duplex hop of an addressed chain (a bus) and on every port; a chain without an address keeps none.

## Flags

`VUB::Meta` has a `flags` field. The block that makes a packet sets it: the application through the `meta` argument of `Send`, a layer
in `Next`, a layer in `Process` through the outbox. Every block below the producer reads it through the `const VUB::Meta&` it is given:
the layers' `Add`, the transforms' `Encode` and `Decode`, and the framing's `Frame`. Links do not get it: a link carries bytes or
packets, not flags. `VUB::Meta::NoAcknowledgeFlag` is defined, and the delivery layer honours it: a packet with the flag has no sequence
number and is not acknowledged (see [VUB::Reliable](Layer/Reliable)).

## Drop counters

Every packet or byte the stack discards is counted under one reason, on a stack built with `CountDrops()`. `Drops()` returns a copy of the
counters. A stack without `CountDrops()` keeps no counter, no code counts, and `Drops()` is not a member: a call to it does not compile.
`Counters()` on such a stack gives zero drops.

| Field | A packet or byte dropped because |
|---|---|
| `ringFull` | the receive interrupt found the ring full (byte-stream link) |
| `queueFull` | the receive interrupt found the queue full (packet link) |
| `tooLong` | a frame or packet did not fit in the receive buffer (the packet of `MaxReceive` on a byte-stream link, the link's `MaxPacket` on a packet link) |
| `framingError` | the bytes did not form a frame, or the frame's checks failed |
| `transformError` | a transform's `Decode` returned an error, or its `Encode` failed for a packet with no caller (see below) |
| `layerError` | a layer's `Take` returned an error, or a layer's `Add` or `Next` failed for a packet with no caller, or a layer's packet from `Process` was too long, or a packet it passed up with `Deliver` was too long |
| `sendError` | the link or the framing refused a packet with an error other than `busy` |
| `linkDown` | a packet queued when the connection went down under `VUB::Down::Fail`, a byte of the receive ring that a down discarded, or a control packet skipped on a down port |

`Drops()` returns a `VUB::DropReport`: the drop counters above, with the forwarding counters beside them. A chain that cannot forward
reports zeros there, and the health reply's `StackCounters` keeps the drop counters alone.

| Forwarding counter | A forwarded copy dropped because |
|---|---|
| `forwardEncodeError` | a port's transforms refused the encode of a forwarded copy |
| `forwardTooLong` | the encoded packet is longer than the port's link takes |
| `forwardLinkDown` | the port was down under `Down::Fail`, so the copy was not queued |
| `forwardQueueFull` | the port's control queue was full |

A packet with no caller is one the stack makes itself: a bulk packet from a layer's `Next`, or a packet a layer sends from `Process`.
When such a packet is refused, it is counted. A packet the application passes to `Send` is different: `Send` returns the failure to the
caller (`messageTooLong`, or the status of the block that refused it), and nothing is counted. `Send` does not count a busy queue
either: it returns `busy` to the caller. A layer that gets `busy` from its outbox keeps the packet and sends it again. A busy refusal of a
packet with no caller is not counted either, under `layerError` or `transformError`, so a layer that waits for a busy block does not
raise the count.

The counters are 16-bit and stop at 65535.

A layer that declares `usesCounters` reads them with `Counters()`, with the two counts of Reliable (`resends` and `peerRestarts`, when the
Reliable is `Counted()`) and the high-water marks of the stack (`highWaterRing` and `highWaterControl`, when the chain is `HighWater()`).
`Counters()` returns a `VUB::StackCounters`, which holds these fields with the `drops` of `Drops()`. The marks are the highest fill of the
receive ring (on a packet link, of the receive queue) and of the control queue, and they stop at 255. See "Optional members" under
"Writing a block".

## Size

A block or an option that is not in the chain has no RAM. The buffers are sized at compile time from the chain: the packet size is the
payload plus the layer headers and transform growths, and the framed size adds the framing's growth. Storage that a chain does not use
(the ring of a packet link, the bulk slot of a chain without bulk layers, the send buffers of a chain with no layer or transform) is an
empty type. The code that works on the buffers is plain inline functions on spans and indexes, shared by every stack in one image.

The defaults take most of the RAM of a small chain: the receive queue holds `ReceiveQueue` packets of the link's `MaxPacket` bytes, and
the ring holds `ReceiveRing` bytes. A byte-stream link's receive buffer is the packet of `MaxReceive` (`MaxPayload` by default), not the
link's `MaxPacket`. A send queue is built when the chain needs one or asks for one with `SendQueue(n)`, and the drop counters of `CountDrops()` are
built only when a chain asks for them. A bootloader sets `ReceiveQueue(1)` or a smaller ring. The costs of the configurations on the target are in the table below.

### Measured configurations

Each row is one program built for a Cortex-M4 and a Cortex-M0+, minus its baseline. The costs are in bytes. Text is the flash of the
code and read-only data. RAM is the data and bss of the program. Every configuration has `MaxPayload(32)`, the default ring, and a link
with `MaxPacket(64)`. The queues are the defaults of the chain: no send queue on a stream link, and no drop counters unless the row says so.
The row with `SendQueue(4)` and `CountDrops()` is the same chain as the row above it with those two calls added.

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| (a) packet link only | 388 | 444 | 388 | 444 |
| (b) stream link, COBS | 504 | 352 | 524 | 352 |
| (c) (b) + CRC-16/MODBUS, default engine (bitwise) | 676 | 388 | 688 | 388 |
| (b) with CRC-16, nothing else | 676 | 388 | 688 | 388 |
| (b) with CRC-16, SendQueue(4) and CountDrops() | 888 | 560 | 1160 | 560 |
| (d) (b) + CRC-16/MODBUS, table engine named | 1180 | 388 | 1192 | 388 |
| (e) stream link, length prefix 1, CRC-8 bitwise | 604 | 400 | 616 | 400 |
| (f) stream link, gap framing, CRC-16 table | 2292 | 1444 | 2108 | 1444 |
| (g) (c) + VUB::Reliable (Retries 3, Window 4) | 3340 | 780 | 3876 | 780 |
| (h) (g) with the in-order option | 3616 | 920 | 4184 | 920 |
| (i) COBS, CRC-8, VUB::ReliableOf window 1, Retries 3 | 2796 | 572 | 3284 | 572 |
| (i) sessionless, COBS, CRC-8, VUB::ReliableOf window 1, Retries 3 | 1884 | 564 | 2272 | 564 |
| breakdown of (i): the same without VUB::ReliableOf | 656 | 388 | 660 | 388 |
| CompactStreamingProtocol<20, 4> (bootloader use) | 2036 | 1096 | 2080 | 1096 |
| (j) stream link, COBS, CRC-16/MODBUS (default engine), VUB::KeepAlive (default times) | 1400 | 456 | 1740 | 456 |
| (k) (g) + VUB::KeepAlive (default times) | 4192 | 808 | 4744 | 808 |

The stage 4 rows Z1 to Z7 (design 10.3) are measured against the baseline named in each row: Z1 against the same link with no address
(row (b) with CRC-16 and nothing else), Z2 against Z1, Z3 against Z2, Z4 against Z1 with width 1, Z5 against two single-link stacks of
the same links, Z6 against Z1, and Z7 against Z2. Z3's Reliable is `ReliableOf<40,1,true,4>`: the fourth argument matches Z2's
four-entry peer table. Z6 is block A of design 2.4, the polled master; its RAM is 8 bytes below Z1's because the user block has no idle
time and a smaller table than the built-in block. The rows are `ConfigZ.cpp` with `SIZE_Z=1` to `7`; Z5's baseline is
`BaselineTwoStream.cpp`, in the size folder.

| Stage 4 row | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| (Z1) one link, Address<1,1>, CRC-16/MODBUS over COBS | 424 | 68 | 412 | 68 |
| (Z2) Z1 + Ttl(), Broadcast(), Address<1,4>, Idle(60000) | 288 | 32 | 344 | 32 |
| (Z3) Z2 + ReliableOf<40,1,true,4> | 3040 | 676 | 3632 | 676 |
| (Z4) width 12, Address<12,1> | 124 | 108 | 120 | 108 |
| (Z5) two ports, Forward(), Ttl(), Routes(4), Learn() | 2696 | 924 | 3092 | 924 |
| (Z6) block A of design 2.4 | 88 | -8 | 72 | -8 |
| (Z7) gathered replies (Broadcastable, Gathered, ReplySlotUs) | 1364 | 48 | 1652 | 48 |

On Cortex-M0+, the text of rows (g), (i) and (k) can move by 4 bytes with the link order of two functions. The functions themselves keep
their sizes: the padding between two of them depends on the order the linker places them in.

Measured with `arm-none-eabi-g++.exe (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203` on Windows 11, through Git Bash,
with `Common/Protocols/VUB/.test/size/Size.cmake`.

The flags of each compile are `-std=c++23 -mcpu=cortex-m4 -mthumb -Os -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti
-Wall -Wextra -Werror`, with `-mfpu=fpv4-sp-d16 -mfloat-abi=hard` added to the Cortex-M4 compiles and link, and `-mcpu=cortex-m0plus`
alone for the M0+. Each program is linked with `-Wl,--gc-sections --specs=nano.specs
--specs=nosys.specs`, and `arm-none-eabi-size --format=berkeley` reads it. The include paths are the script's `shim` folder (a
stand-in for the VHAL umbrella header), the script's folder, `Common` and `Periphery`.

Each configuration is one file that defines the stack and `SizeRun`, compiled with the shared `SizeMain.cpp` (which has `main`). Both
include the shared `SizeWire.h`, which has the link classes, the clock and the handler. `SizeRun` sends a 32-byte payload, processes,
feeds back what the link wrote (the bytes one by one on a stream link, the packet on a packet link), and processes again.

The reliable rows (g), (h), (i) and (k) call `SetSession` on their reliable layer with the boot value `0x1234` ahead of the first send, since
`Send` returns `noInit` until then. Their `SizeRun` calls `SizeRunReliable` instead of `SizeRunStream`. The first `Send` after the session
is set returns `busy` and starts the session, so the run sends again in each round until a `Send` queues the payload. The rounds take
turns with the wire, processing and then feeding back the bytes that are not fed, and the run ends in a round that puts no byte on the wire.
On the host, each of the four programs hands the whole 32-byte payload to the handler (528 bytes, the sum of its bytes).

The baseline makes the same calls with no VUB: `BaselineStream.cpp` writes the payload to a stream link and hands the bytes it took to
the handler, and `BaselinePacket.cpp` sends the payload on a packet link and hands the packet to the handler. Each baseline has the same
link class, clock, handler and fill of the payload as the configurations. Both baselines measure, for Cortex-M4, text 552 bytes and data
plus bss 180 bytes (data 8, bss 172), and for Cortex-M0+, text 568 bytes and data plus bss 180 bytes.

To run it, from the repository root:

```bash
./test.cmd VUB -L size -V
```

The test prints the table, then the toolchain and the baseline sizes. It needs `arm-none-eabi-g++` (GCC 14 or newer) and
`arm-none-eabi-size` on the PATH, or `ARM_CXX` and `ARM_SIZE` set to other tools. Without the toolchain it prints `VHAL_SKIP:` and the
test is skipped. It fails when a program does not build. The
build output goes to a temporary folder outside the repository.

#### Against CompactStreamingProtocol

`CompactStreamingProtocol<20, 4>` is the bootloader's protocol (`Common/Utilities/Bootloader/Communication/BLECommunication.h`). Its row
is the bootloader's use of it: the four callbacks the bootloader passes (transmit, data received, stream complete and receive reset),
with bodies of the same kind, a packet link, and a 32-byte payload, against the packet baseline. The probe runs one protocol object as
both ends. `SizeRun` sends the payload, then feeds the wire back to the protocol and processes it, again and again, until no byte is left on
the wire that has not been fed. Every fragment and every acknowledgement goes through the wire, so the message completes and the handler runs. Its caveats:

- The protocol cuts a message into fragments of 16 bytes (a 20-byte packet less a 3-byte header and a CRC byte). The 32-byte payload is
  two fragments. VUB sends one packet of 32 bytes. Cutting large messages into fragments is the large-data part of VUB, which is not built, and the VUB
  rows here have none of it.
- The probe stubs the System port functions the protocol reaches: `GetMs` returns the probe tick, and `CriticalSection` and `Abort`
  are empty. The bootloader's own implementations are not counted.
- The protocol's callbacks are `Callback::Function` members, which store the callable inline and never allocate, and the row includes their code.
- Configuration (i) is over a byte-stream link with COBS, and the protocol's row is over a packet link, as on BLE. Both baselines have
  the same size, so the difference between the rows is the protocol and the stack, not the baseline.
- Configuration (i) uses the default ring of 256 bytes. The protocol's ring is 80 bytes. A bootloader that sets `ReceiveRing` smaller
  is not measured here.

Against the protocol, configuration (i) is 760 bytes larger in text on the M4 (2796 against 2036) and 1204 bytes larger on the M0+
(3284 against 2080). Its RAM is 524 bytes smaller on the M4 (572 against 1096) and on the M0+ (572 against 1096). A stack with the
protocol's properties is meant to be no larger than the protocol on the same target, so configuration (i) does not meet that goal in text. The sessionless row is the same stack built with `Sessionless()`, which drops the sync, the boot value, the resync requests and the tags. On the M4 it is 1884 bytes of text, 152 bytes below the protocol, and its RAM is 564 bytes, 532 below it. On the M0+ it is 2272 bytes of text, 192 above the protocol, and its RAM is 564 bytes, 532 below it.
The breakdown row shows where the text goes: without `VUB::ReliableOf`, configuration (i) is 656 bytes of text on the M4, and the layer
adds 2140 bytes. The layer carries what the protocol does not: sequence numbers with sessions and a sync, a window, the owed
acknowledgements, retries with timeouts, and outcome reporting (see [VUB::Reliable](Layer/Reliable)). The measurement gives the size of
the layer as a whole; it does not split the layer's code further.

## Writing a block

A user block is a type that satisfies the concept of its kind. The example is a transform that appends the sum of the packet, one byte.
It is checked with the test kit's contract check ahead of its use in a chain:

```cpp
// A transform that appends one byte: the sum of the packet modulo 256. A packet whose sum does not match is refused.
struct SumCheck {
	static constexpr std::size_t growth = 1;
	static constexpr uint32 fingerprint = 0x53554D31;

	Result<std::size_t> Encode(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size() + growth) {
			return ResultStatus::invalidParameter;
		}

		uint8 sum = 0;
		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
			sum = static_cast<uint8>(sum + in[index]);
		}

		out[in.size()] = sum;
		return in.size() + growth;
	}

	Result<std::size_t> Decode(const VUB::Meta&, std::span<uint8> packet) {
		if (packet.empty()) {
			return ResultStatus::invalidData;
		}

		std::size_t body = packet.size() - 1;
		uint8 sum = 0;
		for (std::size_t index = 0; index < body; index++) {
			sum = static_cast<uint8>(sum + packet[index]);
		}

		if (sum != packet[body]) {
			return ResultStatus::checksumError;
		}

		return body;
	}
};
```

The block is used like a built-in one. The link of the board is a packet link: it sends a whole packet, or reports `busy`.

```cpp
// The packet link of the board: it sends a whole packet, or reports busy when its transmitter has no room.
struct BoardLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex();

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}
};

void OnPacket(const VUB::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

using Board = VUB::Stack<+[] {
	return VUB::Builder()
		.Transform<SumCheck>()
		.Link<BoardLink>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>();
}>;

BoardLink boardLink;
Board board(boardLink);

void BoardSend() {
	std::array<uint8, 3> hello = {1, 2, 3};
	board.Send(std::span<const uint8>(hello.data(), hello.size()));
	board.Process();
}
```

Run the block's contract check ahead of putting it into a chain (see the [test kit](TestKit/README)):

```cpp
bool CheckContract() {
	SumCheck sumCheck;
	bool passes = VUB::CheckTransform(sumCheck, 7, 500, 32);
	return passes;
}
```

A block that uses time declares `usesTime = true` and gets the clock from `Process`. A layer that makes bulk packets declares
`makesBulk = true` and implements `Next`; a layer that makes none does not implement `Next`.

The receive interrupt of a packet link calls `board.FeedPacket(packet)`; a byte-stream link calls `board.Feed(byte)` for each byte.

### Link state, Reset and OnLink

A link that reports its state declares `ReportsState()` in its traits, and keeps the sink the stack gives it in `SetStateSink`. The stack
gives the sink when it is built, and the link reports its current state through it at once. `Report` only records the state, so the
interrupt may call it. The stack gives back a null sink when it is destroyed.

```cpp
// A packet link that reports its state, as a USB device does. The stack gives its sink here; the interrupt reports the connection.
struct UsbLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex().ReportsState();

	// The stack gives its sink here, and the link reports its current state through it at once.
	void SetStateSink(VUB::StateSink value) {
		sink = value;
		sink.Report(configured);
	}

	// Called from the interrupt when the host configures or unconfigures the device. Report only records the state.
	void OnConfigured(bool value) {
		configured = value;
		sink.Report(value);
	}

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}

	VUB::StateSink sink;
	bool configured = false;
};


using Usb = VUB::Stack<+[] {
	return VUB::Builder()
		.Link<UsbLink>()
		.MaxPayload(32)
		.WhileDown(VUB::Down::Fail)
		.OnReceive<&OnPacket>();
}>;
```

A framing that keeps a partial frame declares `Reset()`. The stack calls it on each change of the connection, so the first frame after a
change starts clean. This framing ends a frame at a newline byte, `0x0A`:

```cpp
// A framing that ends a frame at a newline byte, 0x0A. Growth is 1: the newline. A frame longer than 32 bytes is too long.
struct LineFraming {
	static constexpr bool usesTime = false;


	static constexpr std::size_t Growth(std::size_t length) {
		return length + 1;
	}


	Result<std::size_t> Frame(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (in.size() + 1 > out.size()) {
			return ResultStatus::messageTooLong;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		out[in.size()] = 0x0A;
		return in.size() + 1;
	}


	VUB::FrameStatus Push(uint8 byte, std::span<uint8> out, std::size_t& length) {
		if (byte != 0x0A) {
			if (count < body.size()) {
				body[count] = byte;
			}

			count++;
			return VUB::FrameStatus::pending;
		}

		std::size_t frame = count;
		count = 0;
		if (frame == 0) {
			return VUB::FrameStatus::pending;
		}

		if (frame > body.size() || frame > out.size()) {
			return VUB::FrameStatus::tooLong;
		}

		for (std::size_t index = 0; index < frame; index++) {
			out[index] = body[index];
		}

		length = frame;
		return VUB::FrameStatus::packet;
	}


	// Drops the partial frame. The stack calls it when the link goes up or down, if the framing has it.
	void Reset() {
		count = 0;
	}


	std::array<uint8, 32> body{};
	std::size_t count = 0;
};
```

A layer with `OnLink(bool up, uint32 now)` is told of each change of the connection, in chain order, from `Process`. A layer of a chain
with ports takes `OnLink(uint8 port, bool up, uint32 now)` instead, so it names the port that changed; a layer that takes only the form
without the port is still told, with no port. A layer that
declares `reportsPeer = true` may declare its peer down or up from its `Process`, with `outbox.SetPeer(up)`. The stack applies it after
the layers have run, as a change of the connection. This layer declares its peer down when nothing has been heard for 1000
microseconds:

```cpp
// A layer that declares its peer down when nothing has been heard from it for 1000 microseconds. It is told of each change of the connection.
struct PeerWatch {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x50575431;
	static constexpr bool usesTime = true;
	static constexpr bool makesBulk = false;
	static constexpr bool reportsPeer = true;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32 nowUs, const VUB::Outbox& outbox) {
		outbox.SetPeer(nowUs - heardUs < 1000);
	}


	// Called when a packet from the peer arrives.
	void Heard(uint32 nowUs) {
		heardUs = nowUs;
	}


	void OnLink(bool up, uint32 nowUs) {
		linkUp = up;
		changedUs = nowUs;
	}


	uint32 heardUs = 0;
	uint32 changedUs = 0;
	bool linkUp = false;
};


inline uint32 Now() {
	return 0;
}


using Watched = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<PeerWatch>()
		.Link<VUB::PacketEnd<64, 512>>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>()
		.Clock<&Now>();
}>;
```

### Passing a packet up from Process

A layer that holds packets, for in-order delivery, releases them from `Process` with `outbox.Deliver(packet)`. The packet is the one the
layer would pass up: its header removed, as its `Take` left it. It goes through the blocks above the layer, as a packet the layer has
taken, and reaches the receive handler once. A block above that refuses it counts the drop as it counts a received packet.
`Deliver` is for `Process`; `Take` passes a packet up by returning it. A layer that calls `Deliver` declares `passesUp = true`. A chain
whose layers do not declare it has no code for it.

The packet is copied into the receive buffer, since the blocks above decode in place. It must fit the link's `MaxPacket`: a longer one
is refused with `messageTooLong` and counted under `layerError`. A layer that did not declare `passesUp` gets `notSupported` from
`Deliver`, and nothing goes up.

This layer holds one early packet. Each packet starts with a sequence byte, then the payload, so the packet with sequence 1 and payload
0x11 is `01 11` on the wire:

```cpp
// A layer that delivers in order. Each packet starts with a sequence number, one byte. A packet that comes early is held, and Process
// passes it up when the gap has filled. The layer holds one packet, for brevity.
struct InOrder {
	static constexpr std::size_t header = 1;
	static constexpr uint32 fingerprint = 0x494F5231;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool passesUp = true;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size() + header) {
			return ResultStatus::invalidParameter;
		}

		out[0] = sequence;
		sequence++;
		for (std::size_t index = 0; index < in.size(); index++) {
			out[header + index] = in[index];
		}

		return in.size() + header;
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8> packet) {
		if (packet.empty()) {
			return ResultStatus::invalidData;
		}

		if (packet[0] == expected) {
			expected++;
			return VUB::Taken{header, true};
		}

		if (held || packet.size() - header > heldBody.size()) {
			return ResultStatus::busy;
		}

		heldLength = packet.size() - header;
		for (std::size_t index = 0; index < heldLength; index++) {
			heldBody[index] = packet[header + index];
		}

		heldNumber = packet[0];
		held = true;
		return VUB::Taken{header, false};
	}


	void Process(uint32, const VUB::Outbox& outbox) {
		if (held && heldNumber == expected) {
			held = false;
			expected++;
			(void)outbox.Deliver(std::span<const uint8>(heldBody.data(), heldLength));
		}
	}


	uint8 sequence = 0;
	uint8 expected = 0;
	bool held = false;
	uint8 heldNumber = 0;
	std::size_t heldLength = 0;
	std::array<uint8, 8> heldBody{};
};


// The payloads the handler got, in order.
inline std::array<uint8, 4> delivered{};
inline std::size_t deliveredCount = 0;


void OnInOrder(const VUB::Meta&, std::span<const uint8> payload) {
	if (deliveredCount < delivered.size() && !payload.empty()) {
		delivered[deliveredCount] = payload[0];
	}

	deliveredCount++;
}


// A packet link. The interrupt gives it packets with FeedPacket.
struct InOrderLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex();

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}
};


using InOrderStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<InOrder>()
		.Link<InOrderLink>()
		.MaxPayload(8)
		.ReceiveQueue(4)
		.OnReceive<&OnInOrder>();
}>;


void InOrderSample() {
	InOrderLink link;
	InOrderStack stack(link);
	std::array<uint8, 2> early = {0x01, 0x11};
	std::array<uint8, 2> first = {0x00, 0x10};
	stack.FeedPacket(early);
	stack.FeedPacket(first);
	stack.Process();
}
```

Packet 0 is taken and reaches the handler at once. Packet 1 was held, and `Process` releases it after packet 0, so the handler gets `0x10`,
then `0x11`. A second early packet, while one is held, is refused by `Take` with `busy`, which counts it under `layerError`. The release
of a held packet counts nothing; a block above that refuses it counts its own drop.

Measured: the text of a probe of the test kit's chains, none of which has a `passesUp` layer, is 26 bytes smaller than the same chains on a stack with the passesUp support. The probe was built with `arm-none-eabi-g++.exe (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203`, `-Os`, Cortex-M4, and sized with `arm-none-eabi-size`.

### Options

A block given options takes them as a value: `.Layer<T>(options)`, `.Transform<T>(options)` and `.Framing<T>(options)` pass the
value. A block that declares `Configured` takes them as template arguments, and any other block takes them in its constructor. The
two ways are below, after the example of the constructor.

A block can take its options flat, as methods right after it. It declares a member template `Step` that derives from the builder
it is given. The `Layer`, `Transform` and `Framing` calls of the block then return the Step, so the option methods follow the block
and the chain goes on with every builder method. Each option method reads the options with `LastOptions()`, changes one field and
returns the Step over `WithLastOptions(...)`. A block with a Step names its options `Options`; a block with `Configured` needs no
constructor for them, and any other block has a constructor that takes them. A call with no options gives it `Options{}`. The option methods exist only on the Step, so after any other block they do not
compile.

```cpp
// A transform that XORs each byte with a key. Its options give the key, and its Step gives the key as a method right after it.
struct XorKey {
	struct Options {
		uint8 key = 0;
	};


	template<typename Builder>
	struct Step : Builder {
		explicit constexpr Step(const Builder& base) : Builder(base) {
		}

		constexpr Step Key(uint8 value) const {
			Options options = this->LastOptions();
			options.key = value;
			return Step(this->WithLastOptions(options));
		}
	};

	static constexpr std::size_t growth = 0;
	static constexpr uint32 fingerprint = 0x584B4559;

	uint8 key = 0;

	XorKey() = default;

	explicit XorKey(const Options& options) : key(options.key) {
	}

	Result<std::size_t> Encode(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = static_cast<uint8>(in[index] ^ key);
		}

		return in.size();
	}

	Result<std::size_t> Decode(const VUB::Meta&, std::span<uint8> packet) {
		for (std::size_t index = 0; index < packet.size(); index++) {
			packet[index] = static_cast<uint8>(packet[index] ^ key);
		}

		return packet.size();
	}
};

using Board = VUB::Stack<+[] {
	return VUB::Builder()
		.Transform<XorKey>().Key(0x5A)
		.Link<BoardLink>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>();
}>;
```

`Key(0x5A)` sets the key of the transform. A transform without `.Key(...)` gets key 0, and `.Transform<XorKey>(XorKey::Options{0x5A})`
gives the same key as a value.

#### Two ways to take options

The stack builds each block in one of two ways, and a block declares which one it takes:

- A block that declares `template<Options value> using Configured = ...;` takes its options as template arguments. The stack stores
  `Block::Configured<value>`, default-constructed, with the options of its chain entry. Every option is a constant of the stored block, so
  `if constexpr` removes the code of a feature that the value turns off, and the options take no RAM. The built-in blocks with options
  (`VUB::Reliable`, `VUB::KeepAlive` and `VUB::Gap`) take them this way. Use it when the chain fixes the options, which is the usual case
  for a block of a board's chain.
- A block without `Configured` is built from its options with its constructor, when the stack is built. The options are values, and the
  block keeps them at run time, so a feature that is off still has its code. Use it when the block needs a value that is not a constant
  (for example a pointer to an object of the program that is not known until run time), or when the block is kept by a program that does
  not give it to a stack. A user block without `Configured` keeps working as it did.

The options of a `Configured` block are a structural type: its members are integers, `bool` values and function pointers, public, with
default values. The option methods of the block (its Step) read and write the options the same way in both cases.

The example below is `XorKey` with the key as a template argument. Its option method is the same; the key is a constant of the stored
transform.

```cpp
// A transform that XORs each byte with a key given as a template argument. The stack stores it as Configured, so the key is a constant
// of the stored transform.
struct XorKeyOptions {
	uint8 key = 0;
};


template<XorKeyOptions Value = XorKeyOptions{}>
struct XorKeyOf {
	using Options = XorKeyOptions;

	template<Options value>
	using Configured = XorKeyOf<value>;

	template<typename Builder>
	struct Step : Builder {
		explicit constexpr Step(const Builder& base) : Builder(base) {
		}

		constexpr Step Key(uint8 value) const {
			Options options = this->LastOptions();
			options.key = value;
			return Step(this->WithLastOptions(options));
		}
	};

	static constexpr std::size_t growth = 0;
	static constexpr uint32 fingerprint = 0x584B4559;
	static constexpr uint8 key = Value.key;

	Result<std::size_t> Encode(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = static_cast<uint8>(in[index] ^ key);
		}

		return in.size();
	}

	Result<std::size_t> Decode(const VUB::Meta&, std::span<uint8> packet) {
		for (std::size_t index = 0; index < packet.size(); index++) {
			packet[index] = static_cast<uint8>(packet[index] ^ key);
		}

		return packet.size();
	}
};

using ConfiguredBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Transform<XorKeyOf<>>().Key(0x5A)
		.Link<BoardLink>()
		.MaxPayload(32)
		.OnReceive<&OnPacket>();
}>;
```

### Optional members

A layer declares these members to use a feature of the stack. Each one is off when the layer does not declare it, and then the stack
builds no code and keeps no RAM for it. The snippets of this section are compiled by the wiki test (`TestVubWikiExamples.cpp`). They
use these three definitions, a packet link that takes every packet at once, its handler and its clock:

```cpp
struct OptionalLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex();

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}
};

void OptionalPacket(const VUB::Meta&, std::span<const uint8> payload) {
	(void)payload;
}

uint32 OptionalNow() {
	return 0;
}
```

#### Sending from the application: Handle and requestsLayer

A layer that the application sends through declares a nested type `Handle`, constructible from the layer and an `Outbox`. The stack
builds the outbox with `LayerOutbox<I>()`: its send enters the blocks below the layer at index `I`, from the caller's context, and it
does not run the layer's own `Add`, so a layer with a header writes the header in its handle. A refusal (`busy`, `messageTooLong`,
`noConnection`) goes back to the caller and is not counted as a drop. The outbox is for a stack that is not concurrent: `LayerOutbox<I>()`
is a compile error on a chain built with `Concurrent()` (the message begins "LayerOutbox is for a stack that is not concurrent"), because
its send takes the control queue from the caller's context while `Process` uses that queue without a lock. `HandleAt<I>()` gives the handle
of the layer at `I`, and `Requests()` gives the handle of the first layer that declares `static constexpr bool requestsLayer = true`. On a
chain built with `Concurrent()` the handle still exists, and its send refuses with `notSupported`: the layer sends from its own `Process`. A chain without such a layer
does not compile where `Requests()` is called.

On an addressed chain, `Requests/Addressed.h` has a standalone wrapper, `AddressedRequests`, that turns a `Target` into the peer index the
layer's handle takes. It stays out of a chain without an address: such a chain does not include the header and pays nothing for it. The
stack's `Requests()` returns the layer's own handle, which takes peer indices.

```cpp
// The relay: a layer without a header, so its handle sends the payload as it is. The handle is the relay's requests handle.
struct Relay {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x52454C59;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool requestsLayer = true;

	struct Handle {
		Handle(Relay& owner, VUB::Outbox sender) : layer(owner), outbox(sender) {
		}

		ResultStatus Send(std::span<const uint8> payload) const {
			return outbox.Send(payload);
		}

		Relay& layer;
		VUB::Outbox outbox;
	};

	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}

	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}

	void Process(uint32, const VUB::Outbox&) {
	}
};

using RelayBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<Relay>()
		.Link<OptionalLink>()
		.MaxPayload(32)
		.OnReceive<&OptionalPacket>()
		.Clock<&OptionalNow>();
}>;

void SendThroughRelay(RelayBoard& board) {
	std::array<uint8, 2> hello = {1, 2};
	board.Requests().Send(std::span<const uint8>(hello.data(), hello.size()));
	board.Process();
}
```

#### The owner of the layer below: wantsOwner

A layer that declares `static constexpr bool wantsOwner = true` sits directly above a `VUB::Reliable`. The builder gives Reliable two
static functions of the layer: `static void DeliveryOutcome(const VUB::Outcome&)`, called for each outcome, and
`static void DeliveryRestart(void*, uint8)`, called when the peer restarts with the index of its record (0 without an address block). The stack stores the address of the layer in Reliable when it is
built, so `Outcome::owner` and the argument of the restart are that address, and two stacks in one program do not share a handler. The
stack must therefore stay where it was built: the address is taken at construction, and a copy or a move of the stack would leave the
owner pointing at the old one.
A layer above with `wantsOwner` takes both handlers, so the application's `OnOutcome` and `OnRestart` on that Reliable do not compile.
`OnRestartOwner<&Fn>()` is the restart with the owner pointer for a Reliable with no such layer above it; there the owner is null.

A layer above with `wantsOwner` may also declare `static bool DeliveryWanted(void* owner, uint8 peer, std::span<const uint8> payload)`. Reliable asks
it before a data packet is sent again: when the answer is no, the packet is not sent, and its outcome is `operationCancelled`. The Reliable
layer's outcomes list has the rule. The first send of a packet is not asked about, and with no `DeliveryWanted` above, Reliable has no
check and no code for it.

A layer that works with and without an owner below it declares `static constexpr bool ownerOptional = true`, so a block below that takes
no owner (a framing, a link) is no compile error. It reads what is below it through an options member `bool ownerBelow = false`: the
builder sets it to true when the block below takes the owner, so the layer knows at compile time whether its outcomes exist. A layer
without `ownerOptional` above a block that takes no owner does not compile.

```cpp
// A layer above Reliable that counts the outcomes of its packets and the restarts, through its owner pointer.
struct Owned {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x4F574E31;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool wantsOwner = true;
	static constexpr bool requestsLayer = true;

	struct Handle {
		Handle(Owned& owner, VUB::Outbox sender) : layer(owner), outbox(sender) {
		}

		ResultStatus Send(std::span<const uint8> payload) const {
			return outbox.Send(payload);
		}

		Owned& layer;
		VUB::Outbox outbox;
	};

	static void DeliveryOutcome(const VUB::Outcome& outcome) {
		Owned* self = static_cast<Owned*>(outcome.owner);
		if (outcome.status == ResultStatus::ok) {
			self->acknowledged++;
		}
	}

	static void DeliveryRestart(void* owner, uint8) {
		static_cast<Owned*>(owner)->restarts++;
	}

	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}

	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}

	void Process(uint32, const VUB::Outbox&) {
	}

	uint32 acknowledged = 0;
	uint32 restarts = 0;
};

using OwnedBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<Owned>()
		.Layer<VUB::Reliable>().Retries(3).TimeoutMs(200).PayloadBytes(32)
		.Link<OptionalLink>()
		.MaxPayload(32)
		.OnReceive<&OptionalPacket>()
		.Clock<&OptionalNow>();
}>;
```

#### The largest packet: largestPacket

A layer that sends packets of at most `N` bytes to the layer below declares `static constexpr std::size_t largestPacket = N`. Reliable
exposes its capacity as `payloadCapacity`. When a layer declares `largestPacket` and a Reliable lies below it, the builder requires
`largestPacket <= payloadCapacity`, and the message shows `largestPacket`: that is the `PayloadCapacity` to give `VUB::ReliableOf`. Blocks
between the layer and the Reliable count too: a CRC transform in between adds its growth, so the packet that reaches Reliable is the
`largestPacket` plus that growth, and the message shows that packet.

```cpp
// A layer whose packets are at most 40 bytes. Over Reliable it needs a payload capacity of 40, so the Reliable is ReliableOf<40, 4>.
struct Bulky {
	static constexpr std::size_t header = 0;
	static constexpr std::size_t largestPacket = 40;
	static constexpr uint32 fingerprint = 0x42554C4B;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;

	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}

	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}

	void Process(uint32, const VUB::Outbox&) {
	}
};

using BulkyBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<Bulky>()
		.Layer<VUB::ReliableOf<40, 4>>()
		.Link<OptionalLink>()
		.MaxPayload(40)
		.OnReceive<&OptionalPacket>()
		.Clock<&OptionalNow>();
}>;
```

#### Counters: usesCounters, Counted and HighWater

A layer that reads the stack's counters declares `static constexpr bool usesCounters = true` and takes `const VUB::CountingOutbox&` in
`Process`. Its `Counters()` returns a `VUB::StackCounters`: the drop counters (`drops`), Reliable's resends and peer restarts (`resends`
and `peerRestarts`), and the highest fill of the receive ring and of the control queue (`highWaterRing` and `highWaterControl`, saturating
at 255). Reliable keeps its two counts when the layer is `Counted()`, which is 4 bytes of RAM, and the stack keeps its marks when the
chain is `HighWater()`, which is 2 bytes. A part that is off reads zero. The layers above a layer are processed first, so the counts a
layer reads in its `Process` are those of the previous call.

```cpp
// A layer that keeps the resends of the Reliable layer below it and the highest control queue fill.
struct Watch {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x57415443;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool usesCounters = true;

	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}

	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}

	void Process(uint32, const VUB::CountingOutbox& outbox) {
		VUB::StackCounters counters = outbox.Counters();
		resends = counters.resends;
		queueHighWater = counters.highWaterControl;
	}

	uint16 resends = 0;
	uint8 queueHighWater = 0;
};

using WatchedBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<Watch>()
		.Layer<VUB::ReliableOf<32, 4>>().Counted()
		.Link<OptionalLink>()
		.MaxPayload(32)
		.OnReceive<&OptionalPacket>()
		.Clock<&OptionalNow>()
		.HighWater();
}>;
```

A layer that sends these counters on, such as a requests layer with `AnswerHealth`, declares `static constexpr bool needsCounters = true`. The stack then refuses the chain unless it is `CountDrops()` and `HighWater()`, and, when the block below takes the owner (Reliable), unless that block is `Counted()`. The layer's own `Counted()` is a rule of the layer itself: its refusals, late replies and lost events are the counts the reply carries.

#### Concurrent: the Concurrent option and the concurrent flag

`Concurrent()` on the builder lets the application send from another task while `Process` runs, with `StageQueue(n)` for the staging
ring. The send from that task copies the payload into a staging ring, under a short critical section (`System::CriticalSection`), and
returns. `Process` moves the staged packets on at its start, in its own context, oldest first: to the send queue, or to the link in the
call on a stack with no send queue. Then it runs as it does on any stack. Only the short pushes and pops of
the staging ring are in a critical section; the receive handlers, the links and the layers' `Process` run outside any section.

`Send` on a concurrent stack returns `ok` when the payload is staged, so the encode and the queueing happen in `Process`, and a refusal
there is counted in `Drops()` and is not returned to the sender. It returns `busy` when the staging ring is full, and the payload is not
taken: the sender sends it again. `messageTooLong` and `noConnection` (under `Fail`) are returned at once, as on any stack.

`StageQueue(packets)` sets the size of the staging ring. It is 0 by default: a concurrent stack without `StageQueue(n)` has no staging ring
and no code for one, its layers still get the concurrent flag, and its `Send` does not compile. The ring takes the largest payload
(`MaxPayload`) per packet, so its RAM is `(packets + 1) * (MaxPayload() + 3) + 4` bytes, rounded up to an even count. A stack without
`Concurrent()` has no staging ring, and no code for it. On a chain with an address block the ring also keeps one byte per staged slot
for the peer the send named, so a staged packet reaches its own peer after `Process` moves it on; a chain without an address block
keeps no peer byte.

A layer that guards its own shared state the same way declares an options member `bool concurrent = false`, with a `Step` and
`Configured` (see Two ways to take options). The stack sets the member from `Concurrent()`, and the layer reads it as a constant:
`static constexpr bool concurrent = Value.concurrent`. A chain without `Concurrent()` builds no section, and a layer with no `concurrent`
member is given nothing.

```cpp
// A layer whose shared count changes in a critical section when the stack is concurrent. Its options carry the flag.
struct GuardOptions {
	bool concurrent = false;
};

template<GuardOptions Value = GuardOptions{}>
struct Guarded {
	using Options = GuardOptions;

	template<Options value>
	using Configured = Guarded<value>;

	template<typename Builder>
	struct Step : Builder {
		explicit constexpr Step(const Builder& base) : Builder(base) {
		}
	};

	static constexpr bool concurrent = Value.concurrent;
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x47554152;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;

	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}

	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}

	void Process(uint32, const VUB::Outbox&) {
	}

	// Called from an application task. The count changes inside a critical section when the stack is concurrent.
	void Increment() {
		if constexpr (concurrent) {
			System::CriticalSection(true);
		}

		count++;
		if constexpr (concurrent) {
			System::CriticalSection(false);
		}
	}

	uint32 count = 0;
};

using GuardedBoard = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<Guarded<>>()
		.Link<OptionalLink>()
		.MaxPayload(8)
		.OnReceive<&OptionalPacket>()
		.Clock<&OptionalNow>()
		.Concurrent();
}>;
```

## Memory

The stack's buffers are sized by the chain: the packets, the send queue, the staging ring, the receive ring, the receive queue and the
stamps. A memory step sets where they are kept. The entries and the settings of the chain are the same after the step.

```cpp
Memory::Heap<> stackHeap(arena, sizeof(arena));

using Link = VUB::Stack<+[] {
	return VUB::Builder()
		.Memory<Memory::PinnedFromHeap<stackHeap>>()
		.SendQueue(4)
		.Link<UartLink>()
		.MaxPayload(32)
		.OnReceive<&HandlePacket>()
		.Clock<&MicrosecondClock>();
}>;
```

The policies are those of `Memory`: `Memory::Inside` keeps the elements in the stack object, and `Memory::PinnedFromHeap<heap>` takes a pinned
block of the heap when the stack is built and gives it back when the stack is destroyed. The heap must be constructed before the stack and destroyed after it.
A chain without the step is `Memory::Inside`. A chain takes one memory step; a second one is a compile error ("one memory step per
stack"). A policy whose storage takes its memory as an argument, such as `Memory::External`, is a compile error too: the stack builds its
storage with no arguments.

`Ready()` is true when every storage of the stack has its memory. On `Memory::Inside` it is always true, and it is a constant. A
`PinnedFromHeap` stack whose heap has no block for one of its storages is not ready. While it is not ready, `Send` and every call that
queues return `ResultStatus::notReady`, `Process` does nothing, and `Feed` and `FeedPacket` drop what they are given, without a count.

The windows of the layers (the `Reliable` windows and the requests tables) are kept in the stack object under every policy. They do not
take part in `Ready()`.

Measured on a 32-bit target (Cortex-M4 and Cortex-M0+ give the same values) for the chain of the size table's `ConfigMinimal` with
`SendQueue(4)` and `CountDrops()` added (CRC-16/MODBUS over COBS over a stream link, `MaxPayload(32)`): `sizeof` of the stack is 596 bytes on
`Memory::Inside` and 80 bytes on `PinnedFromHeap`. The `PinnedFromHeap` stack takes 584 bytes of the heap on a 64-bit host; the target value is not
measured. The whole programs are one stack of that chain with the stream link and the size table's `SizeMain`, `arm-none-eabi-g++`
with `-std=c++23 -Os -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti`, and `--gc-sections`:

| Target | `Memory::Inside` text | `Memory::PinnedFromHeap` text | `Inside` data + bss | `PinnedFromHeap` data + bss |
|---|---:|---:|---:|---:|
| Cortex-M4 | 1856 | 2940 | 3264 | 2744 |
| Cortex-M0+ | 2160 | 3276 | 3264 | 2744 |

The text of `PinnedFromHeap` includes the allocator of `Memory::Heap`, which the program would not otherwise link. The `PinnedFromHeap` program has
a 2048-byte arena in its bss. The layers' windows stay in the stack object under both policies, so the stack object of `PinnedFromHeap` is
not the whole of its RAM.

## Compilers

The host tests (`./test.cmd VUB`) pass with g++ 15.2 (MinGW, on
Windows 11). The header checks and the builder error snippets run with it. The microcontroller headers are checked alone with
`arm-none-eabi-g++.exe (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203`, and the size table is measured with it. Other compilers, clang++ among them, are
not tested.

## Status

Built: the core, the link state, the test kit, the host tests, the built-in blocks (CRC, COBS, length prefix, gap framing, delivery,
keep-alive), the requests layer (requests with a typed body and one final reply, interim replies, cancel, `Fire`, `NoReply` commands,
the handlers of the commands a device serves, events, counters, ping, health, `Await` on a concurrent stack, broadcast requests with
gathered replies and reply slots, and addressed ping and health; see Layer/Requests), the address block with ports, routes,
forwarding, a user address block, the staged and pulled peer byte, the per-peer state of Reliable and Requests (stage 4), the size
table Z0 to Z7, the links on a microcontroller and on a PC, and the board check on the STM32G431 over UART, USB CDC and USB bulk.

The transfers of the requests layer (`Download()` and `Upload()` commands, pause and resume, the data tag, the CRC-32) are described in
[Requests/Transfers](Requests/Transfers).

The file sources of a download are on a device: [FileSystemSource](Files/FileSystemSource) sends a file of an `IFileSystem`, and
[DirectorySource](Files/DirectorySource) sends the listing of a directory in a fixed entry format. [FileService](Files/FileService) is the
device helper that serves a list and a get of a path by name, with the two commands a product declares.

Not built: the ping byte that carries the hop count on a chain with `Ttl()`, large data, encryption, values and subscriptions, and
the SPI links. KeepAlive and events remain for a chain without an address. The CRC engines are the shared library's (see the
[CRC](../../Utilities/Checksum/CRC/Crc) page).
