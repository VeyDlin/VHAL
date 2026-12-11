# VUB::BleLink

A byte-stream link over the GATT of a BLE peripheral. Header: `Common/Protocols/VUB/Link/BleLink.h`.

```text
template<std::size_t RxBufferBytes = 128, std::size_t MaxPacketBytes = 64>
class BleLink;

BleLink(BLEAdapter& ble, BLEAdapter::Characteristic& rx, BLEAdapter::Characteristic& tx);
```

- `ble` is any `BLEAdapter` port, the nRF8001 included.
- `rx` is the characteristic the central writes, with or without response.
- `tx` is the characteristic the device notifies.

The link does not name a service or a UUID. The caller registers the two characteristics in its GATT table before the radio starts, and
the characteristics must outlive the link. The bootloader's class, `BLEVubCommunication` (`Utilities/Bootloader/Communication/`), registers
the bootloader's table: service `4242`, RX `4243`, TX `4244`.

`MaxPacketBytes` is the largest packet of the link, which is the stack's buffer for a packet of the framing above it. `RxBufferBytes` is the
receive ring.

## Chunks

Each way carries at most 20 bytes per chunk: the ATT payload of the default MTU, and the nRF8001's limit. A TX write is capped at the
capacity of TX when that is smaller. A chunk has no header and no acknowledgement. The link is a stream, not framed and not reliable: a
chunk that the receiver does not take is dropped, and the stack's CRC and retransmission recover it. Put a framing (COBS) and
[Reliable](../Layer/Reliable) above it.

## Receive

The write of RX runs in the BLE host task (on the nRF8001, in the task that calls the adapter's `Process()`). It copies the chunk into the
ring under a critical section, whole or not at all: a chunk that does not fit, or that comes while the link is down, is dropped and
counted by `DroppedChunks()`. The stack's `Process` calls `Poll`, which reads the ring up to the receiver's `Room()` and feeds the
receiver.

## Send

`Write` notifies the bytes chunk by chunk, in order, and never blocks. When the adapter refuses a chunk with `busy` (no data credit, or a
full queue), `Write` stops there and returns the bytes it notified, so the stack keeps the rest and sends it on a later call. A chunk that
the adapter refuses with another error is returned as that error when no chunk of the call went out. While the link is down, `Write`
notifies nothing and returns 0.

## State

The link is up while one central is connected and subscribed to TX. The first central that connects is the peer: a connection while
another is the peer is ignored, and so are its writes and subscriptions. The state is sampled in `Poll`, and the sink is told of a change
only. A session that ends and starts again between two polls, by a disconnect and a connect or by a re-subscription, is reported as a fall
and then a rise.

## Falls

Each connection is a new peer: the traits declare `ConnectionIsPeer`. A disconnect of the peer, or a change of its subscription, ends the
session, and the bytes received and not yet read are dropped with it. The stack then restarts the peer on each layer that has a
`PeerLost` (see [Reliable](../Layer/Reliable#a-link-that-falls)): Reliable drops the old peer's held packets and its receive base, and
Requests closes the requests of that peer. A chain with an address block refuses the trait, because a peer record is kept per address.

## Traits

| Trait | Value |
|---|---|
| `MaxPacket` | `MaxPacketBytes` |
| Duplex | full |
| Reports its state | yes |
| Connection is a peer | yes (`ConnectionIsPeer`) |
| Starts | either side |
| Reliable | no |
| Framed | no |

## Tests

`TestVubBleLink.cpp` covers the chunking, the order, the resume after `busy`, and the subscribe and disconnect rules. `TestVubConnectionIsPeer.cpp`
runs two stacks over this link and checks the restart on a fall. The bootloader's tests (`Utilities/Bootloader/.test/unit/`) run an upload
over it, cut by a fall, and over the nRF8001 with the chip out of data credit in the middle of a stream.
