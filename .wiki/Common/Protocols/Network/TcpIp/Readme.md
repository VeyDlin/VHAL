# TCP/IP

VHAL's own TCP/IP stack, in `Common/Protocols/Network/TcpIp/`, namespace `TcpIp`. It runs on the [EthernetLink](../EthernetLink.md) contract, so a USB CDC-NCM function, a MAC with a PHY or a Wi-Fi chip that hands frames over can carry it. On top it offers the `DatagramAdapter` contract (UDP), the TCP connections of [Tcp](Tcp.md), client and server, and the socket contracts of [SocketPorts](SocketPorts.md): `SocketAdapter` and `SocketListenerAdapter`, so the HTTP, WebSocket and MQTT code runs over it in the host tests.

The stack runs in one of two ways. With `CooperativeRunner`, the application's task calls `Poll()` in its loop, and no call waits outside a runner. With `RtosRunner`, a thread of its own runs the stack, and the socket ports wait on events and do not poll. The stack has not run on a board yet. Steps 1 to 4 are tested on the PC: on a simulated wire, with real threads for step 4, and on a TAP device when `VHAL_TAP` names one. The demo on a board (step 5) is open.

## Table of Contents

- [Stage Plan](#stage-plan)
- [Rules](#rules)
- [Pages](#pages)
- [Files](#files)
- [ARP](#arp)
- [ICMP](#icmp)
- [Interface](#interface)
  - [Builder Options](#builder-options)
  - [Methods](#methods)
  - [Receive Rules](#receive-rules)
  - [ARP Policy](#arp-policy)
  - [Statistics](#statistics)
  - [Size](#size)
- [UDP Sockets](#udp-sockets)
  - [ICMP Port Unreachable](#icmp-port-unreachable)
  - [Multicast](#multicast)
- [Status Values](#status-values)
- [Tests](#tests)

On the other pages:

- [Codecs](Codecs.md): [Internet Checksum](Codecs.md#internet-checksum), [Ethernet Frame](Codecs.md#ethernet-frame), [IPv4](Codecs.md#ipv4), [UDP](Codecs.md#udp), [Example: an Echo Request Through All Layers](Codecs.md#example-an-echo-request-through-all-layers).
- [Tcp](Tcp.md): [What Is There and What Is Not](Tcp.md#what-is-there-and-what-is-not), [Builder Options](Tcp.md#builder-options), [Client Connections](Tcp.md#client-connections), [Listeners](Tcp.md#listeners), [TIME-WAIT Table](Tcp.md#time-wait-table), [Out-of-Order Text](Tcp.md#out-of-order-text), [Memory](Tcp.md#memory), [Random Source](Tcp.md#random-source), [Limits](Tcp.md#limits), [Choosing Sizes](Tcp.md#choosing-sizes), [TCP Statistics](Tcp.md#tcp-statistics), [RFCs](Tcp.md#rfcs).
- [SocketPorts](SocketPorts.md): [Runner](SocketPorts.md#runner), [SocketPort](SocketPorts.md#socketport), [SocketListenerPort](SocketPorts.md#socketlistenerport), [DatagramPort](SocketPorts.md#datagramport), [Servers over the Ports](SocketPorts.md#servers-over-the-ports).
- [Dns](Dns.md): [API](Dns.md#api), [Each Query](Dns.md#each-query), [Acceptance](Dns.md#acceptance), [Answers and Statuses](Dns.md#answers-and-statuses), [Cache](Dns.md#cache), [Example](Dns.md#example).
- [Dhcp](Dhcp.md): [DHCP Client](Dhcp.md#dhcp-client), [DHCP Server](Dhcp.md#dhcp-server).

## Stage Plan

| Step | Content | State |
|------|---------|-------|
| 1a | The wire codecs: Ethernet, ARP, IPv4, ICMP, UDP and the Internet checksum | Done |
| 1b-1 | The interface: an ARP cache, IPv4 in and out, and the ICMP echo responder, over a simulated link between two stack instances | Done |
| 1b-2 | UDP sockets on the `DatagramAdapter` contract, the ICMP Port Unreachable that goes with them, and the receive of multicast | Done |
| 1c-1 | The DHCP client: the codec, the states, the lease timers and the interface hook of [DHCP Client](Dhcp.md#dhcp-client) | Done |
| 1c-2 | The DHCP server of [DHCP Server](Dhcp.md#dhcp-server) | Done |
| 1c-3 | The DNS client of [Dns](Dns.md): one query over the UDP sockets, the RFC 5452 acceptance rules, the timers, the answers and the cache | Done |
| 2 | The TCP client connections of [Tcp](Tcp.md): the segments, the states, the timers, the congestion control, the native API, and several connections at once with `Tcp(connections)` | Done |
| 3 | The server side of [Tcp](Tcp.md): the listeners, the TIME-WAIT table, out-of-order text and the memory from an allocator; the socket ports of [SocketPorts](SocketPorts.md), and HTTP, WebSocket and MQTT over them in host tests (with 1 % loss too); the interop with `curl` and `python3` over a TAP device, when `VHAL_TAP` names one | Done. Host tests only |
| 4 | An RTOS runner: `RtosRunner`, a thread of its own with a lock and events in place of `CooperativeRunner`, the socket ports over it unchanged. The link's [service handler](../EthernetLink.md#service) wakes the thread: `Interface::SetServiceHandler()` passes it on, and `Interface::HasFrame()` says whether a frame waits | Done on the PC, tested there with real threads. The part on the Zephyr simulator is in work on another branch |
| 5 | A demo and a board: the stack and the protocols on a board, with the interop checks run on the board, and the RAM and text of the runner measured there | Open |

The stack has not run on a board yet. Every test of steps 1 to 4 runs on the PC.

## Rules

- **No heap.** Every codec works on caller buffers. A decoded packet holds views into the frame it came from, and it must not outlive that frame. The interface's ARP cache, its pending table and its TCP slots are sized at compile time. A TCP slot keeps its rings in the table, or takes them from an allocator that the application gives (see [Tcp](Tcp.md#memory)).
- **Network byte order.** Every multi-byte field is read and written with `ByteOrderCodec` and `ByteOrder::big`, from `Common/Utilities/Data/ByteOrderCodec.h`. No byte-order helper was added to this folder.
- **Decode** takes a `std::span<const uint8>` and returns `Result<T>`. A check that fails returns a status and leaves nothing half-filled.
- **Encode** takes a `std::span<uint8>` and returns `Result<std::size_t>`, the number of bytes written. A packet that does not fit writes nothing and returns `bufferOverflow`.
- **EncodeHeader** is the in-place form of Encode, for the codecs whose header depends on the payload: Ethernet, IPv4, ICMP, UDP and TCP. It writes the header in front of a payload that is already in the buffer, at the offset the payload has in the packet, and leaves the payload alone. The Ethernet one also writes the zero padding after the payload. The UDP and ICMP checksums are computed over the bytes that are in place, and so is the TCP checksum. Encode is EncodeHeader plus a copy of the payload, so the two give the same bytes; the tests of `TestHeaderEncoders` compare EncodeHeader of Ethernet, IPv4, ICMP and UDP with the same vectors, and `TestTcpSegment` does it for TCP.
- Each codec's header comment cites the RFC section for its rules.
- **Calls poll, nothing waits.** The interface's calls return at once, and `Poll()` drives every timer and every connection. The socket ports wait only through their runner. With `CooperativeRunner`, the runner polls the stack while it waits. With `RtosRunner`, the runner's thread polls it, and a waiting port sleeps on its event until the thread signals a pass (see [SocketPorts](SocketPorts.md#runner)).

## Pages

| Page | Contents |
|------|----------|
| [Codecs](Codecs.md) | The Internet checksum, the Ethernet frame, the IPv4 and UDP codecs, and an echo request through them |
| [Tcp](Tcp.md) | TCP connections: the client calls, the listeners and the server side, the TIME-WAIT table, the out-of-order text, the memory and the allocator, the random source, the limits, the sizes and the RFCs. Two examples: a client and an echo server |
| [SocketPorts](SocketPorts.md) | The runner, the socket ports `SocketPort`, `SocketListenerPort` and `DatagramPort`, and an HTTP server and an HTTP client over them |
| [Dns](Dns.md) | The DNS client over the UDP sockets: the query, the acceptance rules, the answers, the cache |
| [Dhcp](Dhcp.md) | The DHCP client and the DHCP server over the UDP sockets |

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
| `Interface.h` | The interface: receive and send paths, ARP resolution, the echo responder, the UDP sockets, the TCP calls and the listeners, their ICMP errors, and the statistics |
| `DhcpMessage.h` | The DHCP message of RFC 2131 section 2, its options of RFC 2132, and the option writer |
| `DhcpClient.h` | The DHCP client of RFC 2131: the states, the lease timers, and the counters |
| `DhcpServer.h` | The DHCP server of RFC 2131 section 4.3: the pool, the bindings, the answers, and the counters |
| `TcpSegment.h` | The TCP segment of RFC 9293 section 3.1, its MSS option, the checksum over the pseudo-header, and the reset of a segment with no connection |
| `TcpSequence.h` | The comparisons of sequence numbers modulo 2^32 (RFC 9293 section 3.4) |
| `TcpSocket.h` | The handles of a connection and of a listener, the states of RFC 9293 section 3.3.2, `TcpSocketSettings`, `TcpListenerSettings`, `TcpStatus` and `TcpStatistics` |
| `TcpRetransmitTimer.h` | The retransmission timeout of RFC 6298, in whole milliseconds |
| `TcpCongestion.h` | The congestion window of RFC 5681 and the NewReno recovery of RFC 6582 |
| `TcpConnection.h` | One connection of RFC 9293: its variables, the active and the passive open, the arrival of a segment, the next segment to send, its timers, the out-of-order ranges, and the calls of the application |
| `TcpConnectionTable.h` | The slots of the connections, their handles and generations, the lookup by remote end, the local port of RFC 6056 and the initial sequence number of RFC 6528, and the rings from an allocator |
| `TcpListenerTable.h` | The listeners: their ports, settings and generations |
| `TcpTimeWaitTable.h` | The TIME-WAIT entries: the four-tuples of ended connections, their sequence numbers and their lifetime |
| `StackRunner.h` | `StackRunner`, the concept of a runner: a type with `StackType`, `Call` and `Wait` |
| `CooperativeRunner.h` | `CooperativeRunner`, the runner of one task with no RTOS |
| `RtosRunner.h` | `RtosRunner`, the runner with a thread of its own: its lock, its event for the waiters, and its settings (see [Runner with a thread](SocketPorts.md#runner-with-a-thread)) |
| `SocketPort.h` | `SocketPort`, the `SocketAdapter` of one TCP connection over a runner, with an optional resolver |
| `SocketListenerPort.h` | `SocketListenerPort`, the `SocketListenerAdapter` of a listener, with a pool of `SocketPort`s |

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

## Interface

`TcpIp::Interface` is one IPv4 address on an `EthernetLink`, with the ARP cache, IPv4 in and out, the ICMP echo responder, and the UDP sockets, the TCP connections and the TCP listeners that the builder adds. It is built the way the MQTT clients are built: `InterfaceBuilder` in a consteval function, with the options below. It is driven by `Poll()`, which never blocks and has no task of its own. The application's loop calls it.

### Builder Options

| Option | Default | Meaning |
|--------|---------|---------|
| `Clock<&fn>()` | required | The millisecond clock that the interface reads. A missing clock is a compile error. |
| `Random<&fn>()` | required with `Tcp()` | The random words of the TCP connections: the secret of their sequence numbers and ports. See [Random Source](Tcp.md#random-source) |
| `ArpCache(entries)` | 4 | The entries of the ARP cache. At least 1. |
| `ArpPending(frames)` | 1 | The outgoing packets that may wait for an ARP reply at once. At least 1. |
| `TransmitBufferSize(bytes)` | `EthernetLink::MaxFrameSize` | The size of the frame buffers. From the 60-byte minimum frame to `EthernetLink::MaxFrameSize`. |
| `Statistics()` | off | Keeps the counters of `InterfaceStatistics`. Without it `GetStatistics()` returns an empty `NoInterfaceStatistics`. |
| `Udp(sockets, receiveBytesPerSocket = 1536U)` | off | Adds the UDP sockets: at most 255, each with a receive queue of `receiveBytesPerSocket` bytes, record headers included. The minimum is 9 bytes: one 1-byte datagram with its 8-byte record header. |
| `MulticastGroups(count = 4U)` | off | The multicast memberships of all sockets together. It needs `Udp()`. |
| `Dhcp()` | off | The hooks of the DHCP client (see [DHCP Client](Dhcp.md#dhcp-client)): a socket that the client marks may send from 0.0.0.0 and receive with no address. It needs `Udp()`, and `DhcpClient` needs it. Without it the interface has none of that code. |
| `DhcpServer()` | off | The hooks of a DHCP server: a socket that the server marks takes a datagram from 0.0.0.0 to the limited broadcast on its port, and the server sends a frame to a MAC address that it gives, with no ARP. It needs `Udp()`. Without it the interface has none of that code. |
| `IcmpErrorInterval(milliseconds)` | 100 | The least time between two ICMP Port Unreachable messages. |
| `Tcp(connections, sendBytes, receiveBytes)` | off | The TCP connections, and the size of the send and receive ring of each one: 1 to 32 connections, 536 to 65535 bytes per ring. It needs `Random<&fn>()` and a transmit buffer of at least 590 bytes. See [Tcp](Tcp.md#builder-options) |
| `TcpListeners(count = 1U)` | off | The listeners: 1 to 16 ports that a caller may listen on at once. It needs `Tcp()`. A listener takes its connections from the table of `Tcp()`. See [Listeners](Tcp.md#listeners) |
| `TcpOutOfOrder(ranges = 4U)` | off | The ranges of out-of-order text that each connection keeps, from 1 to 16. It needs `Tcp()`. See [Out-of-Order Text](Tcp.md#out-of-order-text) |
| `TcpMinimumRetransmitMs(milliseconds)` | 1000 | The smallest retransmission timeout, from 200 to 60000 ms. Used only with `Tcp()` |
| `TcpMaximumSegmentLifetimeMs(milliseconds)` | 30000 | The maximum segment lifetime, from 1 ms to 1073741823 ms. TIME-WAIT lasts 2 MSL. Used only with `Tcp()` |
| `TcpGiveUpMs(milliseconds)` | 100000 | The time without progress after which a connection gives up, from 1000 ms to 2147483647 ms. Used only with `Tcp()` |
| `TcpTimeWait(entries)` | 4 with `Tcp()` | The TIME-WAIT table, from 0 to 255 entries. A connection whose handle is let go moves into it once its last ACK is out, so its slot is free at once. `0` leaves the table out, and then the slot waits for 2 MSL. Needs `Tcp()`. See [TIME-WAIT Table](Tcp.md#time-wait-table) |
| `TcpBuffersFromAllocator()` | off | The rings of the TCP connections and listeners come from the `IPinnedAllocator` that `SetTcpAllocator(allocator)` gives, not from the table. `SetTcpAllocator()` is called once, before the first connection; it returns `busy` while a slot holds a block of an allocator that was set before, and the allocator must outlive the interface. A claimed slot takes two pinned blocks, and gives them back when it is free. Needs `Tcp()`. See [Memory](Tcp.md#memory) |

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
- `MillisecondsToDeadline()` gives the time until the stack's next deadline, for a thread that sleeps between two passes: `Ticks::NoDeadline` when nothing is due at any time. It is the least of the ARP retries and the waiting packets and of each connection's timers. A segment that a link that is up refused is due in 1 ms, so a busy link does not make the thread spin. Output that waits for a link that is down is not due by a clock: the service handler of the link wakes the thread when the link comes up. A thread on a link without that handler wakes at an interval of its own. The expiry of an ARP cache entry and of a TIME-WAIT entry is not a deadline: each is checked when it is looked up, so the thread does not wake for it.
- `SetServiceHandler(handler)` passes the link's service handler on (see [EthernetLink](../EthernetLink.md#service)). The interface itself never calls it: the thread that calls `Poll()` is woken by it.
- `HasFrame()` says whether a frame waits on the link. It takes nothing, so `Poll()` still takes the frame. A thread that has a pass to make reads it, after its `Poll()`, to decide whether a next pass follows at once.
- `SetAddress(address, netmask, gateway)` sets the address and announces it with a gratuitous ARP. It returns `invalidParameter` for an address that is zero or the limited broadcast, a netmask that is not a run of ones, and a gateway outside the subnet. A gateway of 0.0.0.0 means none. The ARP cache is kept. When the link is down the call returns `notReady`, and the address is kept.
- `ClearAddress()` removes the address, empties the ARP cache and drops the waiting packets. It sends nothing.
- With `Tcp()`, `SetAddress()` to another address and `ClearAddress()` fail every open connection with `networkDroppedConnection`, and send nothing for them. A `SetAddress()` with the address that is set already fails no connection. See [Tcp](Tcp.md#client-connections).
- `HasAddress()`, `GetAddress()`, `GetNetmask()` and `GetGateway()` read the configuration.
- `Now()` returns the clock of the interface, in milliseconds. The socket ports read their timeouts with it.
- `GetStatistics()` returns the counters of `InterfaceStatistics`.

The send path is protected: the UDP sockets, the TCP calls and the protocol modules are its callers. An upper layer writes its message into `IpPayloadArea()`, the bytes of the frame buffer where an IPv4 payload goes, and calls `SendIpv4InPlace(destination, protocol, payloadLength)`: the IPv4 and Ethernet headers are written in front of it, in place. `SendIpv4(destination, protocol, payload)` copies a payload into that area first and then does the same. Both return:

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
- **ICMP (RFC 792, RFC 1122 section 3.2.2.6).** An Echo Request gets an Echo Reply with the same identifier, sequence number and data, sent from our address to the source MAC address of the request's frame. An Echo Request to a broadcast address is not answered, as RFC 1122 section 3.2.2.6 allows, and neither is one from a broadcast or multicast source MAC. An Echo Reply that reaches the host is counted as ignored. With `Tcp()`, a Destination Unreachable that quotes a segment of one of our connections acts on that connection (see [Tcp](Tcp.md#client-connections)), and is not counted; any other Destination Unreachable, and any other ICMP type, is counted as ignored.
- **Replies.** A reply is sent at once, with no ARP and no pending slot, so a flood of echo requests from hosts that are not in the cache cannot fill the table where the application's sends wait. The reply adds no cache entry either: RFC 826 defines the cache from ARP packets, and the stack learns from ARP packets only. Many embedded stacks answer to the frame's source MAC in the same way. A reply to a request whose MAC is not known is therefore sent to that MAC without a lookup, and the pending table never sees it.
- **UDP (RFC 768, RFC 1122 section 4.1.3.4).** With `Udp()`, a datagram whose checksum does not verify is dropped and counted in `datagramsBadChecksum`. A checksum of zero means none was computed, and the datagram is accepted. A datagram goes to the socket bound to its destination port. When no socket holds the port, a Port Unreachable is sent, as described in the UDP Sockets section. When the socket's receive queue has no room, the datagram is dropped and counted in `datagramsDroppedQueueFull`.
- **Multicast without a socket (RFC 1112 section 6.4).** A multicast datagram for a port with no socket is dropped and counted in `multicastNotJoined`, and no Port Unreachable is sent for it.
- **TCP (RFC 9293).** With `Tcp()`, a TCP segment goes to its connection, or to the TIME-WAIT entry of its four-tuple. A SYN to the port of a listener with no connection opens a passive connection. Any other segment that nothing takes draws a reset, when it is not itself a reset. A segment to a broadcast or multicast address, or in such a frame, gets no answer. Without `Tcp()`, a TCP segment is counted in `framesUnsupported`, as are UDP without `Udp()` and every other protocol, and none of them is answered. See [Tcp](Tcp.md#arrivals).

A frame or packet that fails its codec is counted by its cause: a bad checksum, an unsupported variant, or any other malformed input. It is then dropped.

### ARP Policy

- **Lifetime.** An entry lives 300 seconds from its last use. A learned pair, a merge and a send that finds the entry all count as a use. Lookup does not return an entry past its lifetime.
- **Replacement.** A new pair replaces the entry of the same address if there is one. Otherwise it takes a free entry. If the table is full, it replaces the least recently used entry, and an expired entry is the oldest, so it goes first.
- **Resolution.** The first packet for a next hop sends an ARP request at once. The request is repeated one second later and again two seconds later. One second after the third request the packet is dropped and counted in `pendingPacketsDropped`. Packets for the same next hop share one resolution.
- **Pending table.** With `ArpPending(1)`, the default, one packet waits at a time. A packet that finds no free slot is refused with `busy`.
- **Announcement.** `SetAddress()` sends a gratuitous ARP, an ARP request whose sender and target protocol addresses are ours, with a zero target MAC address. A peer that already holds an entry for the address updates it. A peer that holds none learns nothing from the announcement.

### Statistics

With `Statistics()`, the interface counts 16 events in an `InterfaceStatistics`: `framesReceived`, `framesNotForUs`, `framesMalformed`, `framesBadChecksum`, `framesFragment`, `framesUnsupported`, `framesBadSource`, `arpRequestsSent`, `arpRepliesSent`, `arpRequestsReceived`, `arpRepliesReceived`, `arpBadSender`, `arpAddressConflicts`, `echoRepliesSent`, `icmpIgnored` and `pendingPacketsDropped`. The gratuitous ARP of `SetAddress()` counts in `arpRequestsSent`.

With `Tcp()`, a TCP segment is counted in the counters of the connections and not in `framesUnsupported`, and a Destination Unreachable that acts on a connection is not counted in `icmpIgnored`. Without `Tcp()`, a TCP segment is counted in `framesUnsupported`. With `Tcp()` and `Statistics()` together, `GetTcpStatistics()` returns the 10 counters of `TcpStatistics`, listed in [TCP Statistics](Tcp.md#tcp-statistics).

With `Udp()` and `Statistics()` together, `GetUdpStatistics()` returns the 6 counters of `UdpStatistics`: `datagramsReceived`, `datagramsDroppedQueueFull`, `datagramsBadChecksum`, `portUnreachableSent`, `portUnreachableSuppressed` and `multicastNotJoined`. Without either module the function does not exist, and the UDP counters take no RAM.

### Size

The interface holds one transmit-sized buffer, `frameBuffer`, and one copy of the frame for each pending slot. Each frame is built in place in that buffer, so the cost is `transmitBufferSize * (1 + ArpPending)` plus the state of the interface. With the defaults, one 1514-byte buffer and one pending slot, the sizes are:

| Target | Interface without Statistics() | Statistics() adds | With Statistics() |
|--------|-------------------------------|-------------------|-------------------|
| 64-bit host (`TestInterfaceStatistics`) | 3176 bytes | 64 bytes | 3240 bytes |
| Cortex-M4 (`.test/size/Size.cmake`) | RAM 3160 bytes, text 3738 bytes | RAM 64 bytes, text 204 bytes | RAM 3224 bytes, text 3942 bytes |
| Cortex-M0+ (`.test/size/Size.cmake`) | RAM 3160 bytes, text 4106 bytes | RAM 64 bytes, text 244 bytes | RAM 3224 bytes, text 4350 bytes |

The text is the cost of the interface over a baseline that drives the same fake link with no interface, at `-Os` with the ARM compiler (arm-none-eabi-g++ 15.2.1); the RAM is the data and bss of the interface object, which the size programs hold as a global. The host sizes are pinned by `TestInterfaceStatistics`. The Cortex sizes are measured by the size test in `.test/size/`, which fails when a row grows past its limit in `Size.cmake`.

With `Udp(4)`, the interface holds four receive queues of 1536 bytes each, which is most of the RAM:

| Target | Interface with `Udp(4)` | `Udp(4)` with `Statistics()` |
|--------|-------------------------|------------------------------|
| Cortex-M4 (`.test/size/Size.cmake`) | RAM 9364 bytes, text 4914 bytes | RAM 9452 bytes, text 5270 bytes |
| Cortex-M0+ (`.test/size/Size.cmake`) | RAM 9364 bytes, text 5362 bytes | RAM 9452 bytes, text 5670 bytes |

With `Tcp(1)`, the interface holds one connection with its two rings of 2048 bytes, and its TIME-WAIT table of 4 entries, which is most of the RAM. The rows of the other TCP options, and the sizes of the socket ports, are in [Choosing Sizes](Tcp.md#choosing-sizes):

| Target | Interface with `Tcp(1)` | `Tcp(1)` with `Statistics()` |
|--------|-------------------------|------------------------------|
| Cortex-M4 (`.test/size/Size.cmake`) | RAM 9200 bytes, text 14652 bytes | RAM 9304 bytes, text 15196 bytes |
| Cortex-M0+ (`.test/size/Size.cmake`) | RAM 9200 bytes, text 16432 bytes | RAM 9304 bytes, text 17044 bytes |

The sizes of `RtosRunner` are not measured yet. The size programs have no RTOS, so they are measured in the demo of step 5, on a board. A program with `CooperativeRunner` has no runner code of the thread.

## UDP Sockets

`Udp(sockets, receiveBytesPerSocket)` adds the sockets. Each socket has one receive queue of `receiveBytesPerSocket` bytes. A datagram takes its 8-byte record header plus its data, and a datagram that does not fit in the free bytes is dropped, so the queue holds as many datagrams as the bytes allow. The queue is a byte budget and not a fixed number of slots, so a small datagram does not take a whole slot.

The native API is on the interface. Every call that the socket makes is a single poll, and nothing waits:

- `OpenUdp(port, allowBroadcast = false)` opens a socket on a local port. Port 0 picks a free port in the ephemeral range 49152 to 65535 (RFC 6335 section 6). A port that a socket already holds is refused with `addressAlreadyInUse`. When every socket is open it returns `busy`.
- `SendTo(socket, endpoint, data)` sends one datagram. A datagram larger than the frame is refused with `messageTooLong`, since there is no fragmentation. A broadcast destination needs `allowBroadcast` and goes without ARP. A group destination goes to the group's mapped MAC address, at once.
- `ReceiveFrom(socket, buffer)` returns the next datagram of the socket, or `timeout` when the queue is empty. A datagram longer than the buffer is cut and marked `truncated`.
- `LocalPortOf(socket)` returns the port of an open socket, and `CloseUdp(socket)` closes it. A handle that was closed, or whose socket slot was reused by a later open, is refused with `notExist` by every call.
- `JoinMulticast(socket, group)` and `LeaveMulticast(socket, group)`, with `MulticastGroups()` only. A group that is not a class D address is refused with `invalidParameter`, and a join past the table's size with `busy`.

The checksum follows RFC 768: a received datagram with a checksum of zero is accepted, and a datagram whose checksum does not verify is dropped and counted. A datagram sent with a computed checksum of zero is sent as 0xFFFF.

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

The socket of the [DatagramPort](SocketPorts.md#datagramport) is the same socket behind the `DatagramAdapter` contract.

### ICMP Port Unreachable

When no socket holds the destination port of a unicast datagram, the stack sends an ICMP Destination Unreachable with code 3, Port Unreachable (RFC 792; RFC 1122 section 4.1.3.1). The message carries the IPv4 header of the datagram and its first 8 bytes of data, and it is sent to the request's source MAC address without ARP.

It is not sent when:

- the destination IP address is a broadcast or multicast address, or the frame's destination MAC address is not unicast (RFC 1122 section 3.2.2);
- the source address is not a unicast address of a single host (RFC 1122 section 3.2.2).

Messages are rate-limited to one per `IcmpErrorInterval()`, 100 ms by default (RFC 1812 section 4.3.2.8). A message that the limit suppresses is counted in `portUnreachableSuppressed`.

### Multicast

`MulticastGroups()` makes the interface receive the groups its sockets join. A group's MAC address is 01:00:5E followed by the low 23 bits of the group address (RFC 1112 section 6.4). A datagram to a group is accepted only when its MAC address is that mapped address and a socket has joined the group on the datagram's port. Sending to a group uses the same mapped address.

The limits of multicast are:

- There is no IGMP (RFC 1112 section 5). The stack sends no membership report, and a router does not learn that the group is wanted. A switch with IGMP snooping drops a group's frames that no port asked for.
- The link driver's multicast filter is not covered by `EthernetLink`. A driver that filters by MAC address must accept the group's mapped MAC address too, or the frames do not reach the stack.

## Status Values

The codecs and the TCP calls use the existing `ResultStatus` values. No value was added. The statuses of the TCP calls are listed with their functions in [Tcp](Tcp.md#functions).

| Case | Status |
|------|--------|
| A packet or frame shorter than its fixed header, or a field that contradicts the rest of the packet: an IPv4 header length below 5 words or past the data, a total length below the header or past the data, a UDP length below 8 or past the payload, a TCP data offset below 5 words or past the segment, a TCP option whose length is malformed, a short ARP packet | `invalidData` |
| A checksum that does not verify: an IPv4 header, an ICMP message, a UDP datagram with a non-zero checksum, a TCP segment (a TCP segment with a bad checksum is counted in `segmentsDroppedBadChecksum`) | `checksumMismatch` |
| A variant the codecs do not handle: an ARP hardware or protocol type, length or operation other than the Ethernet/IPv4 request and reply; an IPv4 version other than 4; an EtherType below 0x0600, which is an 802.3 length field, on decode and on encode; IPv4 options on encode | `notSupported` |
| An encode into a buffer too short for the packet | `bufferOverflow` |
| An encode of a value out of range: an IPv4 fragment offset above 0x1FFF, an IPv4 or UDP total above 65535 | `outOfRange` |

An ICMP type that is not an echo or a Destination Unreachable is not refused: it decodes to its type and code. A Destination Unreachable with an unknown code is decoded as the code it has.

## Tests

The host tests are in `Common/Protocols/Network/TcpIp/.test/`, and the label is `TcpIp`: `./test.cmd TcpIp -j 2` runs them, and the wiki checks of these pages run with them. The labels come from the folder name, so there is no list to add to. The check of each page compiles its C++ blocks: `CheckWikiSnippets` runs once for every page of this folder.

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
| `TestSocketPort` | The `SocketPort` over the stack with a scripted peer on the link: the statuses of `Open` before any packet, a dotted address and a name through the DNS client, the refusal and the silent peer with their deadlines (across the wrap too), a resolution that counts against the connect timeout, a silent resolver that is cancelled so that the next name or `Resolve` answers, a resolver that another resolution holds (busy, not cancelled), `Write` through a ring smaller than its data, a peer that does not read, a reset, `Read` with the bytes before a FIN and before a reset, and `Close` with the ring still full, a read with timeout 0 that takes what has come, a write without room that polls once, a simultaneous open that waits out its timeout, and a write whose deadline does not restart while a slow peer takes bytes | A simultaneous open that times out is aborted with a reset; the port's small writes do not wait for an ACK; a connect timeout one above the maximum is refused.
| `TestSocketPortCalls` | The calls of `SocketPort` through a runner that counts them: a write with room is one call, and a read that times out is one call and one wait, so a change that takes the lock more often than needed fails |
| `TestSocketPortHandOver` | The hand-over of a pooled connection on one thread, with the lock checked by `HoldCheckRunner`: a closed slot takes the next connection and keeps its port object, a read that waits ends with `connectionClosed` when another thread closes and re-adopts the slot and takes none of the new bytes, and a write that waits ends with `writeError` |
| `TestSocketPortDnsSharing` | Two ports on one resolver, on one thread: busy at once without a thread of the runner, a wait for the other resolution with one, a deadline that passes while waiting, and the cancel of a port's own resolution |
| `TestSocketPortThreads` | The socket ports with real threads, each stack with a mutex and a thread: a listener thread and three workers serve 360 pooled connections for three client threads, two names resolve through one `DnsClient` in two threads, one port is read and written by two threads with 200 KB each way, and a `Close()` from another thread ends a waiting read and a waiting write |
| `TestRtosRunnerWake` | A runner's thread asks the questions of its waiters: the answer of a wait is true exactly when its question moved bytes, also when the question turns true around the time-out; no bit is left for the next owner; no question runs after its wait; a waiter whose question stays false is not woken by other traffic; a wake ends every wait at once; eight waiters and a ninth are all answered |
| `TestRtosRunnerWait` | Two stacks, each with a runner and its thread, on one wire: a wait ends by its event within 20 ms median, not by its time-out; the time-outs 0, 1 and 200 ms; more waiters than bits; `WaitForActivity` misses no change between its two calls; the lost wake-up of two waiters whose events come at the same time, over 300 rounds |
| `TestRtosRunnerSchedule` | The schedule of the runner's thread: an idle runner with open connections makes at most five passes in two seconds; a flood of frames makes passes that follow the frames, and the thread does not spin after it; a link without a service handler is polled every `pollIntervalMs`, and the echo returns within 20 ms; a retransmission that a call arms wakes the thread at its deadline, not at the longest sleep |
| `TestRtosRunnerTransfer` | Four client ports in four threads, each with its own connection of 4096 bytes, and a listener thread that accepts the four in turn and echoes each: every byte comes back right |
| `TestRtosRunnerHttp` | `HttpServer` in one thread with its loop `Process()` and `WaitForActivity()`, and three `HttpClient`s in three threads, each with two requests of `/hello` and one of `/chunked` on its own connection: every body is read whole and compared |
| `TestRtosRunnerTickRate` | At 100 ticks per second, twenty waits of 2 ms on a condition that never holds: each lasts at least its time and asks the condition at most five times, so the wait is not cut to nothing; the waits for an event still end by the event |
| `TestRtosRunnerBatch` | Two stacks over `BatchLink`, each runner's work function calling the link's `Process()`: a megabyte from the client to the server over one connection, with the rate checked against one frame per poll interval; a caller that shares the runner of a flood gets the stack in each round of the flood |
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
| `TestTcpConnectionOutOfOrder` | With `TcpOutOfOrder`: every order of the segments of four families (three and four pieces, overlapping, crossing RCV.NXT, and one covering the others) gives the bytes, the state, the acknowledgment and the window of the ordered delivery; a full list drops the segment that touches no range and owes its duplicate ACK; a segment that crosses the edge of the window is cut at it; the reads between segments keep the offsets; a FIN beyond RCV.NXT is remembered once and cuts the ranges; a fresh open forgets the old ranges; a released connection resets for text beyond RCV.NXT; the later bytes at a written-ahead place win; the wrap of the sequence numbers and of the ring | A FIN remembered by an aborted connection is not taken by the next connection of the slot.
| `TestTcpConnectionPair` | Two connections against each other: a simultaneous open, and 200 KB each way through 2048-byte rings with loss, delay and duplicates in four mixes over eight seeds. The data is identical, both ends close, each fault fires, and the simulated time stays below its bound |
| `TestTcpConnectionTable` | The claim and release of the slots, the generation that wraps past 65535 without 0, the lookup by remote end and local port, the free rule with a reset waiting, the local port of RFC 6056 algorithm 3, the initial sequence number of RFC 6528 section 3, the quoted sequence number of ICMP, the settings of `Tcp()`, the limits of the builder (32 connections, rings of 536 and 65535 bytes, 200 and 60000 ms, 1 ms, the largest interval) checked at compile time, and a free slot that holds no port |
| `TestInterfaceTcpClient` | The life of an active connection with its frames compared byte for byte, the gratuitous ARP and the ARP request, the RST for a closed port, no reset to a broadcast or group address, UDP that sends while TCP waits for the same next hop, and a table without `Tcp()` that counts the segment as unsupported | The ACK without SYN does not establish a connection in SYN-SENT; the SYN,ACK window limits the first send; the text of the SYN,ACK is received.
| `TestInterfaceTcpRefusals` | The refusals of `ConnectTcp()` in their order: the parameters, our own address, the route, a given port in use, and a full table |
| `TestInterfaceTcpStatistics` | The eight TCP counters exact over a scripted life (a connect, data both ways, a retransmission, a bad checksum, a reset in and out, a failure), each failure (a `ClearAddress()`, a time-out, a refused opening, a reset) counted once, a refused reset not counted, a malformed segment counted as malformed, and a segment that waits for ARP counted as sent |
| `TestInterfaceTcpFrames` | A frame cut at every length, a SYN with IPv4 options and padding, the segment sizes for each MSS option of the peer, the largest segment for rings of 536, 2048, 2919, 2920 and 4096 bytes (half the ring, at most the link's MTU less 40), a transmit buffer of 590 bytes giving segments of 536 bytes, the announced size taken from the receive ring when that is smaller, a segment in a frame to the broadcast or a group MAC address that gets no answer, and two resets to closed ports in one poll |
| `TestInterfaceTcpClock` | The life of a connection with the clock moving at each reading (a zero window, keep-alive, close, TIME-WAIT, FIN-WAIT-2), and the builder's give-up time, minimum retransmission time and lifetime, each checked at its limit |
| `TestInterfaceTcpSlots` | Four connections at once to one remote end with consecutive ports and `busy` for the fifth, a slot used again with its stale handle, a failed connection that keeps its error until `CloseTcp()`, `CloseTcp()` in each state, `AbortTcp()`, ARP that answers late or never, and an address change; `ClearAddress()` fails the open connections and keeps the status of the others; `ShutdownTcp()` sends its FIN and `ReceiveTcp()` its window update in the call; the send ring holds the builder's size; a SYN that waits for the gateway takes no second place of the pending table; a live cache entry is used and an expired one waits; rings of 65535 bytes carry a send of 65535 bytes to the end |
| `TestInterfaceTcpWire` | The link refuses a frame in the middle of a burst, and a FIN and a RST: a refused segment is sent again by the next poll, and a refused reset is not sent again |
| `TestInterfaceTcpPair` | A simultaneous open between two interfaces with given local ports, 20 KB each way through 2048-byte rings, and the close from each side; 10 KB from a default 2048-byte ring to a receiver with a 16384-byte ring that does not read, with Nagle on and off, whose ring empties in a few steps of the clock |
| `TestInterfaceTcpListeners` | The listeners over a simulated wire: the frames of a passive open, with its MSS option; the refusals of `ListenTcp()` in their order; an ephemeral port; a SYN for a connection that exists goes to that connection; a full backlog drops a SYN in silence, and a SYN gets in once the connection is accepted; a RST or the 10 s handshake time-out frees a pending slot; an ICMP quote of a SYN,ACK; a listener closed and opened again on its port takes no connection of the old one; `AcceptTcp()` in the order of establishing; a pending connection that the peer ends; the SYNs that are not taken; an address change; a listener and an active connection on one port; and a server and a client of two interfaces, 100 KB each way and a simultaneous close | A SYN from port 0, a SYN with RST or ACK, and a half-open connection that a retransmitted SYN touches are not accepted; an ephemeral listener port skips a connection's port; passive opens count in `connectionsOpened`; the listener's noDelay and keep-alive reach the connection; a SYN to a group MAC address gets no answer; sixteen listeners at once; the peer's MSS sets the segment.
| `TestInterfaceTcpTimeWait` | The TIME-WAIT table over a simulated wire: a closed connection's slot is free at once, and the last ACK goes out before the slot moves (a link that refuses it keeps the slot); a FIN-WAIT-2 connection the application let go hands over to the table, which takes the peer's FIN, resets the peer's new text inside the window, and refuses a ConnectTcp on its port; a RST with the exact RCV.NXT removes an entry and another RST does not; a segment with no SYN, no FIN and no text (a bare ACK) is never answered; any other segment that is not acceptable, or whose acknowledgment number is out of range, is answered with the ACK from the source MAC, with the window we advertised last; a FIN again gets its ACK without a new time; the four checks of the entry's order are tested on old, half old, new and beyond-window text, with a right, an old and a future acknowledgment number, and a segment without ACK; a lost ACK of our last text is answered after our close; a full table replaces the oldest entry; a SYN after RCV.NXT reopens the four-tuple with an initial sequence number after the old SND.NXT, both from the clock and at the same clock time, and is dropped when no slot is free; a SYN with no listener is answered with an ACK; an entry expires across the wrap of the clock; the ephemeral search and an address change respect the entries; and 50 clients from one port take turns at one listener in less than 2 MSL | The table holds 4 entries for `Tcp()` and 255 for `TcpTimeWait(255)`; a full table evicts the oldest of two; an entry with a closed window takes only the exact RCV.NXT; the answers go to the peer's port, and an unacceptable text without ACK gets its ACK.
| `TestInterfaceTcpIcmp` | The ICMP errors that quote TCP: each code 0 to 5 of Destination Unreachable, the soft errors, the refusal of an opening connection by codes 2 and 3, the next-hop MTU of code 4 at 0, 67, 68, 575, 576, 1400 and 9000, the quotes out of flight, a quote of UDP, a quote cut short at every length, a quote of another remote end, port or source, a quote whose header has fewer than five words, a quote with four bytes after the header, and the interface without `Tcp()` |
| `TestTapInterop` | Over a Linux TAP device named by `VHAL_TAP`: the kernel's ping answered three times, a UDP datagram each way up to 1472 bytes echoed byte for byte, and a closed UDP port refused with `ECONNREFUSED`. Without `VHAL_TAP` it is skipped |
| `TestTapTcpInterop` | Over the same TAP device, against the Linux kernel's TCP: 1 MB each way at once with the close from each side, the half close both ways, a kernel reset, a refused port in each direction, a zero window on each side, four connections at once, `AbortTcp`, Nagle on and off, and keep-alive. The first three cases run again through a `FaultLink` at 1 %. The kernel as the client of our listener: 1 MB each way with the close from each side, a kernel reset, ten clients one after another, and four clients at once against a backlog of two. Both TAP tests hold the `tap-device` resource, so they never run together. Without `VHAL_TAP` it is skipped |
| `TestTapHttpInterop` | Over the same TAP device, our `HttpServer` on a `SocketListenerPort` against `curl` of the container: a GET, a POST of 1 MB whose count and sum the server reports, ten requests in one `curl` process with one connection accepted, and eight `curl` processes at once. Our `HttpClient` reads 1 MB from `python3 -m http.server` and checks its length and sum. A program that is not on the `PATH` prints `VHAL_SKIP:` and its cases do not run. Without `VHAL_TAP` it is skipped |
| `TestInterfaceTcpFaults` | Two interfaces on a simulated wire, each end's frames through a `FaultLink`: 300 KB each way at once, under eight seeds and four mixes (loss, reorder and duplicates at 5 %, and all three with 1 % bit errors). The data is identical, each fault of the mix fires, both ends close, and the slots are free after 2 MSL. Each run is made without `TcpOutOfOrder`, with it at one end, and with it at both ends, and the simulated time of each run is printed. One run more of the first mix has a listener on the second end, which accepts the connection after two seconds; it is made without the option and with it at both ends |
| `TestInterfaceTcpRandom` | Two interfaces with `Tcp(4)` and 536-byte rings, each with two listeners, a random sequence of opens, sends, receives, closes, aborts, stale handles, injected segments and ICMP errors, address changes and clock jumps across the wrap of 2^32, over faulty wires, three seeds without `TcpOutOfOrder` and the same three with it at both ends. The bytes are a prefix of the stream, the counters are monotone and exact, and every slot is free at the end. Three more runs have the rings from an allocator that refuses now and then: after every step a free slot holds no block and its rings are empty, each busy slot holds two blocks, and the allocator's live blocks are exactly those, and at the end the allocators are empty |
| `TestInterfaceService` | `Interface::SetServiceHandler()` hands the handler to the link and returns its status, and the handler runs when a frame arrives; a removed handler is not called; a link without a service handler answers `notSupported`; `HasFrame()` says whether a frame waits and takes nothing |
| `TestInterfaceDeadline` | `MillisecondsToDeadline()` is exact. Two pairs of stacks run the same scripts with the same seeds, one polled every millisecond and one only when a frame waits, after a call of the application and at its deadline: their logs of sent frames are equal, over the open, transfers both ways, a slow reader, a zero window, a peer that vanishes, closes from each side, a handshake and a connect with no answer, ARP without an answer, keep-alive, a link that refuses frames, a released connection whose peer is silent until its give-up, three random runs, four fault mixes, and the four builder variants. A deadline is never 0 after a pass, the polls are bounded, an idle connection costs none, and the retransmission, ARP retry and keep-alive times are exact across the wrap |
| `TestInterfaceTcpAllocator` | The rings from an allocator: the socket's sizes checked (536 to 65535 bytes, the odd ones carried through a transfer) and asked with alignment 1; `notReady` without an allocator, `notSupported` for a size without the option, and `outOfMemory` with one block given back when the other is refused; `SetTcpAllocator()` returns `busy` while blocks are held; the interface's destructor gives back what it holds; each way that a slot frees its blocks, at once or at the next `Poll()` (abort, reset, handshake time-out, the TIME-WAIT table, the last ACK, a closed listener, an address change), a held handle keeping them until it goes; a RST and a SYN in one `Poll()`, and a TIME-WAIT entry and a SYN in one `Poll()`, with room for one connection; a SYN without memory dropped and counted; `Memory::Heap`, `PoolAllocator` and `ManagedHeap` over cells; `SocketPort` reporting no memory as `busy`; and 50 clients one after another |
| `TestTcpTimeWaitMatrix` | Fourteen kinds of segment to a TIME-WAIT entry and to a released connection in FIN-WAIT-2, against RFC 9293 section 3.10.7.4, and the SYN that reopens the four-tuple with and without a listener and a free slot |
| `TestInterfaceTcpTimeWaitExpiry` | A frame for an entry whose time has passed, before a poll has removed it | The second FIN at RCV.NXT gets its ACK without more time, a poll removes the expired entries, and a FIN taken late starts the 2 MSL again.
| `TestTcpFastRetransmit` | One lost segment of ten is sent again on the third duplicate ACK, with no timer, against a scripted receiver and between two stacks |
| `TestTcpPassiveSynInSynReceived` | Another SYN to a half-open connection of a listener returns it to LISTEN |
| `TestTcpPassiveOutOfOrderClose` | An accepted connection closed while a gap is open and the peer's FIN waits behind it |
| `TestTcpAddressChangeStates` | Another address, no address and another gateway in six states of a server's connection |
| `TestTcpServerLiveness` | A server for a long simulated time against ten kinds of peer and four kinds of application, with and without keep-alive, with both sources of the rings: every slot, backlog place, entry and block is free at the time that the settings give |
| `TestTcpServerLimits` | The largest settings across the wrap of the clock: 16 listeners, a backlog of 255, 255 TIME-WAIT entries, 16 out-of-order ranges, and rings of 536 and 65535 bytes |
| `TestTcpListenerCalls` | The calls of a listener and its connections in every order of three, with a client between any two of them |
| `TestTcpAllocators` | The rings from a heap that is defragmented during a transfer, from blocks at odd addresses between guard bytes, and from a `ManagedHeap`; exhaustion and recovery |
| `TestSocketPortRobustness` | `SocketPort` with more data than both rings hold, destroyed with bytes in its ring, at the timeouts 0, 1 and the largest, and across the wrap of the clock |
| `TestSocketPortRunners` | `SocketPort` over runners that poll at random moments or not at all, while the peer resets, closes, sends or falls silent between two calls |
| `TestSocketListenerPortOrders` | `SocketListenerPort` in every order of three calls, and a pooled connection that is used again: nothing of the old one shows in the new one |
| `TestSocketListenerUsers` | What the servers rely on: a full pool, a reset before `Accept()`, the peer of a closed connection, and the bytes before the peer's FIN |
| `size` | The interface's text and RAM on a Cortex-M4 and a Cortex-M0+, without and with Statistics(), as its cost over a baseline with the same fake link, and the socket and TCP rows of [Choosing Sizes](Tcp.md#choosing-sizes) |
