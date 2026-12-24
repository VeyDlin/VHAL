# TCP/IP

VHAL's own TCP/IP stack, in `Common/Protocols/Network/TcpIp/`, namespace `TcpIp`. It runs on the [EthernetLink](../EthernetLink.md) contract, so a USB CDC-NCM function, a MAC with a PHY or a Wi-Fi chip that hands frames over can carry it. On top it offers the `DatagramAdapter` contract (UDP), and the client connections of [TCP Connections](#tcp-connections). The [SocketAdapter](../../../../../Periphery/Adapter/SocketAdapter.md) contract is not on it yet, so the HTTP, WebSocket and MQTT code does not run over it yet. It is the step 2 of issue #14.

This page covers stage 1a, the wire codecs, stage 1b-1, the interface, and stage 2, the TCP connections. The codecs are pure functions over bytes: no state, no heap, no sockets. The interface holds its state in one object and allocates nothing. The TCP connections live in a table of slots that `Tcp()` sizes at compile time.

## Table of Contents

- [Stage Plan](#stage-plan)
- [Rules](#rules)
- [Files](#files)
- [Internet Checksum](#internet-checksum)
- [Ethernet Frame](#ethernet-frame)
- [ARP](#arp)
- [IPv4](#ipv4)
- [ICMP](#icmp)
- [UDP](#udp)
- [Interface](#interface)
- [UDP Sockets](#udp-sockets)
- [TCP Connections](#tcp-connections)
- [DNS Client](#dns-client)
- [DHCP Client](#dhcp-client)
- [DHCP Server](#dhcp-server)
- [Status Values](#status-values)
- [Example: an Echo Request Through All Layers](#example-an-echo-request-through-all-layers)
- [Tests](#tests)

## Stage Plan

| Stage | Content |
|-------|---------|
| 1a | The wire codecs of this page: Ethernet, ARP, IPv4, ICMP, UDP and the Internet checksum. Done |
| 1b-1 | The interface of this page: an ARP cache, IPv4 in and out, and the ICMP echo responder, over a simulated link between two stack instances. Done |
| 1b-2 | UDP sockets on the `DatagramAdapter` contract, the ICMP Port Unreachable that goes with them, and the receive of multicast. Done |
| 1c-1 | The DHCP client: the codec, the states, the lease timers and the interface hook of [DHCP Client](#dhcp-client). Done |
| 1c-2 | The DHCP server of [DHCP Server](#dhcp-server). Done |
| 1c-3 | The DNS client: one query over the UDP sockets, the RFC 5452 acceptance rules, the timers, the answers and the cache. Done |
| 2 | The TCP client connections of [TCP Connections](#tcp-connections): the segments, the states, the timers, the congestion control, the native API, and several connections at once with `Tcp(connections)`. Done. No listener and no server side yet |
| 3 | The listener and the server side, the TIME-WAIT table, out-of-order data, the allocator source, and the socket ports `SocketPort` and `SocketListenerPort` |

## Rules

- **No heap.** Every codec works on caller buffers. A decoded packet holds views into the frame it came from, and it must not outlive that frame. The interface's ARP cache, its pending table and its TCP slots with their rings are sized at compile time.
- **Network byte order.** Every multi-byte field is read and written with `ByteOrderCodec` and `ByteOrder::big`, from `Common/Utilities/Data/ByteOrderCodec.h`. No byte-order helper was added to this folder.
- **Decode** takes a `std::span<const uint8>` and returns `Result<T>`. A check that fails returns a status and leaves nothing half-filled.
- **Encode** takes a `std::span<uint8>` and returns `Result<std::size_t>`, the number of bytes written. A packet that does not fit writes nothing and returns `bufferOverflow`.
- **EncodeHeader** is the in-place form of Encode, for the codecs whose header depends on the payload: Ethernet, IPv4, ICMP, UDP and TCP. It writes the header in front of a payload that is already in the buffer, at the offset the payload has in the packet, and leaves the payload alone. The Ethernet one also writes the zero padding after the payload. The UDP and ICMP checksums are computed over the bytes that are in place, and so is the TCP checksum. Encode is EncodeHeader plus a copy of the payload, so the two give the same bytes; the tests of `TestHeaderEncoders` compare EncodeHeader of Ethernet, IPv4, ICMP and UDP with the same vectors, and `TestTcpSegment` does it for TCP.
- Each codec's header comment cites the RFC section for its rules.

## Files

| File | Contents |
|------|----------|
| `InternetChecksum.h` | The RFC 1071 running sum and the RFC 1624 incremental update |
| `EthernetFrame.h` | The Ethernet II header of RFC 894, with the EtherType constants |
| `ArpPacket.h` | The Ethernet/IPv4 ARP packet of RFC 826, and gratuitous ARP |
| `Ipv4Packet.h` | The IPv4 header of RFC 791, the fragment flags, and the pseudo-header |
| `IcmpPacket.h` | The ICMP messages of RFC 792, with the codes of RFC 1122 section 3.2.2.1 |
| `UdpPacket.h` | The UDP datagram of RFC 768, with the pseudo-header checksum |
| `UdpSocket.h` | The socket handle, the datagram that `ReceiveFrom` returns, and the UDP counters |
| `UdpSocketTable.h` | The UDP sockets, each with its receive queue (a `VariableRecordQueue` of the sender's `Endpoint`), the ephemeral ports, the multicast memberships, and the port the Port Unreachable rate limit reads |
| `DatagramPort.h` | `DatagramPort`, the `DatagramAdapter` of one UDP socket of an interface |
| `DnsMessage.h` | The DNS header, names, questions, resource records and query of RFC 1035, with the compression defences |
| `DnsClient.h` | `DnsClient`, the DNS resolver over the UDP sockets: the acceptance rules, the timers, the cache and the statistics |
| `AddressCodec.h` | The reads and writes of MAC and IPv4 addresses that the codecs share |
| `ArpCacheTable.h` | The ARP cache: lifetime, lookup, the RFC 826 merge, and the replacement of the least recently used entry |
| `InterfaceBuilder.h` | The consteval builder of the interface, with its options and their compile-time checks |
| `Interface.h` | The interface: receive and send paths, ARP resolution, the echo responder, the UDP sockets, the TCP calls and their ICMP errors, and the statistics |
| `DhcpMessage.h` | The DHCP message of RFC 2131 section 2, its options of RFC 2132, and the option writer |
| `DhcpClient.h` | The DHCP client of RFC 2131: the states, the lease timers, and the counters |
| `DhcpServer.h` | The DHCP server of RFC 2131 section 4.3: the pool, the bindings, the answers, and the counters |
| `TcpSegment.h` | The TCP segment of RFC 9293 section 3.1, its MSS option, the checksum over the pseudo-header, and the reset of a segment with no connection |
| `TcpSequence.h` | The comparisons of sequence numbers modulo 2^32 (RFC 9293 section 3.4) |
| `TcpSocket.h` | The handle of a connection, the states of RFC 9293 section 3.3.2, `TcpSocketSettings`, `TcpStatus` and `TcpStatistics` |
| `TcpRetransmitTimer.h` | The retransmission timeout of RFC 6298, in whole milliseconds |
| `TcpCongestion.h` | The congestion window of RFC 5681 and the NewReno recovery of RFC 6582 |
| `TcpConnection.h` | One connection of RFC 9293: its variables, the arrival of a segment, the next segment to send, its timers, and the calls of the application |
| `TcpConnectionTable.h` | The slots of the connections, their handles and generations, the lookup by remote end, the local port of RFC 6056 and the initial sequence number of RFC 6528 |

## Internet Checksum

`InternetChecksum` is the one's-complement sum of RFC 1071. `Add` takes the bytes in pieces of any length: an odd piece leaves its last byte pending, and the next piece completes the word. `Finish` returns the complement. A message that carries its own checksum verifies when `Finish` over all of it, the checksum included, is zero.

`Update` is the incremental form of RFC 1624 section 3, eqn. 3. After one 16-bit word changes, the new checksum follows from the old checksum and the two words, without the rest of the message. The IPv4 TTL is the use it is made for: the TTL and the protocol share a word.

```cpp
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <span>


// The checksum of the RFC 1071 example, 0001 F203 F4F5 F6F7, fed in two pieces that cut a word. It is 220D.
inline uint16 RfcExampleChecksum() {
	const std::array<uint8, 8> data = { 0x00, 0x01, 0xF2, 0x03, 0xF4, 0xF5, 0xF6, 0xF7 };
	TcpIp::InternetChecksum checksum;
	checksum.Add(std::span<const uint8>(data.data(), 3));
	checksum.Add(std::span<const uint8>(data.data() + 3, 5));
	return checksum.Finish();
}
```

## Ethernet Frame

`EthernetFrame` holds the destination and source as `MacAddress`, the EtherType, and the payload as a view. The EtherType constants are `etherTypeIpv4` (0x0800) and `etherTypeArp` (0x0806).

- `Decode` refuses a frame shorter than 14 bytes, and an EtherType below 0x0600, which is an IEEE 802.3 length field. The payload is the rest of the frame, padding included.
- `Encode` pads the frame with zeros to 60 bytes. The minimum data field of 46 bytes is RFC 894's, and the frame has no FCS. The [EthernetLink](../EthernetLink.md) contract accepts a 14-byte frame, so the padding is for the wire and not for the link.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A frame with a three-byte payload: encoded to the 60-byte minimum, then decoded. The payload that comes back is the 46 bytes after the
// header, the three bytes and the zero padding. Returns ok when the EtherType comes back as IPv4.
inline ResultStatus EthernetRoundTrip() {
	const std::array<uint8, 3> payload = { 0x01, 0x02, 0x03 };

	TcpIp::EthernetFrame frame;
	frame.destination = MacAddress{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = payload;

	std::array<uint8, 60> buffer{};
	Result<std::size_t> written = frame.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::EthernetFrame> decoded = TcpIp::EthernetFrame::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().etherType != TcpIp::EthernetFrame::etherTypeIpv4 || decoded.Value().payload.size() != 46) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## ARP

`ArpPacket` is the RFC 826 packet for Ethernet and IPv4: 28 bytes, with the operation, the sender and target hardware and protocol addresses. The hardware type 1, the protocol type 0x0800, the lengths 6 and 4, and the operations 1 (request) and 2 (reply) are the only variant accepted. Any other hardware or protocol type, length or operation is refused with `notSupported`.

`IsGratuitous()` is true when the sender address equals the target address. Decode accepts a gratuitous ARP. The bytes after the 28 are ignored, so a packet padded in its frame decodes.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/ArpPacket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// An ARP request for 192.168.1.1 from 192.168.1.10, encoded and decoded again. The result is ok, and the request is not gratuitous.
inline ResultStatus ArpRequestRoundTrip() {
	TcpIp::ArpPacket request;
	request.operation = TcpIp::ArpPacket::operationRequest;
	request.senderMacAddress = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
	request.senderAddress = Ipv4Address(192, 168, 1, 10);
	request.targetAddress = Ipv4Address(192, 168, 1, 1);

	std::array<uint8, 28> buffer{};
	Result<std::size_t> written = request.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::ArpPacket> decoded = TcpIp::ArpPacket::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().IsGratuitous()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## IPv4

`Ipv4Packet` decodes the RFC 791 header. It checks the version (4), the header length (at least five words, within the data), the total length (at least the header, and no more than the data) and the header checksum. Bytes after the total length are Ethernet padding and are not part of the payload.

The fields are the identification, the DF and MF flags, the fragment offset in 8-byte units, the TTL, the protocol, the two addresses, the options as a view, and the payload as a view. `IsFragment()` is true for MF set or a non-zero offset. Reassembly is not part of this stage, so a stack built on these codecs drops fragments.

`Encode` writes a five-word header with no options and the checksum computed. The type of service is not carried, so it is written as zero. The protocol constants are `protocolIcmp` (1), `protocolTcp` (6) and `protocolUdp` (17).

`AddPseudoHeader` adds the RFC 768 and RFC 9293 section 3.1 pseudo-header to a checksum: the two addresses, a zero byte, the protocol and the length. UDP uses it now, and TCP will use it in stage 2.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A datagram carrying the eight bytes of payload, encoded and decoded again. It has DF set and no options, and it is not a fragment.
inline ResultStatus Ipv4RoundTrip() {
	const std::array<uint8, 8> payload = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x1C46;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = Ipv4Address(192, 168, 1, 10);
	datagram.destination = Ipv4Address(192, 168, 1, 1);
	datagram.payload = payload;

	std::array<uint8, 28> buffer{};
	Result<std::size_t> written = datagram.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::Ipv4Packet> decoded = TcpIp::Ipv4Packet::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().IsFragment() || decoded.Value().payload.size() != payload.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## ICMP

`IcmpPacket` covers three shapes. Echo Request (type 8) and Echo Reply (type 0) carry the identifier, the sequence number and the data. Destination Unreachable (type 3) carries four unused bytes, then the original IP header and the first eight bytes of its data, as the data view. The codes are the constants `codeNetworkUnreachable` (0) to `codeSourceRouteFailed` (5) of RFC 792, and `codeDestinationNetworkUnknown` (6) to `codeHostUnreachableForTypeOfService` (12) of RFC 1122 section 3.2.2.1.

Any other type decodes to its type and code, and its data view starts after the first four bytes. It is not refused. The checksum covers the whole message and is verified on decode for every type. Encode writes the echo fields for the echo types, zeros for the unused bytes of Destination Unreachable, and computes the checksum.

```cpp
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// An echo request with identifier 0x1234, sequence 1 and eight bytes of data, encoded and decoded again. It is ok when the identifier and
// the data come back.
inline ResultStatus EchoRoundTrip() {
	const std::array<uint8, 8> data = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };

	TcpIp::IcmpPacket request;
	request.type = TcpIp::IcmpPacket::typeEchoRequest;
	request.identifier = 0x1234;
	request.sequenceNumber = 1;
	request.data = data;

	std::array<uint8, 16> buffer{};
	Result<std::size_t> written = request.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::IcmpPacket> decoded = TcpIp::IcmpPacket::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().identifier != 0x1234 || decoded.Value().data.size() != data.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## UDP

`UdpPacket` is the RFC 768 datagram: the two ports, the length, the checksum and the data view. The length is at least 8 and at most the IP payload length, which is the span `Decode` is given.

The checksum covers the IPv4 pseudo-header, so `Decode` and `Encode` take the source and destination addresses. A received checksum of zero means none was computed, and the datagram is accepted (RFC 768; RFC 1122 section 4.1.3.4). A computed checksum of zero is sent as 0xFFFF.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A datagram from port 5000 to port 53 with the data "hi", encoded between two addresses and decoded again with the same addresses. The
// decode checks the pseudo-header, so the result is ok only when the checksum verifies.
inline ResultStatus UdpRoundTrip() {
	const std::array<uint8, 2> data = { 0x68, 0x69 };
	const Ipv4Address sourceAddress(10, 0, 0, 1);
	const Ipv4Address destinationAddress(10, 0, 0, 2);

	TcpIp::UdpPacket packet;
	packet.sourcePort = 5000;
	packet.destinationPort = 53;
	packet.data = data;

	std::array<uint8, 10> buffer{};
	Result<std::size_t> written = packet.Encode(sourceAddress, destinationAddress, buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::UdpPacket> decoded = TcpIp::UdpPacket::Decode(sourceAddress, destinationAddress, buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().destinationPort != 53 || decoded.Value().data.size() != data.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## Interface

`TcpIp::Interface` is one IPv4 address on an `EthernetLink`, with the ARP cache, IPv4 in and out, the ICMP echo responder, and the UDP sockets and TCP connections that the builder adds. It is built the way the MQTT clients are built: `InterfaceBuilder` in a consteval function, with the options below. It is driven by `Poll()`, which never blocks and has no task of its own. The application's loop calls it.

### Builder Options

| Option | Default | Meaning |
|--------|---------|---------|
| `Clock<&fn>()` | required | The millisecond clock that the interface reads. A missing clock is a compile error. |
| `Random<&fn>()` | required with `Tcp()` | The random words of the TCP connections: the secret of their sequence numbers and ports. See [TCP Connections](#tcp-connections) |
| `ArpCache(entries)` | 4 | The entries of the ARP cache. At least 1. |
| `ArpPending(frames)` | 1 | The outgoing packets that may wait for an ARP reply at once. At least 1. |
| `TransmitBufferSize(bytes)` | `EthernetLink::MaxFrameSize` | The size of the frame buffers. From the 60-byte minimum frame to `EthernetLink::MaxFrameSize`. |
| `Statistics()` | off | Keeps the counters of `InterfaceStatistics`. Without it `GetStatistics()` returns an empty `NoInterfaceStatistics`. |
| `Udp(sockets, receiveBytesPerSocket = 1536U)` | off | Adds the UDP sockets: at most 255, each with a receive queue of `receiveBytesPerSocket` bytes, record headers included. The minimum is 9 bytes: one 1-byte datagram with its 8-byte record header. |
| `MulticastGroups(count = 4U)` | off | The multicast memberships of all sockets together. It needs `Udp()`. |
| `Dhcp()` | off | The hooks of the DHCP client (see [DHCP Client](#dhcp-client)): a socket that the client marks may send from 0.0.0.0 and receive with no address. It needs `Udp()`, and `DhcpClient` needs it. Without it the interface has none of that code. |
| `DhcpServer()` | off | The hooks of a DHCP server: a socket that the server marks takes a datagram from 0.0.0.0 to the limited broadcast on its port, and the server sends a frame to a MAC address that it gives, with no ARP. It needs `Udp()`. Without it the interface has none of that code. |
| `IcmpErrorInterval(milliseconds)` | 100 | The least time between two ICMP Port Unreachable messages. |
| `Tcp(connections, sendBytes, receiveBytes)` | off | The TCP connections, and the size of the send and receive ring of each one: 1 to 32 connections, 536 to 65535 bytes per ring. It needs `Random<&fn>()` and a transmit buffer of at least 590 bytes. See [TCP Connections](#tcp-connections) |
| `TcpMinimumRetransmitMs(milliseconds)` | 1000 | The smallest retransmission timeout, from 200 to 60000 ms. Used only with `Tcp()` |
| `TcpMaximumSegmentLifetimeMs(milliseconds)` | 30000 | The maximum segment lifetime, at least 1 ms. TIME-WAIT lasts 2 MSL. Used only with `Tcp()` |
| `TcpGiveUpMs(milliseconds)` | 100000 | The time without progress after which a connection gives up, at least 1000 ms. Used only with `Tcp()` |
| `TcpTimeWait(entries)` | 4 with `Tcp()` | The TIME-WAIT table, from 0 to 255 entries. A connection whose handle is let go moves into it once its last ACK is out, so its slot is free at once. `0` leaves the table out, and then the slot waits for 2 MSL. Needs `Tcp()` |
| `TcpBuffersFromAllocator()` | off | The rings of the TCP connections and listeners come from the `IPinnedAllocator` that `SetTcpAllocator(allocator)` gives, not from the table. `SetTcpAllocator()` is called once, before the first connection; it returns `busy` while a slot holds a block of an allocator that was set before, and the allocator must outlive the interface. A claimed slot takes two pinned blocks, and gives them back when it is free. Needs `Tcp()` |

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The platform's millisecond clock. A port supplies its own.
inline uint32 NowMs() {
	return 0U;
}


using StackInterface = TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder().Clock<&NowMs>().ArpCache(8U).Statistics(); }>;


// Brings the address up on a link and runs one pass of the receive path. The loop of the application calls Poll() again each time around.
inline ResultStatus RunStack(EthernetLink& link) {
	StackInterface stack(link);
	ResultStatus status = stack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
	if (status != ResultStatus::ok) {
		return status;
	}

	stack.Poll();
	return ResultStatus::ok;
}
```

### Methods

- `Poll()` takes every frame that waits on the link, handles it in place, runs the ARP timers, and then, with `Tcp()`, runs the timers and the output of each open connection.
- `SetAddress(address, netmask, gateway)` sets the address and announces it with a gratuitous ARP. It returns `invalidParameter` for an address that is zero or the limited broadcast, a netmask that is not a run of ones, and a gateway outside the subnet. A gateway of 0.0.0.0 means none. The ARP cache is kept. When the link is down the call returns `notReady`, and the address is kept.
- `ClearAddress()` removes the address, empties the ARP cache and drops the waiting packets. It sends nothing.
- With `Tcp()`, `SetAddress()` to another address and `ClearAddress()` fail every open connection with `networkDroppedConnection`, and send nothing for them. A `SetAddress()` with the address that is set already fails no connection. See [TCP Connections](#tcp-connections).
- `HasAddress()`, `GetAddress()`, `GetNetmask()` and `GetGateway()` read the configuration.
- `GetStatistics()` returns the counters of `InterfaceStatistics`.

The send path is protected in this stage, and the sockets of stage 1b-2 are its callers. An upper layer writes its message into `IpPayloadArea()`, the bytes of the frame buffer where an IPv4 payload goes, and calls `SendIpv4InPlace(destination, protocol, payloadLength)`: the IPv4 and Ethernet headers are written in front of it, in place. `SendIpv4(destination, protocol, payload)` copies a payload into that area first and then does the same. Both return:

- `notReady` when there is no address.
- `messageTooLong` when the datagram is larger than the link's MTU.
- `networkIsUnreachable` when the destination is off the subnet and there is no gateway.
- `busy` when the destination has no ARP entry and the pending table is full.
- `ok` when the packet was sent, or when it waits for its ARP reply.

A broadcast destination, the limited broadcast or the directed broadcast of the subnet, goes to the broadcast MAC address, and no ARP request is sent for it.

### Receive Rules

- **Destination.** A frame whose destination MAC is neither ours nor the broadcast address is dropped. A multicast MAC address is taken for an IPv4 frame only, and only with `MulticastGroups()`; a multicast IP datagram is then accepted only when its MAC address is the mapped one of its group (RFC 1112 section 6.4) and a socket has joined the group on the datagram's port.
- **EtherType.** ARP (0x0806) and IPv4 (0x0800) are handled. Any other EtherType is counted as unsupported.
- **ARP (RFC 826).** An ARP packet whose sender pair is in the cache updates that entry, whoever the packet is for. A pair that is not in the cache is added only when the packet is for this interface. A request for our address gets a reply.
- **ARP sender check (RFC 826, RFC 5227 sections 2.1.1 and 2.4).** Before any of that, a packet is dropped and counted in `arpBadSender` when its sender MAC address is a group address, the broadcast address included, or its sender address is one that no sender may claim: the limited broadcast, the directed broadcast of our subnet, multicast, class E or loopback. Such a packet is not learned and gets no reply. A sender address of 0.0.0.0 is an ARP probe (RFC 5227 section 2.1.1): it is not learned and not answered here, and it is not counted. Answering probes for our address is left to the RFC 5227 module of a later stage. A packet whose sender address is ours is an address conflict (RFC 5227 section 2.4): it is counted in `arpAddressConflicts`, and it is neither learned nor answered. The defence against a conflict is the RFC 5227 module of a later stage.
- **ARP sender MAC.** The sender MAC of an ARP packet is not required to equal the Ethernet source MAC, because proxy ARP and bridges may differ. RFC 826 does not require it, so the reply goes to the sender MAC of the packet.
- **IPv4 (RFC 791, RFC 1122 section 3.2.1.3).** A datagram is accepted for our address, for the limited broadcast and for the directed broadcast of our subnet. A fragment is dropped and counted, whether it is the first one or a later one.
- **Source (RFC 1122 section 3.2.1.3).** A datagram whose source is the limited broadcast, the directed broadcast of our subnet, 0.0.0.0, multicast (224.0.0.0/4), class E (240.0.0.0/4) or loopback (127.0.0.0/8) is dropped before any protocol sees it, and counted in `framesBadSource`. So a spoofed broadcast source cannot draw a reply from the whole subnet. 0.0.0.0 is refused, with one exception. RFC 1122 permits it only as a source during initialization, when a host learns its own address (section 3.2.1.3 (a)), and a client without an address sends its DHCPDISCOVER and DHCPREQUEST that way (RFC 2131 section 4.1). So with `DhcpServer()`, a UDP datagram from 0.0.0.0 to the limited broadcast is taken, but only by the socket that the server marked, on its port. Any other datagram from 0.0.0.0 is counted in `framesBadSource`, and so is one whose port has no marked socket.
- **ICMP (RFC 792, RFC 1122 section 3.2.2.6).** An Echo Request gets an Echo Reply with the same identifier, sequence number and data, sent from our address to the source MAC address of the request's frame. An Echo Request to a broadcast address is not answered, as RFC 1122 section 3.2.2.6 allows, and neither is one from a broadcast or multicast source MAC. An Echo Reply that reaches the host is counted as ignored. With `Tcp()`, a Destination Unreachable that quotes a segment of one of our connections acts on that connection (see [TCP Connections](#tcp-connections)), and is not counted; any other Destination Unreachable, and any other ICMP type, is counted as ignored.
- **Replies.** A reply is sent at once, with no ARP and no pending slot, so a flood of echo requests from hosts that are not in the cache cannot fill the table where the application's sends wait. The reply adds no cache entry either: RFC 826 defines the cache from ARP packets, and the stack learns from ARP packets only. Many embedded stacks answer to the frame's source MAC in the same way. A reply to a request whose MAC is not known is therefore sent to that MAC without a lookup, and the pending table never sees it.
- **UDP (RFC 768, RFC 1122 section 4.1.3.4).** With `Udp()`, a datagram whose checksum does not verify is dropped and counted in `datagramsBadChecksum`. A checksum of zero means none was computed, and the datagram is accepted. A datagram goes to the socket bound to its destination port. When no socket holds the port, a Port Unreachable is sent, as described in the UDP Sockets section. When the socket's receive queue has no room, the datagram is dropped and counted in `datagramsDroppedQueueFull`.
- **Multicast without a socket (RFC 1112 section 6.4).** A multicast datagram for a port with no socket is dropped and counted in `multicastNotJoined`, and no Port Unreachable is sent for it.
- **TCP (RFC 9293).** With `Tcp()`, a TCP segment goes to its connection, or draws a reset when no connection has its ports. A segment to a broadcast or multicast address, or in such a frame, gets no answer. Without `Tcp()`, a TCP segment is counted in `framesUnsupported`, as are UDP without `Udp()` and every other protocol, and none of them is answered. See [TCP Connections](#tcp-connections).

A frame or packet that fails its codec is counted by its cause: a bad checksum, an unsupported variant, or any other malformed input. It is then dropped.

### ARP Policy

- **Lifetime.** An entry lives 300 seconds from its last use. A learned pair, a merge and a send that finds the entry all count as a use. Lookup does not return an entry past its lifetime.
- **Replacement.** A new pair replaces the entry of the same address if there is one. Otherwise it takes a free entry. If the table is full, it replaces the least recently used entry, and an expired entry is the oldest, so it goes first.
- **Resolution.** The first packet for a next hop sends an ARP request at once. The request is repeated one second later and again two seconds later. One second after the third request the packet is dropped and counted in `pendingPacketsDropped`. Packets for the same next hop share one resolution.
- **Pending table.** With `ArpPending(1)`, the default, one packet waits at a time. A packet that finds no free slot is refused with `busy`.
- **Announcement.** `SetAddress()` sends a gratuitous ARP, an ARP request whose sender and target protocol addresses are ours, with a zero target MAC address. A peer that already holds an entry for the address updates it. A peer that holds none learns nothing from the announcement.

### Statistics

With `Statistics()`, the interface counts 16 events in an `InterfaceStatistics`: `framesReceived`, `framesNotForUs`, `framesMalformed`, `framesBadChecksum`, `framesFragment`, `framesUnsupported`, `framesBadSource`, `arpRequestsSent`, `arpRepliesSent`, `arpRequestsReceived`, `arpRepliesReceived`, `arpBadSender`, `arpAddressConflicts`, `echoRepliesSent`, `icmpIgnored` and `pendingPacketsDropped`. The gratuitous ARP of `SetAddress()` counts in `arpRequestsSent`.

With `Tcp()`, a TCP segment is counted in the counters of the connections and not in `framesUnsupported`, and a Destination Unreachable that acts on a connection is not counted in `icmpIgnored`. Without `Tcp()`, a TCP segment is counted in `framesUnsupported`. With `Tcp()` and `Statistics()` together, `GetTcpStatistics()` returns the 8 counters of `TcpStatistics`, listed in [TCP Connections](#tcp-connections).

With `Udp()` and `Statistics()` together, `GetUdpStatistics()` returns the 6 counters of `UdpStatistics`: `datagramsReceived`, `datagramsDroppedQueueFull`, `datagramsBadChecksum`, `portUnreachableSent`, `portUnreachableSuppressed` and `multicastNotJoined`. Without either module the function does not exist, and the UDP counters take no RAM.

### Size

The interface holds one transmit-sized buffer, `frameBuffer`, and one copy of the frame for each pending slot. Each frame is built in place in that buffer, so the cost is `transmitBufferSize * (1 + ArpPending)` plus the state of the interface. With the defaults, one 1514-byte buffer and one pending slot, the sizes are:

| Target | Interface without Statistics() | Statistics() adds | With Statistics() |
|--------|-------------------------------|-------------------|-------------------|
| 64-bit host (`TestInterfaceStatistics`) | 3176 bytes | 64 bytes | 3240 bytes |
| Cortex-M4 (`size/Size.cmake`) | RAM 3160 bytes, text 3746 bytes | RAM 64 bytes, text 236 bytes | RAM 3224 bytes, text 3982 bytes |
| Cortex-M0+ (`size/Size.cmake`) | RAM 3160 bytes, text 4118 bytes | RAM 64 bytes, text 260 bytes | RAM 3224 bytes, text 4378 bytes |

The text is the cost of the interface over a baseline that drives the same fake link with no interface, at `-Os` with the ARM compiler; the RAM is the data and bss of the interface object, which the size programs hold as a global. The host sizes are pinned by `TestInterfaceStatistics`, and the Cortex sizes are the limits of `size/Size.cmake`, so a change that grows either one fails the test.

With `Udp(4)`, the interface holds four receive queues of 1536 bytes each, which is most of the RAM:

| Target | Interface with `Udp(4)` | `Udp(4)` with `Statistics()` |
|--------|-------------------------|------------------------------|
| Cortex-M4 (`size/Size.cmake`) | RAM 9364 bytes, text 4914 bytes | RAM 9452 bytes, text 5270 bytes |
| Cortex-M0+ (`size/Size.cmake`) | RAM 9364 bytes, text 5362 bytes | RAM 9452 bytes, text 5670 bytes |

With `Tcp(1)`, the interface holds one connection with its two rings of 2048 bytes, which is most of the RAM:

| Target | Interface with `Tcp(1)` | `Tcp(1)` with `Statistics()` |
|--------|-------------------------|------------------------------|
| Cortex-M4 (`size/Size.cmake`) | RAM 9084 bytes, text 13532 bytes | RAM 9180 bytes, text 14064 bytes |
| Cortex-M0+ (`size/Size.cmake`) | RAM 9084 bytes, text 15200 bytes | RAM 9180 bytes, text 15768 bytes |

## UDP Sockets

`Udp(sockets, receiveBytesPerSocket)` adds the sockets. Each socket has one receive queue of `receiveBytesPerSocket` bytes. A datagram takes its 8-byte record header plus its data, and a datagram that does not fit in the free bytes is dropped, so the queue holds as many datagrams as the bytes allow. The queue is a byte budget and not a fixed number of slots, so a small datagram does not take a whole slot.

The native API is on the interface. Every call that the socket makes is a single poll, and nothing waits:

- `OpenUdp(port, allowBroadcast = false)` opens a socket on a local port. Port 0 picks a free port in the ephemeral range 49152 to 65535 (RFC 6335 section 6). A port that a socket already holds is refused with `addressAlreadyInUse`. When every socket is open it returns `busy`.
- `SendTo(socket, endpoint, data)` sends one datagram. A datagram larger than the frame is refused with `messageTooLong`, since there is no fragmentation. A broadcast destination needs `allowBroadcast` and goes without ARP. A group destination goes to the group's mapped MAC address, at once.
- `ReceiveFrom(socket, buffer)` returns the next datagram of the socket, or `timeout` when the queue is empty. A datagram longer than the buffer is cut and marked `truncated`.
- `LocalPortOf(socket)` returns the port of an open socket, and `CloseUdp(socket)` closes it. A handle that was closed, or whose socket slot was reused by a later open, is refused with `notExist` by every call.
- `JoinMulticast(socket, group)` and `LeaveMulticast(socket, group)`, with `MulticastGroups()` only. A group that is not a class D address is refused with `invalidParameter`, and a join past the table's size with `busy`.

The checksum follows RFC 768: a received datagram with a checksum of zero is accepted, and a datagram whose checksum does not verify is dropped and counted. A datagram sent with a computed checksum of zero is sent as 0xFFFF.

### ICMP Port Unreachable

When no socket holds the destination port of a unicast datagram, the stack sends an ICMP Destination Unreachable with code 3, Port Unreachable (RFC 792; RFC 1122 section 4.1.3.1). The message carries the IPv4 header of the datagram and its first 8 bytes of data, and it is sent to the request's source MAC address without ARP.

It is not sent when:

- the destination IP address is a broadcast or multicast address, or the frame's destination MAC address is not unicast (RFC 1122 section 3.2.2);
- the source address is not a unicast address of a single host (RFC 1122 section 3.2.2).

Messages are rate-limited to one per `IcmpErrorInterval()`, 100 ms by default (RFC 1812 section 4.3.2.8). A message that the limit suppresses is counted in `portUnreachableSuppressed`.

### Multicast

`MulticastGroups()` makes the interface receive the groups its sockets join. A group's MAC address is 01:00:5E followed by the low 23 bits of the group address (RFC 1112 section 6.4). A datagram to a group is accepted only when its MAC address is that mapped address and a socket has joined the group on the datagram's port. Sending to a group uses the same mapped address.

The limits of this stage are:

- There is no IGMP (RFC 1112 section 5). The stack sends no membership report, and a router does not learn that the group is wanted. A switch with IGMP snooping drops a group's frames that no port asked for.
- The link driver's multicast filter is not covered by `EthernetLink`. A driver that filters by MAC address must accept the group's mapped MAC address too, or the frames do not reach the stack.

### DatagramPort

`DatagramPort<InterfaceType>` is the `DatagramAdapter` of one socket of an interface. Its `SetParameters()` opens the socket on `localPort`, with `broadcast` as the socket's `allowBroadcast`, and `Close()` closes it. The adapter is cooperative: it does not sleep, and it does not run in a second thread. `ReceiveFrom` polls the interface and then reads the socket, and it returns `timeout` when the I/O timeout is 0 and nothing is queued, or when the I/O timeout has passed on the interface's clock. `Poll()` of the interface must not run at the same time as the port's calls, so the application runs both from one task.

Before `SetParameters()` the port returns `noInit`, and after `Close()` it returns `noConnection`. The adapter's `GetLocalPort()` and `JoinMulticast()` follow the same rule. `JoinMulticast()` on an interface without `MulticastGroups()` returns `notSupported`.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


uint32 NowMs();


inline constexpr auto BuildUdpExample() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(2).MulticastGroups(1).Statistics();
}


using UdpExampleInterface = TcpIp::Interface<&BuildUdpExample>;


// Opens a socket on port 5000, sends "hi" to port 53 of 10.0.0.2, and takes one datagram if one is queued. The socket is closed at the end.
inline ResultStatus UdpExchange(UdpExampleInterface& stack) {
	Result<TcpIp::UdpSocket> opened = stack.OpenUdp(5000U);
	if (opened.IsErr()) {
		return opened.Error();
	}

	TcpIp::UdpSocket socket = opened.Value();
	const std::array<uint8, 2> data = { 0x68, 0x69 };
	ResultStatus sent = stack.SendTo(socket, Endpoint{ Ipv4Address(10, 0, 0, 2), 53U }, data);
	if (sent != ResultStatus::ok) {
		return sent;
	}

	stack.Poll();
	std::array<uint8, 64> buffer{};
	Result<TcpIp::UdpDatagram> received = stack.ReceiveFrom(socket, buffer);
	if (received.IsErr()) {
		return received.Error();
	}

	return stack.CloseUdp(socket);
}
```

```cpp
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DatagramPort.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


uint32 NowMs();


inline constexpr auto BuildPortExample() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(1);
}


using PortExampleInterface = TcpIp::Interface<&BuildPortExample>;


// The same exchange through the DatagramAdapter contract. The port is cooperative: the receive polls the interface itself, and nothing sleeps.
inline ResultStatus PortExchange(PortExampleInterface& stack) {
	DatagramPort<PortExampleInterface> port(stack);

	DatagramAdapter::Parameters parameters;
	parameters.localPort = 5000U;
	ResultStatus opened = port.SetParameters(parameters);
	if (opened != ResultStatus::ok) {
		return opened;
	}

	const std::array<uint8, 2> data = { 0x68, 0x69 };
	ResultStatus sent = port.SendTo(Endpoint{ Ipv4Address(10, 0, 0, 2), 53U }, data);
	if (sent != ResultStatus::ok) {
		return sent;
	}

	std::array<uint8, 64> buffer{};
	Result<DatagramAdapter::Datagram> received = port.ReceiveFrom(buffer);
	if (received.IsErr()) {
		return received.Error();
	}

	return port.Close();
}
```

## TCP Connections

`Tcp(connections, sendBytes, receiveBytes)` adds TCP connections to the interface: client connections of RFC 9293, each with its own send ring and receive ring. The application opens a connection with `ConnectTcp()`, moves data with `SendTcp()` and `ReceiveTcp()`, and ends it with `ShutdownTcp()`, `CloseTcp()` or `AbortTcp()`. Nothing waits. `Poll()` drives the connections from the application's loop, and the interface has no thread of its own. Without `Tcp()` the interface has no TCP code and no TCP storage.

The code is in `TcpConnection.h` (one connection), `TcpConnectionTable.h` (the slots and their handles), and `Interface.h` (the calls, and the segments that go in and out).

### What Is There and What Is Not

There is:

- client connections, several at once, each with its own two rings;
- the states of RFC 9293 section 3.3.2, simultaneous open, and a half close: `ShutdownTcp()` ends the send side, and the connection still receives;
- retransmission with the RFC 6298 timeout, congestion control of RFC 5681 with the NewReno recovery of RFC 6582, Nagle, delayed acknowledgments, silly window avoidance and zero-window probes;
- keep-alive (off by default), the connect timeout and the give-up time;
- the checks of RFC 5961 against blind resets, SYNs and ACKs;
- the ICMP errors that quote a connection's segment (RFC 1122 section 4.2.3.9, RFC 5927 section 4.1), and the next-hop MTU of RFC 1191.

These are not there yet:

- listening. There is no `Listen()` and no `Accept()`, and no server side. A SYN to a port that no connection holds gets a reset;
- a TIME-WAIT table. A connection in TIME-WAIT keeps its slot for 2 MSL;
- out-of-order data. A segment beyond the next byte that is expected is dropped, and the peer sends it again;
- window scaling, SACK and timestamps. A window is at most 65535 bytes;
- the `SocketAdapter` contract over the stack. So the HTTP, WebSocket and MQTT code does not run over it yet;
- IPv6. Urgent data is not sent, and an urgent pointer is ignored.

### Builder Options

| Option | Range | Default | Meaning |
|--------|-------|---------|---------|
| `Tcp(connections, sendBytes, receiveBytes)` | connections 1 to 32; each ring 536 to 65535 bytes | `1`, `2048`, `2048` | The connections, and the send and receive ring of each one |
| `Random<&fn>()` | `uint32 (*)()` | none | The random words of the sequence numbers and the ports. Required with `Tcp()`. See [Random Source](#random-source) |
| `TcpMinimumRetransmitMs(milliseconds)` | 200 to 60000 | `1000` | The smallest retransmission timeout (RFC 6298 section 2.4) |
| `TcpMaximumSegmentLifetimeMs(milliseconds)` | 1 to 1073741823 | `30000` | The maximum segment lifetime. TIME-WAIT lasts 2 MSL, which is 60 seconds by default. The limit keeps 2 MSL within 32 bits |
| `TcpTimeWait(entries)` | 0 to 255 | `4` | The TIME-WAIT table: the four-tuples of connections that have ended. A connection whose handle is let go moves there once its last ACK is out, and its slot is free at once. The table answers the segments of its peer, and a full table replaces its oldest entry. `0` leaves the table out, and a slot then waits for 2 MSL |
| `TcpBuffersFromAllocator()` | off | The rings come from the `IPinnedAllocator` that `SetTcpAllocator()` gives, and not from the table: a connection takes two pinned blocks when it is claimed and gives them back when its slot is free. Without the allocator `ConnectTcp()` and `ListenTcp()` return `notReady`, and a block that the allocator cannot give makes `ConnectTcp()` return `outOfMemory`. The socket's `sendBytes` and `receiveBytes` of 536 to 65535 bytes (0 for the builder's size) need this option. Needs `Tcp()` |
| `TcpGiveUpMs(milliseconds)` | 1000 to 2147483647 | `100000` | The time without progress after which a connection gives up (RFC 1122 section 4.2.3.5). The timers take at most 2147483647 ms, and `Ticks::Elapsed` reports an interval only at a poll before the 32-bit counter wraps |

`Tcp()` needs `Random<&fn>()` and a transmit buffer of at least 590 bytes: 54 bytes of Ethernet, IPv4 and TCP headers, and the 536 bytes that every host must take (RFC 9293 section 3.7.1). Without the random function, or with a smaller buffer, the build fails. The three timing options are accepted without `Tcp()`, and then they have no effect.

A ring holds at most 65535 bytes, the largest window that the 16-bit field of the header carries.

### Memory

The memory of a connection is its two rings and its state. Measured with `sizeof` of the slot, for the defaults, with the ARM GCC 15.2.1 compiler (`arm-none-eabi-g++ -std=c++23 -mthumb -mcpu=cortex-m4 -Os`), a slot is 4384 bytes. Of that, 2048 bytes are the send ring, 2048 bytes the receive ring, and 288 bytes the connection's state with the headers of the rings and the key of the slot. The table adds 24 bytes once, for the secret and the port counter. So the connections add `connections * (sendBytes + receiveBytes + 288) + 24` bytes to the RAM of the interface. A slot of 536 and 4096 bytes measures 4920 bytes, which is the same 288 bytes of overhead.

### Random Source

`Random<&fn>()` takes a function that returns 32 random bits. The interface draws a 16-byte secret from four calls of it, and keeps the secret for its life. The secret keys two SipHash-2-4 hashes (`Utilities/Crypto/SipHash`):

- the initial sequence number of a connection, by RFC 6528 section 3: the interface clock in 4 microsecond ticks, that is 250 ticks per millisecond, plus the hash of the local address, the local port, the remote address and the remote port;
- the local port of an active open that asks for port 0, by RFC 6056 section 3.3.3 algorithm 3, in 49152 to 65535: the hash of the local address and the remote end, with a counter that the interface keeps.

The four calls come at the first `ConnectTcp()` that passes the checks of the address, the route and the free slot. Not at construction, since a generator may not run yet when the interface is built. A `ConnectTcp()` that is refused before that draws nothing.

A weak source makes the connections guessable. The stack trusts the function. A sequence number that an attacker can predict passes the checks of RFC 5961, since those checks test the number against the window, and a predicted number is in it. A chip with a hardware random number generator should pass that generator. A chip without one may seed a generator from noisy sources, such as ADC readings, its unique ID and a cycle counter at start-up. Such a seed is weaker than a hardware generator, and the sequence numbers and ports of the connections are then only as hard to predict as the seed.

### Functions

All of these exist only with `Tcp()`. Each one that changes a connection runs the connection's timers and sends its output at once, without waiting for `Poll()`.

| Function | Returns | Meaning |
|----------|---------|---------|
| `Result<TcpSocket> ConnectTcp(Endpoint to, const TcpSocketSettings& socketSettings = {})` | the handle, or a refusal | Starts an active open (RFC 9293 section 3.10.1). It returns at once. The SYN goes out in the call, or waits for the ARP reply of the next hop. The refusals are checked in this order: `invalidParameter` for a port of 0, a connect timeout of 0 or above 2147483647, a keep-alive above 2147483647, a destination that is zero, broadcast, multicast, loopback or class E, or our own address; `notReady` without an address; `networkIsUnreachable` for a destination off the subnet with no gateway; `addressAlreadyInUse` for a given port that a connection holds with the same remote end; `busy` with no free slot; `messageTooLong` when the link or the transmit buffer is too small for a 64-byte segment |
| `Result<uint32> SendTcp(TcpSocket, std::span<const uint8>)` | the bytes the ring took | Queues data in the send ring, and sends what the window allows. The ring takes what fits, so a count below the size of the data is normal. `busy` when the ring is full and takes nothing; `connectionClosed` after `ShutdownTcp()` and in the closed state; the stored error after a failure; `notExist` for a stale handle |
| `Result<uint32> ReceiveTcp(TcpSocket, std::span<uint8>)` | the bytes taken | Takes the bytes of the receive ring. `timeout` when no bytes have come yet; `connectionClosed` after the peer's FIN, once the ring is empty; the stored error after a failure, once the ring is empty; `notExist` for a stale handle. The bytes come first, also after an error |
| `ResultStatus ShutdownTcp(TcpSocket)` | `ok` | Ends the send side. The FIN follows the queued data and goes out at once. After it, `SendTcp()` gives `connectionClosed`, and `ReceiveTcp()` still takes bytes. In SYN-SENT the connection is deleted at once. Also the stored error, `connectionClosed` in the closed state, and `notExist` |
| `ResultStatus CloseTcp(TcpSocket)` | `ok`, or `notExist` | The application lets go of the handle, and the handle is stale at once. Queued data still goes out, then the FIN. If received bytes are unread, the connection closes at once and a RST goes to the peer. The slot is free when the connection has closed |
| `ResultStatus AbortTcp(TcpSocket)` | `ok`, or `notExist` | Ends the connection at once. A RST goes to the peer when the state has a connection to tear down, and the slot is free at once. The RST goes out like any segment: with no ARP entry for the next hop it waits for the reply, and it is lost when the link or the pending table refuses it |
| `Result<TcpStatus> StatusOf(TcpSocket) const` | the status, or `notExist` | Reads the state, the error, the bytes that `ReceiveTcp()` takes now, and the room that `SendTcp()` has now |
| `TcpStatistics GetTcpStatistics() const` | the counters | Exists with `Tcp()` and `Statistics()`. See [Statistics](#tcp-statistics) |

`TcpSocketSettings` is the last argument of `ConnectTcp()`. Each field has a default, so `{}` is a valid argument:

| Field | Default | Meaning |
|-------|---------|---------|
| `noDelay` | `false` | Turns off the Nagle algorithm (RFC 1122 section 4.2.3.4) |
| `connectTimeoutMs` | `180000` | The time the handshake may last before the connection fails with `connectionTimedOut`. A value of 0, or above 2147483647, is refused by `ConnectTcp()` with `invalidParameter`. RFC 1122 section 4.2.3.5 asks for at least three minutes for a SYN |
| `keepAliveMs` | `0` | The idle time before the first keep-alive probe (RFC 1122 section 4.2.3.6). 0 turns keep-alive off, and a value above 2147483647 is refused by `ConnectTcp()` with `invalidParameter`. Later probes follow every 10 seconds, and when none is answered for the give-up time, the connection fails with `connectionTimedOut` |
| `localPort` | `0` | The local port that the caller asks for. 0 lets the interface choose one, in the ephemeral range (RFC 6056 section 3.3.3). A port that a connection holds with the same remote end gives `addressAlreadyInUse` |

`TcpStatus` is what `StatusOf()` returns:

| Field | Meaning |
|-------|---------|
| `state` | The `TcpState` of the connection |
| `error` | `ok`, or the status that failed the connection. The connection keeps its slot until `CloseTcp()` |
| `readable` | The bytes that `ReceiveTcp()` takes now |
| `writable` | The bytes that `SendTcp()` accepts now. 0 after a failure, after `ShutdownTcp()`, and in the closed state |
| `peerClosed` | `true` once the peer's FIN has been taken |
| `peer` | The remote endpoint |
| `localPort` | The local port, the one the interface chose or the caller gave |

`TcpState` has these values, in the order of RFC 9293 figure 5:

| Value | Meaning |
|-------|---------|
| `closed` | No connection. A free slot is closed, and so is a connection that has ended |
| `synSent` | The SYN is sent, and no answer has come |
| `synReceived` | A SYN has come in a simultaneous open, and our SYN is sent |
| `established` | The handshake is done, and data can go both ways |
| `finWait1` | Our FIN is sent, and it is not yet acknowledged |
| `finWait2` | Our FIN is acknowledged, and the peer's FIN has not come |
| `closeWait` | The peer's FIN has come, and our side is still open |
| `closing` | Both FINs are sent, and our FIN is not yet acknowledged |
| `lastAck` | The peer's FIN has come, and our FIN is sent and not yet acknowledged |
| `timeWait` | The connection is closed on our side and waits 2 MSL (RFC 9293 section 3.6.1). It keeps its slot until then |

### How a Connection Lives

`ConnectTcp()` returns at once. The application sees the connection open when `StatusOf()` gives `established`, which happens in a `Poll()` after the SYN-ACK has come. A loop calls `Poll()`, then reads the status, and so the handshake takes as many passes as the link needs.

Data goes out in `SendTcp()`, which takes what the send ring has room for. When the ring is full it returns `busy`, and the application tries again after the next `Poll()` has moved the data out. Data comes in through `Poll()`. `ReceiveTcp()` returns `timeout` until bytes are in the ring. When the peer has sent its FIN and the ring is empty, it returns `connectionClosed`.

The three ways to end the connection differ in what the peer sees:

- `ShutdownTcp()` sends the FIN after the queued data, and the application may still read until the peer's FIN comes. Use it for a half close.
- `CloseTcp()` lets go of the handle. The queued data goes out, then the FIN. If there are unread bytes, the connection does not wait: it closes at once and sends a RST.
- `AbortTcp()` sends a RST at once and frees the slot at once. It is for a connection that must end now.

After `CloseTcp()` or `AbortTcp()`, every call on the handle gives `notExist`, until the generation of its slot comes back to the handle's: a stale handle kept while 32768 connections of its slot come and go can name a new one, as with `UdpSocket`. A handle is valid only with the interface that gave it, and another interface cannot refuse it. A connection that failed keeps its slot and its error until `CloseTcp()` is called on it, so a failed connection cannot be taken over by a new one while the application still holds it.

### What Ends a Connection

| What happens | Status that the application sees |
|--------------|----------------------------------|
| No answer to the SYN, or no completed handshake, within `connectTimeoutMs` | `connectionTimedOut`, or the soft error stored before it (see below) |
| No progress for `TcpGiveUpMs()` (RFC 1122 section 4.2.3.5), or no answer to the keep-alive probes for that long | `connectionTimedOut`, or the stored soft error. A connection that the application had closed sends a RST when it gives up |
| A RST from the peer | `connectionReset`. The exceptions: a RST with an ACK in SYN-SENT, and a RST in SYN-RECEIVED, give `connectionRefused`. A RST in CLOSING, LAST-ACK or TIME-WAIT closes the connection with no error when the send ring is empty, and with `connectionReset` when text is still in it |
| An ICMP Destination Unreachable with code 2 or 3 that quotes a segment, while the connection is in SYN-SENT | `connectionRefused` at once |
| The same ICMP codes in any other state, and ICMP codes 0, 1 and 5 (network, host and source route unreachable) | A soft error: `connectionRefused`, or `networkIsUnreachable`. It is reported only when the connection then gives up, and it is forgotten when new data is acknowledged |
| `SetAddress()` to another address, or `ClearAddress()` | `networkDroppedConnection`. Nothing is sent for the connection |
| `AbortTcp()` or `CloseTcp()` by the application | No error. The handle is stale |

An ICMP error acts on a connection only when the segment it quotes is one of the connection's, from our address to its remote end, and its sequence number is in flight, between SND.UNA and the highest number sent (RFC 5927 section 4.1). Any other ICMP error is counted in `icmpIgnored`.

An ICMP Destination Unreachable with code 4 (fragmentation needed) does not end a connection. It lowers the segment size to the next-hop MTU less 40 bytes, and the data is sent again in smaller segments. A next-hop MTU of 0 (a router with no next-hop MTU, RFC 1191 section 5) or below 68 is ignored. A value below 576 is taken as 576, which is the 536-byte segment that every host must take plus 40.

### Poll

`Poll()` takes every waiting frame. Then it runs the ARP timers, and after them the timers and the output of each open connection. The output of a connection sends every segment that it is due, and stops at the first segment that the link refuses. That segment is asked for again in the next pass. A refused reset is the exception: it is sent once, and it is lost when the link refuses it.

Poll as often as the loop allows. The timers have a resolution of 1 millisecond. When `Poll()` runs late, each timer is handled once at that call. A late call retransmits once and doubles the timeout once, and it ends the give-up time or TIME-WAIT when their time has passed. It does not catch up on the missed periods. Frames that wait on the link are taken only by `Poll()`, and a frame the link drops is sent again by the peer.

### Limits

- With `Tcp(1)` and `TcpTimeWait(0)`, the active closer keeps the only slot in TIME-WAIT for 2 MSL, 60 seconds by default, and `ConnectTcp()` returns `busy` until then. With the default TIME-WAIT table of 4 entries, the slot of a connection that the application let go is free at once, and its four-tuple is kept in the table for 2 MSL.
- An incoming SYN gets a reset, since there is no listener. So only `ConnectTcp()` opens a connection.
- Every datagram carries DF, since the stack does not fragment (see [IPv4](#ipv4)). A path with an MTU below 576 bytes, or a router that sends no next-hop MTU, makes the segments too large for it, so the connection ends at the give-up time. The stack does not shorten its segments below 536 bytes.
- A segment that arrives out of order is dropped, and the peer sends it again. A lossy path slows the transfer for that reason. The retransmission timeout doubles with each loss, up to 60 seconds, and comes down only with a new round-trip sample (RFC 6298 section 5). Between two stacks that both drop such segments, on a path that loses several percent of the frames, a transfer can pause for a minute, and the default give-up time of 100 seconds can end it. Raise `TcpGiveUpMs()` for such a path. `TcpOutOfOrder()` avoids that pause: the segments beyond RCV.NXT are kept in the receive ring, so the transfer does not wait for them to come again. In the fault test of this module (four mixes of loss, reordering, duplicates and bit errors, eight seeds each, 300 KB each way), the longest of the 32 runs took 183 s without the option and 9 s with it at both ends. The option costs 780 bytes of text and 44 bytes of RAM per connection on Cortex-M4 (948 bytes of text on Cortex-M0+).
- The MSS option that we send is the smaller of the link's MTU less 40 and the receive ring. We send segments of at most the smallest of the MTU less 40, the transmit buffer less 54 and half the send ring: two full segments fit into the ring, so Nagle does not hold the second one until the first is acknowledged (RFC 9293 section 3.7.4). A ring of 2048 bytes gives segments of 1024 bytes. We also send at most the peer's MSS option. Without that option the peer's size is 536 bytes. An MSS option below 64 counts as 64: RFC 9293 section 3.7.1 gives no floor, and a smaller size would let a peer make us send one byte per segment. So a segment can be larger than an option of 1 to 63 bytes. A link or buffer that is too small for 64-byte segments makes `ConnectTcp()` refuse with `messageTooLong`.

### Example

The example is a client. It connects to a peer at 192.168.1.2, port 7, and sends four bytes. It reads the reply until the peer's FIN, and then closes the handle. It has no blocking call: `RunExchange()` calls `Poll()`, and then `StepExchange()`, until the exchange is done or has failed. `StepExchange()` makes the changes that the state allows, and it returns at once. Each status that a call returns is handled, and a failure at any step is returned to the caller.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


inline constexpr auto BuildTcpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Tcp(1U);
}


using TcpInterface = TcpIp::Interface<&BuildTcpInterface>;


// The steps of the exchange. Each one is taken by a call that does not wait.
enum class ExchangeStep : uint8 {
	connecting,
	sending,
	receiving,
	done
};


// One exchange with the peer: the request goes out, and the reply is read up to the peer's FIN.
struct TcpExchange {
	TcpIp::TcpSocket socket;
	ExchangeStep step = ExchangeStep::connecting;
	std::size_t sent = 0U;
	std::size_t received = 0U;
	std::array<uint8, 256U> reply{};
};


inline constexpr std::array<uint8, 4U> exchangeRequest = { 0x50U, 0x49U, 0x4EU, 0x47U };


// Sets the address of the interface, and opens the connection to 192.168.1.2, port 7. The SYN goes out in this call, or waits for the reply of
// the next hop.
inline ResultStatus StartExchange(TcpInterface& stack, TcpExchange& exchange) {
	ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
	if (addressed != ResultStatus::ok) {
		return addressed;
	}

	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 10000U;
	Result<TcpIp::TcpSocket> opened = stack.ConnectTcp(Endpoint{ Ipv4Address(192, 168, 1, 2), 7U }, settings);
	if (opened.IsErr()) {
		return opened.Error();
	}

	exchange.socket = opened.Value();
	return ResultStatus::ok;
}


// One step of the exchange, called after each Poll(). It makes the change that the state allows, and it returns at once. After a
// status other than ok the caller ends the connection.
inline ResultStatus StepExchange(TcpInterface& stack, TcpExchange& exchange) {
	Result<TcpIp::TcpStatus> status = stack.StatusOf(exchange.socket);
	if (status.IsErr()) {
		return status.Error();
	}

	if (status.Value().error != ResultStatus::ok) {
		return status.Value().error;
	}

	// The handshake is over once the state has left SYN-SENT and SYN-RECEIVED. The peer's data and FIN may have come in the same Poll(), so
	// the state can already be CLOSE-WAIT here.
	if (exchange.step == ExchangeStep::connecting) {
		if (status.Value().state == TcpIp::TcpState::synSent || status.Value().state == TcpIp::TcpState::synReceived) {
			return ResultStatus::ok;
		}

		exchange.step = ExchangeStep::sending;
	}

	if (exchange.step == ExchangeStep::sending) {
		std::span<const uint8> rest(exchangeRequest.data() + exchange.sent, exchangeRequest.size() - exchange.sent);
		Result<uint32> accepted = stack.SendTcp(exchange.socket, rest);
		if (accepted.IsErr()) {
			if (accepted.Error() == ResultStatus::busy) {
				return ResultStatus::ok;
			}

			return accepted.Error();
		}

		exchange.sent += accepted.Value();
		if (exchange.sent == exchangeRequest.size()) {
			exchange.step = ExchangeStep::receiving;
		}

		return ResultStatus::ok;
	}

	if (exchange.step == ExchangeStep::receiving) {
		if (exchange.received == exchange.reply.size()) {
			return ResultStatus::messageTooLong;
		}

		std::span<uint8> room(exchange.reply.data() + exchange.received, exchange.reply.size() - exchange.received);
		Result<uint32> taken = stack.ReceiveTcp(exchange.socket, room);
		if (taken.IsOk()) {
			exchange.received += taken.Value();
			return ResultStatus::ok;
		}

		if (taken.Error() == ResultStatus::timeout) {
			return ResultStatus::ok;
		}

		if (taken.Error() != ResultStatus::connectionClosed) {
			return taken.Error();
		}

		// The peer's FIN came after its last byte, so the reply is complete. The handle is closed, and the FIN follows.
		ResultStatus closed = stack.CloseTcp(exchange.socket);
		if (closed != ResultStatus::ok) {
			return closed;
		}

		exchange.step = ExchangeStep::done;
	}

	return ResultStatus::ok;
}


// The application's loop: one Poll() of the interface, then one step of the exchange, until the exchange is done or has failed. The loop waits
// for nothing itself, so the application may run other work between the calls.
inline ResultStatus RunExchange(TcpInterface& stack) {
	TcpExchange exchange;
	ResultStatus started = StartExchange(stack, exchange);
	if (started != ResultStatus::ok) {
		return started;
	}

	while (exchange.step != ExchangeStep::done) {
		stack.Poll();
		ResultStatus stepped = StepExchange(stack, exchange);
		if (stepped != ResultStatus::ok) {
			// The slot stays taken until the handle is let go, also after a failure.
			static_cast<void>(stack.AbortTcp(exchange.socket));
			return stepped;
		}
	}

	return ResultStatus::ok;
}
```

### TCP Statistics

With `Tcp()` and `Statistics()`, `GetTcpStatistics()` returns the 8 counters of `TcpStatistics`. Each counts a segment or an event once:

| Counter | Counts |
|---------|--------|
| `connectionsOpened` | Each `ConnectTcp()` that opens a connection |
| `connectionsFailed` | Each connection whose error goes from `ok` to a status, once, wherever it happens |
| `segmentsSent` | Each TCP segment that the module gives to IPv4 and that IPv4 takes, resets included: the answer to a segment with no connection, the RST of `AbortTcp()`, and the RST of a connection's output. A segment that waits for an ARP reply counts as sent |
| `segmentsReceived` | Each segment that decodes, with a good checksum |
| `segmentsRetransmitted` | Each segment of `segmentsSent` that the connection marks as a retransmission |
| `segmentsDroppedBadChecksum` | Each segment whose checksum does not verify |
| `resetsSent` | Each RST that the stack sends, whatever its cause: an answer to a segment with no connection, the RST of `AbortTcp()`, or the RST of a connection's output |
| `resetsReceived` | Each RST that decodes, whether or not it is accepted |

Each reset that the module sends is counted in `segmentsSent` and in `resetsSent`.

### RFCs

The sections are the ones that the code cites in its comments.

| RFC | Sections | Used for |
|-----|----------|----------|
| RFC 9293 | 3.1, 3.3.1, 3.3.2, 3.4, 3.4.2, 3.5.2, 3.6, 3.6.1, 3.7.1, 3.7.4, 3.8.6.1, 3.8.6.2.1, 3.8.6.2.2, 3.8.6.3, 3.9.1, 3.10.1 to 3.10.5, 3.10.7 (with 3.10.7.1, 3.10.7.3 and 3.10.7.4) | The segment, the variables, the states, the sequence numbers, the close and the reset, the MSS, Nagle, the windows and the delayed ACK, the calls and the arrival of a segment |
| RFC 5961 | 3, 4, 5, 7 | The checks against blind resets, SYNs and ACKs, and the challenge ACK limit |
| RFC 6298 | 2.1, 2.2, 2.4, 2.5, 3, 5.3, 5.5, 5.7 | The retransmission timeout, its minimum and maximum, and Karn's rule |
| RFC 5681 | 2, 3.1, 3.2, 4.1, 4.2 | The congestion window, the initial window, fast retransmit, and the restart after idle |
| RFC 6582 | 3.2 | The NewReno fast recovery |
| RFC 6528 | 3 | The initial sequence number |
| RFC 6056 | 3.3.3 (algorithm 3) | The ephemeral port |
| RFC 6335 | 6 | The ephemeral range, 49152 to 65535 |
| RFC 1122 | 3.2.2, 4.2.2.13, 4.2.3.4, 4.2.3.5, 4.2.3.6, 4.2.3.9 | The ICMP rules, the reset of unread bytes, Nagle, the give-up time, keep-alive, and the soft errors |
| RFC 1191 | 5, 6.4 | A router with no next-hop MTU, and the lowering of the segment size |
| RFC 5927 | 4.1 | The check of the quoted sequence number of an ICMP error |
| RFC 2525 | 2.17 | The reset of a close with unread data |
| RFC 792 | (codes) | The Destination Unreachable codes |

## DNS Client

`DnsClient` resolves a host name to an IPv4 address over the UDP sockets of an interface (RFC 1035). It is in `DnsClient.h`, and its codec, the names and the messages, is in `DnsMessage.h`. The client is `TcpIp::DnsClient<InterfaceType, CacheEntries = 0, MaxCachedNameLength = 64, StatisticsEnabled = false>`. It needs an interface built with `Udp()`; without it the build fails with "TcpIp: DnsClient needs an interface built with Udp()". It uses only the public UDP calls, `OpenUdp`, `SendTo`, `ReceiveFrom` and `CloseUdp`, so it does not depend on the interface's internals.

### API

- `DnsClient(InterfaceType& stack, uint32 (*randomFunction)())` takes the random function that gives the query id and the source port.
- `SetServers(Ipv4Address primary, std::optional<Ipv4Address> secondary)` sets the servers. A resolution that runs keeps them, and a change applies from its next transmission.
- `Start(hostname)` begins one resolution. It returns `ok` when the resolution has begun or has finished at once (an IPv4 literal, or a cached name), `busy` while one runs, `notReady` when no primary server is set, and the status that refused the query otherwise.
- `Poll()` takes the waiting responses and runs the timers. It does not poll the interface: the caller polls the interface and the client from one task, as for `DatagramPort`.
- `GetState()` gives `DnsState::idle`, `resolving` or `finished`. `GetResult()` gives `Result<Ipv4Address>` once the state is `finished`, and `notReady` before.
- `Resolve(hostname, timeoutMs)` is the blocking form. It loops over `interface.Poll()` and `Poll()` on the interface's clock, and it does not sleep. At the timeout it drops the resolution and returns `timeout`.
- `Cancel()` ends the resolution that runs, without a result: its socket is closed, the state is `idle` again, and a new `Start()` is accepted. The counters do not change. With no resolution running it does nothing. A caller that stops polling a resolution must cancel it, since nothing else moves it on. `SocketPort` cancels its own resolution when its deadline passes.
- `GetStatistics()` gives the counters of `DnsStatistics` when `StatisticsEnabled` is set.

One resolution runs at a time. A second `Start()` while one runs returns `busy`.

### Each Query

Each resolution opens one socket on a random source port from 49152 to 65535 (RFC 6056 section 3; the ephemeral range of RFC 6335 section 6). It sends its query with a random 16-bit id (RFC 5452 section 4.1), with RD set, and the question is an A record in class IN. If the port is taken, the client tries another random port, up to four times. The socket is closed when the resolution ends.

A retransmission repeats the same query, with the same id and port. The sends are at 0 s, 1 s, 3 s and 7 s, and the waits after them are 1 s, 2 s, 4 s and 4 s. The sends alternate between the primary and the secondary, the primary first, when a secondary is set. When the last wait ends, at 11 s, the resolution ends with `timeout`.

### Acceptance

A response is used only when all of these hold (RFC 5452 section 3). The first rule that a datagram breaks is the one that counts it:

- it comes from port 53 of a server that this resolution has sent its query to (RFC 5452 section 3: the response comes from the address the query went to);
- its id is the query's id (RFC 5452 section 4.1);
- QR is 1 (RFC 1035 4.1.1);
- its question is the query's question: the name compared without case (RFC 1035 2.3.3), with the type A and the class IN (RFC 5452 section 3).

A response that passes these and then cannot be read (a record that runs past the message, an A record whose RDLENGTH is not 4, or a datagram larger than the 512-byte buffer of RFC 1035 2.3.4) is ignored and counted as malformed. The counters are `responsesIgnoredWrongSource`, `responsesIgnoredWrongId`, `responsesIgnoredNotResponse`, `responsesIgnoredQuestion` and `responsesIgnoredMalformed`. A datagram to another port of ours never reaches the client, and the interface answers it with Port Unreachable.

### Answers and Statuses

| Response | Status |
|----------|--------|
| An A record of class IN for the name, or of the end of a CNAME chain inside the response (RFC 1034 3.6.2) | `ok` with the address |
| RCODE 3 (NXDOMAIN) | `notFound`, counted in `nxdomain` |
| Any other RCODE other than 0, such as SERVFAIL | `serviceUnavailable` |
| RCODE 0 with no A record for the name (NODATA) | `notFound` |
| TC set, and no usable A record | `messageTooLong` |
| More than 8 CNAMEs in the chain | `protocolError` |
| No answer by the last wait | `timeout` |
| `Start()` of a name with no primary server set | `notReady` |

The chain is followed inside the one response, up to 8 CNAMEs. Records of other types and classes are passed over. Every failure counts once in `failures`.

### Compression Defences

Names are read with the pointers of RFC 1035 4.1.4, and a message built to abuse them is refused, not followed:

- a pointer must point before its own position, so a forward pointer, and a pointer to itself, are refused;
- a name has at most 16 pointers, which stops a loop that goes backward through labels and pointers;
- the expanded name is at most 255 bytes on the wire;
- a pointer outside the message, a label that runs past the message, and the reserved label types 0x40 and 0x80 are refused.

A name that the caller gives is checked too (RFC 1035 2.3.1 and 2.3.4): a label is 1 to 63 bytes, the name is at most 255 bytes on the wire, and only letters, digits and hyphens are allowed. A trailing dot is accepted.

### Cache

With `CacheEntries` above 0, the client keeps each positive answer for its time to live, the least of the records in the chain, capped at one hour. A time to live of 0, or one with the top bit set (RFC 2181 section 8), is not kept. The full name is kept, not a hash, and a name longer than `MaxCachedNameLength` bytes on the wire is not kept. A hit inside the time to live sends no query, and it matches the name without its case. When the cache is full, the entry that expires first is replaced. With `CacheEntries` 0 the cache type is empty and costs no storage.

The cost of the client over the baseline of the size table, on an interface with `Udp(2)` at -Os, is 7490 bytes of text and 7360 of RAM on a Cortex-M4, and 8234 and 7360 on a Cortex-M0+, without the cache. A four-entry cache adds 304 bytes of text and 320 of RAM on the M4, and 384 and 320 on the M0+.

### Not Done in This Stage

- There is no TCP fallback. A truncated response with no A record ends with `messageTooLong`.
- A CNAME target is not queried again. The chain must be inside one response.
- There is no AAAA query, and no EDNS. The query is 512 bytes at most.
- There is one resolution at a time, and no retry of a resolution that failed.

### Example

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <optional>


uint32 NowMs();
uint32 RandomValue();


inline constexpr auto BuildDnsExample() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(2);
}


using DnsExampleInterface = TcpIp::Interface<&BuildDnsExample>;


// Resolves example.com through the primary server 192.168.1.1, blocking for at most 5 seconds, and returns its address or the status that ended it.
inline Result<Ipv4Address> ResolveExample(DnsExampleInterface& stack) {
	TcpIp::DnsClient<DnsExampleInterface> dns(stack, &RandomValue);
	dns.SetServers(Ipv4Address(192, 168, 1, 1), std::nullopt);
	return dns.Resolve("example.com", 5000U);
}
```

## DHCP Client

`DhcpClient<InterfaceType>` in `DhcpClient.h` is the client of RFC 2131, with the options of RFC 2132 (`DhcpMessage.h` holds the codec). It needs an interface built with `Udp()`, since it runs on one UDP socket on port 68, and it keeps its state in one object. Its functions never block: `Poll()` takes the replies that are waiting and runs the timers, and the application calls it from the same task as the interface's `Poll()`.

| State | Meaning |
|-------|---------|
| `init` | No lease. A transient state: `EnterInit()` sends the DHCPDISCOVER at once and the client is in `selecting` |
| `selecting` | DHCPDISCOVER sent; waits for an offer (RFC 2131 section 4.4.1) |
| `requesting` | DHCPREQUEST for the offer sent, broadcast, with options 50 and 54; waits for the ACK or NAK of the selected server (section 4.3.2) |
| `bound` | Leased; the address is set on the interface |
| `renewing` | T1 has passed; DHCPREQUEST unicast to the lease's server, with ciaddr set (section 4.4.5) |
| `rebinding` | T2 has passed; DHCPREQUEST broadcast, and any server may answer (section 4.4.5) |

Its events, passed to `SetEventHandler()`, are `bound`, `renewed`, `lost` (the lease expired) and `negativeAcknowledged`.

**Replies.** A reply is used only when it is a BOOTREPLY with the current transaction identifier, the interface's hardware address in chaddr, and option 53 (RFC 2131 section 4.1). An offer is taken in `selecting` only, with option 54 and a usable yiaddr. An ACK or NAK is taken in `requesting` and `renewing` only from the server that was selected, and in `rebinding` from any server. A NAK clears the address and restarts from `init` with a new transaction identifier. Every reply that is not used is counted under the first reason it fails.

**Timers.** The first DHCPDISCOVER and each DHCPREQUEST are resent on the backoff of RFC 2131 section 4.1: 4 seconds, doubled up to 64, with a jitter of plus or minus 1 second from the random function. After six sends the client restarts from `init`. The lease's times are T1 and T2 from options 58 and 59; without them T1 is half the lease and T2 is seven eighths of it. Each is capped by the lease, and T1 by T2. A lease under 60 seconds is raised to 60. A lease of 0xFFFFFFFF is infinite, and then no timer runs. A renewal or rebinding is resent after the greater of 60 seconds and half the time left to its deadline (section 4.4.5). At the expiry the address is cleared, the client raises `lost` and restarts from `init`.

**Lease.** The netmask is option 1; without it the classful mask of the address is used, which is a choice of this stage, since RFC 2131 requires option 1 only when it is sent. The router is option 3's first address, and it is kept only when it lies on the lease's subnet. The DNS servers are the first two of option 6, read with `GetDnsServers()`. `SetAddress()` sends one gratuitous ARP for the new address.

**The interface hook.** The interface built with `Dhcp()` does two things it does not do for other sockets, and the client uses both on its one socket. Without `Dhcp()` none of this code is built, and `DhcpClient` refuses such an interface at compile time:

- `MarkUnaddressed(socket)` is called by the client on its socket. With no address, only that socket may send, and only to the limited broadcast, from 0.0.0.0 (RFC 2131 section 4.1; RFC 1122 section 3.2.1.3). Every other send with no address is still `notReady`.
- With no address, a datagram is taken only when it is sent to the limited broadcast on the marked socket. Any other frame is counted as not for us.
- `InterfaceType::statisticsEnabled` is a public constant, so the client's counters exist only with `Statistics()`.

**The limits of this stage.** These are not done yet:

- INIT-REBOOT (section 4.3.2) is not implemented: a client that restarts does not ask for its last address.
- The duplicate-address check (DHCPDECLINE and the ARP probe of RFC 5227) belongs to the RFC 5227 module, which is a later stage.
- Option 52 (overload) is not parsed, so the `sname` and `file` fields are ignored. The client does not send options 12 or 57.
- The random startup delay of section 4.4.1 is skipped, so the first DHCPDISCOVER goes out at `Start()`.
- `Start()` clears any address the interface has, since the client owns the address while it runs. `Release()` sends DHCPRELEASE and stops the client.
- The client is not a server: the server is [DHCP Server](#dhcp-server).

The size of the client on `Udp(2)`, without `Statistics()`, is in the `ConfigInterfaceDhcp` row of `size/`: 9696 bytes of text and 7272 of RAM on a Cortex-M4, and 10452 of text on a Cortex-M0+.

```cpp
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


inline constexpr auto BuildApplicationInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Udp(2U).Dhcp().Statistics();
}


using ApplicationInterface = TcpIp::Interface<&BuildApplicationInterface>;
using ApplicationClient = TcpIp::DhcpClient<ApplicationInterface>;


// The client starts once, and the task then runs the same step for ever: the interface takes the frames that waited, then the client takes
// its replies and runs its timers. Both are called from this one task.
inline ResultStatus StartAddressing(ApplicationClient& client) {
	return client.Start();
}


inline void AddressingStep(ApplicationInterface& networkInterface, ApplicationClient& client) {
	networkInterface.Poll();
	client.Poll();
}
```

## DHCP Server

`DhcpServer<InterfaceType, Leases>` in `DhcpServer.h` is the server of RFC 2131 section 4.3, with the options of RFC 2132. It leases addresses to the clients of the interface's link from a pool of `Leases` consecutive addresses (1 to 254). It needs an interface built with `Udp()` and `DhcpServer()`: the server's socket is the one on port 67, marked by the interface, and it is the only socket that takes a datagram from 0.0.0.0 to the limited broadcast. Its functions never block: `Start()` opens the socket, `Poll()` takes the messages that are waiting and runs the lease timers, and `Stop()` closes the socket. The application calls `Poll()` from the same task as the interface's `Poll()`, after it.

`Start()` needs the interface's address. It returns `invalidParameter` when a pool address is not a host address of the interface's subnet (the network address, the broadcast address, the interface's own address, or an address outside the subnet), or when the lease is below 60 seconds, and `addressAlreadyInUse` when another socket holds port 67.

| Message | Answer |
|---------|--------|
| DISCOVER | OFFER. The address is chosen as RFC 2131 section 4.3.1 gives: the client's own binding, the requested address when it is free, an address never used, then the free address whose hold ended first. An offer holds it for 30 seconds and sends no lease event. With no free address, no answer |
| REQUEST with a server identifier (SELECTING) | ACK for the address that option 50 names, when the slot of that address is bound to the client: offered, leased or free again after its offer or lease ended, so a repeated REQUEST, and a REQUEST after the offer has ended, get the same ACK. Any other REQUEST gets NAK, also for a slot that another client has taken or that was declined. A server identifier that is another server's frees this server's offer and gets no answer. A server identifier that is not four bytes is malformed and gets no answer |
| REQUEST with option 50 or with ciaddr (INIT-REBOOT, RENEWING, REBINDING) | ACK when the client's binding has that address, else NAK. An address off the server's subnet gets a NAK. A client with no binding gets no answer, unless the server is authoritative: then ACK for a free address and NAK for a taken one |
| DECLINE with this server's identifier, from the client that holds the address as an offer or a lease | The address is held for 600 seconds, its lease, if any, ends, and the slot forgets its client, so the client gets another address at once. Any other DECLINE is ignored |
| RELEASE with this server's identifier and the bound address in ciaddr | The lease ends. The binding stays, so the client gets the same address back |
| INFORM | ACK to ciaddr with the parameters and no lease time, no renewal time, no rebinding time and no yiaddr. A ciaddr that is not a host address of the server's subnet (the network address, the broadcast address, or an address off the subnet) gets no answer |

A message is ignored when it has a relay address (giaddr), is not a BOOTREQUEST, has a hardware type other than Ethernet or a hardware length other than 6, or has no option 53. A message that is truncated, or that does not decode, is counted as malformed.

**Who may send.** A message is served only when it passes the checks of its sender and addresses. A message that fails one is not answered, changes nothing, and is counted as ignored (`messagesIgnored`), and as received under its type:

- The source address of the datagram is 0.0.0.0 or an address of the interface's subnet.
- The hardware address (chaddr) is a unicast address: not zero, and without the group bit.
- ciaddr is zero in a DISCOVER, in a DECLINE, in a REQUEST with a server identifier (SELECTING) and in a REQUEST with option 50 (INIT-REBOOT): RFC 2131 section 4.3.2 and Table 5.
- In a REQUEST that carries ciaddr (RENEWING, REBINDING) and in an INFORM, the source is 0.0.0.0 or ciaddr. In a RELEASE the source is ciaddr: RFC 2131 Table 5 gives ciaddr as the client's address for these messages.
- An INFORM is answered only when ciaddr is a host address of the subnet.

The source checks are rules of this server, which RFC 2131 does not state: they keep a host of another network from making the server send to an address of its choice, or fill the ARP table of the interface.

**Bindings.** A slot is one address of the pool. Its client is the client identifier (option 61) when it is 2 to 24 bytes, and otherwise the hardware address (RFC 2131 section 4.2). An identifier never equals a hardware address, even when the bytes match. A slot holds one of an offer, a lease or a decline, or nothing. A binding stays with its slot after its hold ends. A declined slot is unbound, so a client holds at most one slot at a time. The bindings are in RAM: after a restart the server has none. A server that is not authoritative must stay silent for an unknown client (RFC 2131 section 4.3.2), so another server on the wire can answer. With `DhcpServerSettings::authoritative` (off by default) the server answers such a request with ACK for a free address and NAK for a taken one. That departs from the MUST of RFC 2131 section 4.3.2 on purpose: it is for a link where this server is the only server, so that a PC gets its old address back after a restart of the device.

**Destination of an answer.** As RFC 2131 section 4.1 gives it: a NAK goes to the broadcast address; a reply with ciaddr set goes to ciaddr; a client that set the broadcast flag gets the broadcast; otherwise the reply goes to the client's hardware address and to yiaddr. A reply to a client's hardware address is sent at once with `SendToMac`: no ARP request is sent and no pending slot is taken. This holds for a reply to ciaddr too, whose IP destination stays ciaddr, so a client whose address is not in the ARP cache is answered in the same step. A message with a relay address (giaddr) is ignored, since the server serves its own link.

**Options.** An OFFER and an ACK of a lease carry 53, 54, 51 (the lease), 58 (T1, half the lease), 59 (T2, seven eighths of it), 1 (the subnet mask), 3 and 6 when they are set, and 61 as the client sent it (RFC 6842 section 3). An INFORM carries the same without the lease options. A NAK carries 53, 54 and 61 only (Table 3 of RFC 2131 section 4.3). Every reply is padded to 300 octets, the BOOTP minimum of RFC 1542 section 2.1. The padding is a practical choice of this server, not a rule of RFC 2131.

**Settings.** `DhcpServerSettings` has `firstAddress`, `leaseSeconds` (60 or more, or 0xFFFFFFFF for an infinite lease, which is then never ended by the clock), `router` (option 3, sent when not zero), `dnsServers` (option 6, the entries that are not zero, none when they are all zero) and `authoritative` (off by default; it departs from RFC 2131 section 4.3.2, see Bindings).

**Events.** `SetLeaseHandler()` takes a function of the address, the client's hardware address and whether the lease is active. It may call `Stop()`, and it must not call `Start()`. It is called from `Poll()` when a lease is acknowledged or renewed (active), and when a lease ends (not active): by a RELEASE, a DECLINE, its expiry, or a change of the pool. An offer or a declined address gives no event. `ActiveLeases()` counts the leases in force as of the last `Poll()`. `Start()` with a different first address drops every binding, and an inactive event is given for each lease in force. `Stop()` keeps the bindings, and a `Start()` with the same first address serves the same clients the same addresses.

**Pool and address.** `Poll()` checks the pool again when the interface's address or netmask has changed since the last check. If the pool is no longer a valid pool of the subnet (RFC 1122 section 3.2.1.3), the bindings are dropped with inactive events for the leases in force, and nothing is answered until the pool is valid again.

**Clock.** The lease times run on the interface's clock, read as differences as `DhcpClient` does, so a lease runs across the wrap of the clock. The clock wraps every 49.7 days, so `Poll()` must run at least once in each such span: a longer gap loses time. A lease ends at its time, not before and not after.

**The counters** of `GetStatistics()` exist with `Statistics()` in the interface, and count each message once, under the reason it was handled for.

**The limits of this stage.** These are not done yet:

- Probing an address with an ICMP echo before it is offered (RFC 2131 section 3.1, step 2, a SHOULD): the stack has no echo client.
- A received message shorter than 300 octets is not discarded, though RFC 1542 section 2.1 lists the length among the consistency checks that SHOULD be made on BOOTP messages. The server answers such a message like any other.
- Option overload (RFC 2132 section 9.3): the `sname` and `file` fields are neither read nor written.
- Relay agents: a message with a giaddr is ignored, not answered.
- The server is for one link and one subnet, and one pool. A second pool needs a second server on a second interface.

The size of the server on `Udp(1)`, with `DhcpServer()` and without `Statistics()`, is in the `ConfigInterfaceDhcpServer` row of `size/`: 9596 bytes of text and 6148 of RAM on a Cortex-M4, and 10732 of text on a Cortex-M0+.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DhcpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The application's clock.
uint32 ApplicationNowMs();


inline constexpr auto BuildApplicationInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Udp(2U).DhcpServer().Statistics();
}


using ApplicationInterface = TcpIp::Interface<&BuildApplicationInterface>;
using ApplicationServer = TcpIp::DhcpServer<ApplicationInterface, 4U>;


// The interface has its address already. The server starts on four addresses from 192.168.7.100 with a one-hour lease.
inline ResultStatus StartServer(ApplicationServer& server) {
	TcpIp::DhcpServerSettings settings;
	settings.firstAddress = Ipv4Address(192U, 168U, 7U, 100U);
	settings.leaseSeconds = 3600U;
	return server.Start(settings);
}


// The task runs the same step for ever: the interface takes the frames that waited, then the server takes its messages and runs its timers.
inline void ServingStep(ApplicationInterface& networkInterface, ApplicationServer& server) {
	networkInterface.Poll();
	server.Poll();
}
```

## Status Values

The codecs and the TCP calls use the existing `ResultStatus` values. No value was added. The statuses of the TCP calls are listed with their functions in [TCP Connections](#tcp-connections).

| Case | Status |
|------|--------|
| A packet or frame shorter than its fixed header, or a field that contradicts the rest of the packet: an IPv4 header length below 5 words or past the data, a total length below the header or past the data, a UDP length below 8 or past the payload, a TCP data offset below 5 words or past the segment, a TCP option whose length is malformed, a short ARP packet | `invalidData` |
| A checksum that does not verify: an IPv4 header, an ICMP message, a UDP datagram with a non-zero checksum, a TCP segment (a TCP segment with a bad checksum is counted in `segmentsDroppedBadChecksum`) | `checksumMismatch` |
| A variant the codecs do not handle: an ARP hardware or protocol type, length or operation other than the Ethernet/IPv4 request and reply; an IPv4 version other than 4; an EtherType below 0x0600, which is an 802.3 length field, on decode and on encode; IPv4 options on encode | `notSupported` |
| An encode into a buffer too short for the packet | `bufferOverflow` |
| An encode of a value out of range: an IPv4 fragment offset above 0x1FFF, an IPv4 or UDP total above 65535 | `outOfRange` |

An ICMP type that is not an echo or a Destination Unreachable is not refused: it decodes to its type and code. A Destination Unreachable with an unknown code is decoded as the code it has.

## Example: an Echo Request Through All Layers

This block builds an ICMP echo request, puts it in an IPv4 datagram and an Ethernet frame, and decodes the frame back the way a receiver does.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Builds an echo request, wraps it in IPv4 and Ethernet, and decodes the frame back to the echo. Returns ok when the identifier and the
// data come back unchanged.
inline ResultStatus EchoRequestRoundTrip() {
	const std::array<uint8, 8> echoData = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };

	TcpIp::IcmpPacket request;
	request.type = TcpIp::IcmpPacket::typeEchoRequest;
	request.identifier = 0x1234;
	request.sequenceNumber = 1;
	request.data = echoData;

	std::array<uint8, 16> icmpBuffer{};
	Result<std::size_t> icmpSize = request.Encode(icmpBuffer);
	if (icmpSize.IsErr()) {
		return icmpSize.Error();
	}

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x1C46;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = Ipv4Address(192, 168, 1, 10);
	datagram.destination = Ipv4Address(192, 168, 1, 1);
	datagram.payload = std::span<const uint8>(icmpBuffer.data(), icmpSize.Value());

	std::array<uint8, 36> datagramBuffer{};
	Result<std::size_t> datagramSize = datagram.Encode(datagramBuffer);
	if (datagramSize.IsErr()) {
		return datagramSize.Error();
	}

	TcpIp::EthernetFrame frame;
	frame.destination = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = std::span<const uint8>(datagramBuffer.data(), datagramSize.Value());

	// 14 + 36 bytes is padded to the 60-byte minimum, so the frame is 60 bytes.
	std::array<uint8, 60> frameBuffer{};
	Result<std::size_t> frameSize = frame.Encode(frameBuffer);
	if (frameSize.IsErr()) {
		return frameSize.Error();
	}

	Result<TcpIp::EthernetFrame> receivedFrame = TcpIp::EthernetFrame::Decode(std::span<const uint8>(frameBuffer.data(), frameSize.Value()));
	if (receivedFrame.IsErr()) {
		return receivedFrame.Error();
	}

	// The payload of the frame is 46 bytes, the datagram's total length cuts it to 36, and the echo is the datagram's payload.
	Result<TcpIp::Ipv4Packet> receivedDatagram = TcpIp::Ipv4Packet::Decode(receivedFrame.Value().payload);
	if (receivedDatagram.IsErr()) {
		return receivedDatagram.Error();
	}

	Result<TcpIp::IcmpPacket> receivedRequest = TcpIp::IcmpPacket::Decode(receivedDatagram.Value().payload);
	if (receivedRequest.IsErr()) {
		return receivedRequest.Error();
	}

	if (receivedRequest.Value().identifier != 0x1234 || receivedRequest.Value().data.size() != echoData.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## Tests

The host tests are in `Common/Protocols/Network/TcpIp/.test/`, and the label is `TcpIp`: `./test.cmd TcpIp -j 2` runs them, and the wiki check of this page runs with them. The labels come from the folder name, so there is no list to add to.

The expected bytes are written out by hand in `.test/Vectors.h`: a captured echo request in a 60-byte Ethernet frame with its padding, an echo reply, a Destination Unreachable, an unknown type, an IPv4 header with options, two fragments, a UDP datagram with a computed zero, and the ARP packets. Each checksum is computed by hand in a comment beside its bytes. No test takes its expected value from an encoder.

| Test | Covers |
|------|--------|
| `TestInternetChecksum` | The RFC 1071 example, odd lengths across calls, the single odd byte, the zero bytes, and the RFC 1624 TTL update against a full recompute |
| `TestEthernetFrame` | The captured frame byte-exact, the padding, the 14-byte lower bound, the 802.3 refusal, and the short buffer |
| `TestArpPacket` | Request, reply and gratuitous ARP byte-exact, the trailing bytes, and every refusal |
| `TestIpv4Packet` | The captured datagram, Ethernet padding past the total length, options, fragments, byte-exact encode, and the header rules |
| `TestIcmpPacket` | Echo request and reply, Destination Unreachable, an unknown type, the checksum, and the short messages |
| `TestUdpPacket` | The captured datagram, a zero checksum, a computed zero sent as 0xFFFF, the length rules, and the pseudo-header |
| `TestInterfacePing` | The first ping through ARP and the second through the cache, byte-exact, the gateway, the missing gateway, and the broadcast destinations |
| `TestInterfaceArp` | The 300-second lifetime, the least recently used replacement, the retries and the drop, the full pending table, and the announcement |
| `TestInterfaceReceive` | The destination filter, broadcast echo requests not answered, fragments, bad checksums, and the unsupported protocols |
| `TestInterfaceAddress` | No address, `ClearAddress()`, and the refused values of `SetAddress()` |
| `TestInterfaceCapture` | A desktop's ARP request and echo request as captured on the wire, answered byte-exact |
| `TestInterfaceStatistics` | Each counter after one frame of each kind, and the sizes of the interface with and without the counters |
| `TestUdpSocket` | A datagram byte-exact with the checksum worked by hand, the answer sent from the cache at once, the ephemeral and bound ports, stale handles, truncation, a full queue, bad and zero checksums, Port Unreachable byte-exact and rate-limited, broadcast and multicast rules, and UDP without `Udp()` |
| `TestDatagramPort` | The `DatagramAdapter` contract between two interfaces end to end, the non-blocking and the timed receive, and the statuses around `Close()` and reopening |
| `TestDnsMessage` | The query byte for byte, the name rules, a response with an A record, a CNAME chain with compression, the compression refusals (forward and self pointers, loops, the 16-pointer limit, pointers past the end, reserved labels, names over 255 bytes), and the case-insensitive compare |
| `TestDnsClient` | The query frame byte for byte, the responses ignored by each acceptance rule, NXDOMAIN, SERVFAIL, a truncated answer, the CNAME chain and its limit, the retransmissions and the timeout on the fake clock, the failover, the IPv4 literal, the cache with its TTL and its cap, the blocking `Resolve`, and `Cancel`, which closes the socket and does not take the late answer to the cancelled query |
| `TestCooperativeRunner` | `Call` returns the function's result on the stack, a zero-timeout `Wait` polls once and asks once, the wait polls before it asks, it returns the last answer at the timeout, and its deadline holds across the wrap of the clock |
| `TestSocketPort` | The `SocketPort` over the stack with a scripted peer on the link: the statuses of `Open` before any packet, a dotted address and a name through the DNS client, the refusal and the silent peer with their deadlines (across the wrap too), a resolution that counts against the connect timeout, a silent resolver that is cancelled so that the next name or `Resolve` answers, a resolver that another resolution holds (busy, not cancelled), `Write` through a ring smaller than its data, a peer that does not read, a reset, `Read` with the bytes before a FIN and before a reset, and `Close` with the ring still full, a read with timeout 0 that takes what has come, a write without room that polls once, a simultaneous open that waits out its timeout, and a write whose deadline does not restart while a slow peer takes bytes |
| `TestSocketPortHttp` | `HttpClient` over `SocketPort`: one GET with the request line and the Host header on the wire, the response in three pieces, and the body read by `ReadBody` |
| `TestSocketListenerPort` | `SocketListenerPort` with a `SocketPort` client on a second stack over one wire: `Accept()` with a limit of 0 and of 50 ms, `busy` with the third connection left in the stack until a slot is closed, the closed slot reused by the next client, `Open()` refused on an accepted connection with its peer kept, the listener's close with the accepted connections kept and a new client refused, the reset of an unaccepted connection, a backlog of 0 counted as 1, two listeners on two ports and `addressAlreadyInUse`, and `SetParameters()` and `Deinitialization()` closing the pooled connections |
| `TestHttpOverStack` | `HttpClient` and `HttpServer` over two stacks on a clean wire: a GET, a POST of 20 KB, a chunked answer, three requests on one connection, two clients at once, and a client that closes in the middle of its body. The simulated time of each exchange is printed |
| `TestHttpOverStackLoss` | The same suite with 1 % of the frames lost in each direction |
| `TestWebSocketOverStack` | The WebSocket client against the route of `HttpServer` over two stacks on a clean wire: the upgrade, text both ways, a binary message of 10 KB both ways, a ping, and the close from each side, with the default time-outs. The simulated time of each exchange is printed |
| `TestWebSocketOverStackLoss` | The same suite with 1 % of the frames lost in each direction |
| `TestMqttOverStack` | The MQTT broker on a `SocketListenerPort` and two clients on socket ports over two stacks on a clean wire: a publish both ways at QoS 0, 1 and 2 with the delivery of each, a keep-alive window of three seconds, and a disconnect |
| `TestMqttOverStackLoss` | The same suite with 1 % of the frames lost in each direction |
| `TestDhcpMessage` | The OFFER decoded to its fields, a DISCOVER encoded byte for byte, the decode refusals, pad and a missing End, and the writer's refusals |
| `TestDhcpClient` | The exchange of DISCOVER, OFFER, REQUEST and ACK byte for byte, the replies for another transaction, client or server ignored, a NAK restarting with a new DISCOVER, and the socket that cannot send without an address |
| `TestInterfaceDhcpServer` | A datagram from 0.0.0.0 to the limited broadcast taken only on the marked socket of its port, the other sockets and ports refusing it into `framesBadSource`, a unicast address refused, a fragment of such a datagram refused as a bad source, a reply to a client with no address sent to its hardware address with no ARP, and an interface without `DhcpServer()` refusing it |
| `TestDhcpLease` | The unicast renewal at T1 and its retry no sooner than 60 seconds, the broadcast rebinding at T2, the expiry, the 60-second floor, the infinite lease, Release, and the backoff with its jitter |
| `TestDhcpServer` | The pool's host-address checks and the start refusals, the OFFER padded to 300 bytes with its options, the destination of each answer, the SELECTING ACK and the refusals, the INIT-REBOOT rules, the decline and release, INFORM, the echo of the client identifier, the binding keys, and the messages that are ignored |
| `TestDhcpServerLeases` | The choice of an address, the 30-second offer hold, the renewal and its expiry, the infinite lease, a lease across the wrap of the clock, sixty days of renewals, a restart with and without authority, the counters, and the server without `Statistics()` |
| `TestDhcpClientWithServer` | The DHCP client and this server on the two ends of a simulated wire: the lease, the renewal at T1 and the release, a restart without authority that loses the lease at expiry, and a restart with authority that renews it |
| `BuilderErrors` | The compile-time refusals of the builder: no clock, zero cache or pending entries, a transmit buffer outside its range, `Udp(0)`, `MulticastGroups(0)`, `OpenUdp` without `Udp()`, a `DnsClient` on an interface without `Udp()`, `Dhcp()` without `Udp()`, `DhcpServer()` without `Udp()`, a `DhcpClient` on an interface without `Dhcp()`, and `Tcp()` with no connection, a connection count above 32, a ring outside 536 to 65535 bytes, a transmit buffer below 590 bytes, or no `Random<&fn>()`, and the limits of the three TCP timing options |
| `TestInterfaceSource` | Each forbidden source class (limited and directed broadcast, 0.0.0.0, multicast, class E, loopback) dropped and counted, and a unicast source still answered |
| `TestInterfaceReplies` | An echo from a host outside the cache answered at once to its MAC, with no ARP and no pending slot, and the replies not displacing the queued sends |
| `TestInterfaceArpSender` | Each ARP sender drop (group and broadcast MAC, the bad source classes, an address conflict, a probe) with no reply, no learning and one counter, and a valid request still answered and learned |
| `TestHeaderEncoders` | The `EncodeHeader()` of Ethernet, IPv4, ICMP and UDP against the captured and hand-written vectors, byte-exact, and their refusals that write nothing |
| `TestFaultLink` | Each fault of `FaultLink` fires alone at the rate of 1000 and is counted, in both directions: loss, duplicate, one flipped bit behind the header, the reorder that follows the next frame or the next poll, and the same seed giving the same faults |
| `TestTcpSequence` | The comparisons of sequence numbers modulo 2^32: `Before`, `AtOrBefore` and `Later` across the wrap, and equal numbers not before each other |
| `TestTcpRetransmitTimer` | The RFC 6298 timeout: the first sample, a second one worked by hand, the floor and the ceiling, the doubling of the back-off, a sample that ends it, a sample of zero, and `Reset` |
| `TestTcpCongestion` | The RFC 5681 initial windows, slow start and avoidance, the time-out and its threshold, three duplicates that do not cover `recover`, the NewReno recovery with partial and full acknowledgments, a time-out inside a recovery, and the idle restart, with the sequence numbers wrapping |
| `TestTcpSegment` | A SYN with the MSS option and a data segment with an odd length, byte-exact with their checksums worked in the test, the refusals of the size, the data offset and the checksum, the options by kind and length, and `ResetFor` |
| `TestTcpConnectionHandshake` | The SYN with its MSS option, the SYN,ACK and its ACK, the refused and dropped resets, the simultaneous open, the SYN sent again at 1, 2 and 4 seconds, the connect timeout, and data queued before the handshake |
| `TestTcpConnectionClose` | The close along each path of the state diagram, the half close, the RST of a released socket with unread or late data, the FIN-WAIT-2 limit, and a whole transfer and close with the sequence numbers past 2^32 |
| `TestTcpConnectionTransfer` | A transfer with the sequence numbers past 2^31 and 2^32 on both sides; an ACK for every second segment with text, whatever its size, and one alone at 200 ms; 10 KB from a 2048-byte ring to a peer that does not read, with Nagle on and off, drained in a few steps of the clock |
| `TestTcpConnectionTimers` | TIME-WAIT, the give-up time, the zero-window probe, keep-alive, the FIN-WAIT-2 limit of a released socket, and the number between SND.NXT and the highest number sent after a time-out, which is in flight (RFC 5927 section 4.1) |
| `TestTcpConnectionProtection` | The RFC 5961 checks: a RST outside the window, inside it but not exact, and exact; a SYN in a synchronized state; the ACK range; the limit of ten challenge ACKs in five seconds; and the floor of 64 for the peer's MSS option |
| `TestTcpConnectionOutOfOrder` | With `TcpOutOfOrder`: every order of the segments of four families (three and four pieces, overlapping, crossing RCV.NXT, and one covering the others) gives the bytes, the state, the acknowledgment and the window of the ordered delivery; a full list drops the segment that touches no range and owes its duplicate ACK; a segment that crosses the edge of the window is cut at it; the reads between segments keep the offsets; a FIN beyond RCV.NXT is remembered once and cuts the ranges; a fresh open forgets the old ranges; a released connection resets for text beyond RCV.NXT; the later bytes at a written-ahead place win; the wrap of the sequence numbers and of the ring |
| `TestTcpConnectionPair` | Two connections against each other: a simultaneous open, and 200 KB each way through 2048-byte rings with loss, delay and duplicates in four mixes over eight seeds. The data is identical, both ends close, each fault fires, and the simulated time stays below its bound |
| `TestTcpConnectionTable` | The claim and release of the slots, the generation that wraps past 65535 without 0, the lookup by remote end and local port, the free rule with a reset waiting, the local port of RFC 6056 algorithm 3, the initial sequence number of RFC 6528 section 3, the quoted sequence number of ICMP, the settings of `Tcp()`, the limits of the builder (32 connections, rings of 536 and 65535 bytes, 200 and 60000 ms, 1 ms, the largest interval) checked at compile time, and a free slot that holds no port |
| `TestInterfaceTcpClient` | The life of an active connection with its frames compared byte for byte, the gratuitous ARP and the ARP request, the RST for a closed port, no reset to a broadcast or group address, UDP that sends while TCP waits for the same next hop, and a table without `Tcp()` that counts the segment as unsupported |
| `TestInterfaceTcpRefusals` | The refusals of `ConnectTcp()` in their order: the parameters, our own address, the route, a given port in use, and a full table |
| `TestInterfaceTcpStatistics` | The eight TCP counters exact over a scripted life (a connect, data both ways, a retransmission, a bad checksum, a reset in and out, a failure), each failure (a `ClearAddress()`, a time-out, a refused opening, a reset) counted once, a refused reset not counted, a malformed segment counted as malformed, and a segment that waits for ARP counted as sent |
| `TestInterfaceTcpFrames` | A frame cut at every length, a SYN with IPv4 options and padding, the segment sizes for each MSS option of the peer, the largest segment for rings of 536, 2048, 2919, 2920 and 4096 bytes (half the ring, at most the link's MTU less 40), a transmit buffer of 590 bytes giving segments of 536 bytes, the announced size taken from the receive ring when that is smaller, a segment in a frame to the broadcast or a group MAC address that gets no answer, and two resets to closed ports in one poll |
| `TestInterfaceTcpClock` | The life of a connection with the clock moving at each reading (a zero window, keep-alive, close, TIME-WAIT, FIN-WAIT-2), and the builder's give-up time, minimum retransmission time and lifetime, each checked at its limit |
| `TestInterfaceTcpSlots` | Four connections at once to one remote end with consecutive ports and `busy` for the fifth, a slot used again with its stale handle, a failed connection that keeps its error until `CloseTcp()`, `CloseTcp()` in each state, `AbortTcp()`, ARP that answers late or never, and an address change; `ClearAddress()` fails the open connections and keeps the status of the others; `ShutdownTcp()` sends its FIN and `ReceiveTcp()` its window update in the call; the send ring holds the builder's size; a SYN that waits for the gateway takes no second place of the pending table; a live cache entry is used and an expired one waits; rings of 65535 bytes carry a send of 65535 bytes to the end |
| `TestInterfaceTcpWire` | The link refuses a frame in the middle of a burst, and a FIN and a RST: a refused segment is sent again by the next poll, and a refused reset is not sent again |
| `TestInterfaceTcpPair` | A simultaneous open between two interfaces with given local ports, 20 KB each way through 2048-byte rings, and the close from each side; 10 KB from a default 2048-byte ring to a receiver with a 16384-byte ring that does not read, with Nagle on and off, whose ring empties in a few steps of the clock |
| `TestInterfaceTcpListeners` | The listeners over a simulated wire: the frames of a passive open, with its MSS option; the refusals of `ListenTcp()` in their order; an ephemeral port; a SYN for a connection that exists goes to that connection; a full backlog drops a SYN in silence, and a SYN gets in once the connection is accepted; a RST or the 10 s handshake time-out frees a pending slot; an ICMP quote of a SYN,ACK; a listener closed and opened again on its port takes no connection of the old one; `AcceptTcp()` in the order of establishing; a pending connection that the peer ends; the SYNs that are not taken; an address change; a listener and an active connection on one port; and a server and a client of two interfaces, 100 KB each way and a simultaneous close |
| `TestInterfaceTcpTimeWait` | The TIME-WAIT table over a simulated wire: a closed connection's slot is free at once, and the last ACK goes out before the slot moves (a link that refuses it keeps the slot); a FIN-WAIT-2 connection the application let go hands over to the table, which takes the peer's FIN, resets the peer's new text inside the window, and refuses a ConnectTcp on its port; a RST with the exact RCV.NXT removes an entry and another RST does not; a segment with no SYN, no FIN and no text (a bare ACK) is never answered; any other segment that is not acceptable, or whose acknowledgment number is out of range, is answered with the ACK from the source MAC, with the window we advertised last; a FIN again gets its ACK without a new time; the four checks of the entry's order are tested on old, half old, new and beyond-window text, with a right, an old and a future acknowledgment number, and a segment without ACK; a lost ACK of our last text is answered after our close; a full table replaces the oldest entry; a SYN after RCV.NXT reopens the four-tuple with an initial sequence number after the old SND.NXT, both from the clock and at the same clock time, and is dropped when no slot is free; a SYN with no listener is answered with an ACK; an entry expires across the wrap of the clock; the ephemeral search and an address change respect the entries; and 50 clients from one port take turns at one listener in less than 2 MSL |
| `TestInterfaceTcpIcmp` | The ICMP errors that quote TCP: each code 0 to 5 of Destination Unreachable, the soft errors, the refusal of an opening connection by codes 2 and 3, the next-hop MTU of code 4 at 0, 67, 68, 575, 576, 1400 and 9000, the quotes out of flight, a quote of UDP, a quote cut short at every length, a quote of another remote end, port or source, a quote whose header has fewer than five words, a quote with four bytes after the header, and the interface without `Tcp()` |
| `TestTapInterop` | Over a Linux TAP device named by `VHAL_TAP`: the kernel's ping answered three times, a UDP datagram each way up to 1472 bytes echoed byte for byte, and a closed UDP port refused with `ECONNREFUSED`. Without `VHAL_TAP` it is skipped |
| `TestTapTcpInterop` | Over the same TAP device, against the Linux kernel's TCP: 1 MB each way at once with the close from each side, the half close both ways, a kernel reset, a refused port in each direction, a zero window on each side, four connections at once, `AbortTcp`, Nagle on and off, and keep-alive. The first three cases run again through a `FaultLink` at 1 %. The kernel as the client of our listener: 1 MB each way with the close from each side, a kernel reset, ten clients one after another, and four clients at once against a backlog of two. Both TAP tests hold the `tap-device` resource, so they never run together. Without `VHAL_TAP` it is skipped |
| `TestTapHttpInterop` | Over the same TAP device, our `HttpServer` on a `SocketListenerPort` against `curl` of the container: a GET, a POST of 1 MB whose count and sum the server reports, ten requests in one `curl` process with one connection accepted, and eight `curl` processes at once. Our `HttpClient` reads 1 MB from `python3 -m http.server` and checks its length and sum. A program that is not on the `PATH` prints `VHAL_SKIP:` and its cases do not run. Without `VHAL_TAP` it is skipped |
| `TestInterfaceTcpFaults` | Two interfaces on a simulated wire, each end's frames through a `FaultLink`: 300 KB each way at once, under eight seeds and four mixes (loss, reorder and duplicates at 5 %, and all three with 1 % bit errors). The data is identical, each fault of the mix fires, both ends close, and the slots are free after 2 MSL. Each run is made without `TcpOutOfOrder`, with it at one end, and with it at both ends, and the simulated time of each run is printed. One run more of the first mix has a listener on the second end, which accepts the connection after two seconds; it is made without the option and with it at both ends |
| `TestInterfaceTcpRandom` | Two interfaces with `Tcp(4)` and 536-byte rings, each with two listeners, a random sequence of opens, sends, receives, closes, aborts, stale handles, injected segments and ICMP errors, address changes and clock jumps across the wrap of 2^32, over faulty wires, three seeds without `TcpOutOfOrder` and the same three with it at both ends. The bytes are a prefix of the stream, the counters are monotone and exact, and every slot is free at the end. Three more runs have the rings from an allocator that refuses now and then: after every step a free slot holds no block and its rings are empty, each busy slot holds two blocks, and the allocator's live blocks are exactly those, and at the end the allocators are empty |
| `TestInterfaceTcpAllocator` | The rings from an allocator: the socket's sizes checked (536 to 65535 bytes, the odd ones carried through a transfer) and asked with alignment 1; `notReady` without an allocator, `notSupported` for a size without the option, and `outOfMemory` with one block given back when the other is refused; `SetTcpAllocator()` returns `busy` while blocks are held; the interface's destructor gives back what it holds; each way that a slot frees its blocks, at once or at the next `Poll()` (abort, reset, handshake time-out, the TIME-WAIT table, the last ACK, a closed listener, an address change), a held handle keeping them until it goes; a RST and a SYN in one `Poll()`, and a TIME-WAIT entry and a SYN in one `Poll()`, with room for one connection; a SYN without memory dropped and counted; `Memory::Heap`, `PoolAllocator` and `ManagedHeap` over cells; `SocketPort` reporting no memory as `busy`; and 50 clients one after another |
| `size` | The interface's text and RAM on a Cortex-M4 and a Cortex-M0+, without and with Statistics(), as its cost over a baseline with the same fake link |
