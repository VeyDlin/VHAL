# TCP/IP: TCP connections

`Tcp(connections, sendBytes, receiveBytes)` adds TCP connections to the interface: client connections of RFC 9293, each with its own send ring and receive ring. With `TcpListeners()` the same table also takes server connections, which a listener accepts from peers. The application opens a client connection with `ConnectTcp()`, moves data with `SendTcp()` and `ReceiveTcp()`, and ends it with `ShutdownTcp()`, `CloseTcp()` or `AbortTcp()`. Nothing waits. `Poll()` drives the connections from the application's loop, and the interface has no thread of its own. Without `Tcp()` the interface has no TCP code and no TCP storage.

The code is in `TcpConnection.h` (one connection), `TcpConnectionTable.h` (the slots and their handles), `TcpListenerTable.h` and `TcpTimeWaitTable.h` (the listeners and the TIME-WAIT entries), and `Interface.h` (the calls, and the segments that go in and out). The sockets of [SocketPorts](SocketPorts.md) run HTTP, WebSocket and MQTT over these calls. The builder options are in the [TCP/IP](Readme.md#builder-options) overview, and the ones of TCP are in [Builder Options](#builder-options) below.

## What Is There and What Is Not

There is:

- client connections and server connections, several at once, each with its own two rings;
- the states of RFC 9293 section 3.3.2, simultaneous open, and a half close: `ShutdownTcp()` ends the send side, and the connection still receives;
- retransmission with the RFC 6298 timeout, congestion control of RFC 5681 with the NewReno recovery of RFC 6582, Nagle, delayed acknowledgments, silly window avoidance and zero-window probes;
- keep-alive (off by default), the connect timeout, the handshake time-out of a listener, and the give-up time;
- the checks of RFC 5961 against blind resets, SYNs and ACKs;
- the ICMP errors that quote a connection's segment (RFC 1122 section 4.2.3.9, RFC 5927 section 4.1), and the next-hop MTU of RFC 1191;
- a TIME-WAIT table (`TcpTimeWait()`, four entries with `Tcp()`), out-of-order text (`TcpOutOfOrder()`, off by default), and rings from an allocator that the application gives (`TcpBuffersFromAllocator()`, off by default).

These are not there yet:

- SYN cookies. A listener bounds its half-open connections with its backlog and ends them at the handshake time-out;
- window scaling, SACK and timestamps. A window is at most 65535 bytes;
- IPv6. Urgent data is not sent, and an urgent pointer is ignored;
- an RTOS runner. The calls and `Poll()` run from one task with no lock. That is step 4 of the [stage plan](Readme.md#stage-plan);
- a run on a board. The stack has run in host tests, on a simulated wire, and over a Linux TAP device against the kernel's TCP, which the TAP tests do when `VHAL_TAP` names a device. It has not run on a board yet: that is step 5.

## Builder Options

| Option | Range | Default | Meaning |
|--------|-------|---------|---------|
| `Tcp(connections, sendBytes, receiveBytes)` | connections 1 to 32; each ring 536 to 65535 bytes | `1`, `2048`, `2048` | The connections, and the send and receive ring of each one |
| `Random<&fn>()` | `uint32 (*)()` | none | The random words of the sequence numbers and the ports. Required with `Tcp()`. See [Random Source](#random-source) |
| `TcpListeners(count)` | 1 to 16 | off | The listeners: the ports that a caller may listen on at once. Needs `Tcp()`. See [Listeners](#listeners) |
| `TcpMinimumRetransmitMs(milliseconds)` | 200 to 60000 | `1000` | The smallest retransmission timeout (RFC 6298 section 2.4) |
| `TcpMaximumSegmentLifetimeMs(milliseconds)` | 1 to 1073741823 | `30000` | The maximum segment lifetime. TIME-WAIT lasts 2 MSL, which is 60 seconds by default. The limit keeps 2 MSL within 32 bits |
| `TcpTimeWait(entries)` | 0 to 255 | `4` | The TIME-WAIT table: the four-tuples of connections that have ended. A connection whose handle is let go moves there once its last ACK is out, and its slot is free at once. The table answers the segments of its peer, and a full table replaces its oldest entry. `0` leaves the table out, and a slot then waits for 2 MSL. See [TIME-WAIT Table](#time-wait-table) |
| `TcpOutOfOrder(ranges)` | 1 to 16 | off (`4` when called without a count) | The ranges of out-of-order text that each connection keeps in its receive ring. See [Out-of-Order Text](#out-of-order-text) |
| `TcpBuffersFromAllocator()` | off | off | The rings come from the `IPinnedAllocator` that `SetTcpAllocator()` gives, and not from the table: a connection takes two pinned blocks when it is claimed and gives them back when its slot is free. Without the allocator `ConnectTcp()` and `ListenTcp()` return `notReady`, and a block that the allocator cannot give makes `ConnectTcp()` return `outOfMemory`. The socket's `sendBytes` and `receiveBytes` of 536 to 65535 bytes (0 for the builder's size) need this option. Needs `Tcp()`. See [Memory](#memory) |
| `TcpGiveUpMs(milliseconds)` | 1000 to 2147483647 | `100000` | The time without progress after which a connection gives up (RFC 1122 section 4.2.3.5). The timers take at most 2147483647 ms, and `Ticks::Elapsed` reports an interval only at a poll before the 32-bit counter wraps |

`Tcp()` needs `Random<&fn>()` and a transmit buffer of at least 590 bytes: 54 bytes of Ethernet, IPv4 and TCP headers, and the 536 bytes that every host must take (RFC 9293 section 3.7.1). Without the random function, or with a smaller buffer, the build fails. The timing options are accepted without `Tcp()`, and then they have no effect. `TcpListeners()`, `TcpOutOfOrder()`, `TcpTimeWait()` and `TcpBuffersFromAllocator()` each need `Tcp()`, and the build fails without it.

A ring holds at most 65535 bytes, the largest window that the 16-bit field of the header carries.

## Client Connections

### Functions

All of these exist only with `Tcp()`. Each one that changes a connection runs the connection's timers and sends its output at once, without waiting for `Poll()`. The functions of the listeners are in [Listeners](#listeners).

| Function | Returns | Meaning |
|----------|---------|---------|
| `Result<TcpSocket> ConnectTcp(Endpoint to, const TcpSocketSettings& socketSettings = {})` | the handle, or a refusal | Starts an active open (RFC 9293 section 3.10.1). It returns at once. The SYN goes out in the call, or waits for the ARP reply of the next hop. The refusals are listed below |
| `Result<uint32> SendTcp(TcpSocket, std::span<const uint8>)` | the bytes the ring took | Queues data in the send ring, and sends what the window allows. The ring takes what fits, so a count below the size of the data is normal. `busy` when the ring is full and takes nothing; `connectionClosed` after `ShutdownTcp()` and in the closed state; the stored error after a failure; `notExist` for a stale handle |
| `Result<uint32> ReceiveTcp(TcpSocket, std::span<uint8>)` | the bytes taken | Takes the bytes of the receive ring. `timeout` when no bytes have come yet; `connectionClosed` after the peer's FIN, once the ring is empty; the stored error after a failure, once the ring is empty; `notExist` for a stale handle. The bytes come first, also after an error |
| `ResultStatus ShutdownTcp(TcpSocket)` | `ok` | Ends the send side. The FIN follows the queued data and goes out at once. After it, `SendTcp()` gives `connectionClosed`, and `ReceiveTcp()` still takes bytes. In SYN-SENT the connection is deleted at once. Also the stored error, `connectionClosed` in the closed state, and `notExist` |
| `ResultStatus CloseTcp(TcpSocket)` | `ok`, or `notExist` | The application lets go of the handle, and the handle is stale at once. Queued data still goes out, then the FIN. If received bytes are unread, the connection closes at once and a RST goes to the peer. The slot is free when the connection has closed |
| `ResultStatus AbortTcp(TcpSocket)` | `ok`, or `notExist` | Ends the connection at once. A RST goes to the peer when the state has a connection to tear down, and the slot is free at once. The RST goes out like any segment: with no ARP entry for the next hop it waits for the reply, and it is lost when the link or the pending table refuses it |
| `Result<TcpStatus> StatusOf(TcpSocket) const` | the status, or `notExist` | Reads the state, the error, the bytes that `ReceiveTcp()` takes now, and the room that `SendTcp()` has now |
| `TcpStatistics GetTcpStatistics() const` | the counters | Exists with `Tcp()` and `Statistics()`. See [TCP Statistics](#tcp-statistics) |
| `uint32 MillisecondsToDeadline() const` | the milliseconds to the next deadline, or `Ticks::NoDeadline` | The time a thread may sleep after a pass of `Poll()`: the least of the ARP retries, the waiting packets and each connection's timers. A segment that a link that is up refused is due in 1 ms. Output that waits for a link that is down is not due by a clock: the link's service handler wakes the thread when the link comes up, and the thread wakes at least every 100 ms meanwhile. A segment that waits for ARP counts with its packet. The expiry of ARP and TIME-WAIT entries is not a deadline. |

The refusals of `ConnectTcp()` are checked in this order. The first one that holds is returned:

1. `invalidParameter` for a port of 0, a connect timeout of 0 or above 2147483647, a keep-alive above 2147483647, and a destination that is zero, broadcast, multicast, loopback or class E.
2. `notSupported` for a ring size other than 0 without `TcpBuffersFromAllocator()`, and `invalidParameter` for a ring size outside 536 to 65535 with it.
3. `notReady` without an address, and without an allocator when `TcpBuffersFromAllocator()` is built.
4. `invalidParameter` for our own address.
5. `networkIsUnreachable` for a destination off the subnet when there is no gateway.
6. `addressAlreadyInUse` for a given port that a connection or a TIME-WAIT entry holds with the same remote end.
7. `busy` when every connection is open.
8. `messageTooLong` when the link or the transmit buffer is too small for a 64-byte segment.
9. `outOfMemory` when the allocator gives no block for the rings. Then no slot is taken and nothing is sent.

`TcpSocketSettings` is the last argument of `ConnectTcp()`. Each field has a default, so `{}` is a valid argument:

| Field | Default | Meaning |
|-------|---------|---------|
| `noDelay` | `false` | Turns off the Nagle algorithm (RFC 1122 section 4.2.3.4) |
| `connectTimeoutMs` | `180000` | The time the handshake may last before the connection fails with `connectionTimedOut`. A value of 0, or above 2147483647, is refused by `ConnectTcp()` with `invalidParameter`. RFC 1122 section 4.2.3.5 asks for at least three minutes for a SYN |
| `keepAliveMs` | `0` | The idle time before the first keep-alive probe (RFC 1122 section 4.2.3.6). 0 turns keep-alive off, and a value above 2147483647 is refused by `ConnectTcp()` with `invalidParameter`. Later probes follow every 10 seconds, and when none is answered for the give-up time, the connection fails with `connectionTimedOut` |
| `localPort` | `0` | The local port that the caller asks for. 0 lets the interface choose one, in the ephemeral range (RFC 6056 section 3.3.3). A port that a connection holds with the same remote end gives `addressAlreadyInUse` |
| `sendBytes` | `0` | The send ring of this connection. 0 takes the builder's size. Any other value needs `TcpBuffersFromAllocator()` and then is 536 to 65535 bytes; without it, a value other than 0 is `notSupported` |
| `receiveBytes` | `0` | The receive ring of this connection, with the same rules as `sendBytes` |

`TcpStatus` is what `StatusOf()` returns:

| Field | Meaning |
|-------|---------|
| `state` | The `TcpState` of the connection |
| `error` | `ok`, or the status that failed the connection. The connection keeps its slot until `CloseTcp()` is called |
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
| `synReceived` | A SYN has come in a simultaneous open, and our SYN is sent. A listener's connection is in this state until the peer's ACK comes |
| `established` | The handshake is done, and data can go both ways |
| `finWait1` | Our FIN is sent, and it is not yet acknowledged |
| `finWait2` | Our FIN is acknowledged, and the peer's FIN has not come |
| `closeWait` | The peer's FIN has come, and our side is still open |
| `closing` | Both FINs are sent, and our FIN is not yet acknowledged |
| `lastAck` | The peer's FIN has come, and our FIN is sent and not yet acknowledged |
| `timeWait` | The connection is closed on our side and waits 2 MSL (RFC 9293 section 3.6.1). It keeps its slot until then, or its entry is in the TIME-WAIT table |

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
| A RST from the peer | `connectionReset`. The exceptions: a RST with an ACK in SYN-SENT gives `connectionRefused`, and so does a RST in SYN-RECEIVED of an active open. A RST in SYN-RECEIVED of a listener's connection ends it with no error (see [Listeners](#listeners)). A RST in CLOSING, LAST-ACK or TIME-WAIT closes the connection with no error when the send ring is empty, and with `connectionReset` when text is still in it |
| An ICMP Destination Unreachable with code 2 or 3 that quotes a segment, while the connection is in SYN-SENT | `connectionRefused` at once |
| The same ICMP codes in any other state, and ICMP codes 0, 1 and 5 (network, host and source route unreachable) | A soft error: `connectionRefused`, or `networkIsUnreachable`. It is reported only when the connection then gives up, and it is forgotten when new data is acknowledged |
| `SetAddress()` to another address, or `ClearAddress()` | `networkDroppedConnection`. Nothing is sent for the connection |
| `AbortTcp()` or `CloseTcp()` by the application | No error. The handle is stale |

An ICMP error acts on a connection only when the segment it quotes is one of the connection's, from our address to its remote end, and its sequence number is in flight, between SND.UNA and the highest number sent (RFC 5927 section 4.1). Any other ICMP error is counted in `icmpIgnored`.

An ICMP Destination Unreachable with code 4 (fragmentation needed) does not end a connection. It lowers the segment size to the next-hop MTU less 40 bytes, and the data is sent again in smaller segments. A next-hop MTU of 0 (a router with no next-hop MTU, RFC 1191 section 5) or below 68 is ignored. A value below 576 is taken as 576, which is the 536-byte segment that every host must take plus 40.

### Poll

`Poll()` takes every waiting frame. Then it runs the ARP timers, and after them the timers and the output of each open connection. The output of a connection sends every segment that it is due, and stops at the first segment that the link refuses. That segment is asked for again in the next pass. A refused reset is the exception: it is sent once, and it is lost when the link refuses it.

Poll as often as the loop allows. The timers have a resolution of 1 millisecond. When `Poll()` runs late, each timer is handled once at that call. A late call retransmits once and doubles the timeout once, and it ends the give-up time or TIME-WAIT when their time has passed. It does not catch up on the missed periods. Frames that wait on the link are taken only by `Poll()`, and a frame the link drops is sent again by the peer.

### Example: a Client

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

## Listeners

`TcpListeners(count)` makes the table take server connections as well. A listener is a port that the interface accepts connections on: `ListenTcp()` opens it, `AcceptTcp()` hands out the connections that peers have opened, and `CloseTcpListener()` frees the port. A listener needs no address of its own, and it stays through an address change. A SYN is taken only when the interface has an address, and it is for that address. The listener's connections come from the same table as the client connections, so `connections` of `Tcp()` must cover the backlog of all the listeners and the connections that the application holds.

| Function | Returns | Meaning |
|----------|---------|---------|
| `Result<TcpListener> ListenTcp(uint16 port, const TcpListenerSettings& listenerSettings = {})` | the handle, or a refusal | Opens a listener on the port. Port 0 takes a free ephemeral port (RFC 6056 section 3.3.3), which is one that no connection, no TIME-WAIT entry and no listener holds. The refusals are listed below |
| `Result<TcpSocket> AcceptTcp(TcpListener)` | the handle of the connection, or `timeout` | Hands out the established connection that nobody has accepted and that was established first. A connection is given out when its handshake is done, also when its peer has already sent its text and its FIN. A connection that failed before it was accepted is not given out, and its slot is free. `timeout` when none is established, and `notExist` for a stale handle |
| `ResultStatus CloseTcpListener(TcpListener)` | `ok`, or `notExist` | Closes the listener and frees its port. Each connection that nobody has accepted is aborted: a RST goes to its peer at once, and its slot is free. The accepted connections are not touched. `notExist` for a stale handle |
| `Result<uint16> LocalPortOf(TcpListener) const` | the port, or `notExist` | The port of an open listener. `notExist` for a stale handle |

The refusals of `ListenTcp()` are checked in this order: `invalidParameter` for a backlog of 0, a handshake time-out of 0 or above 2147483647, and a keep-alive above 2147483647; `notSupported` or `invalidParameter` for a ring size, as for `ConnectTcp()`; `notReady` with `TcpBuffersFromAllocator()` and no allocator; `addressAlreadyInUse` for a port that a listener holds (a connection that holds the port does not refuse it); and `busy` when every listener is open.

`TcpListenerSettings` is the second argument of `ListenTcp()`. Each field has a default, so `{}` is a valid argument:

| Field | Default | Meaning |
|-------|---------|---------|
| `backlog` | `2` | The connections that nobody has accepted, half open and established together, at most this many. At least 1, and at most 255 (a byte). A SYN that finds the backlog full is dropped in silence |
| `handshakeTimeoutMs` | `10000` | The time that a half-open connection waits for the peer's ACK before it ends with `connectionTimedOut`. From 1 to 2147483647. It is 10 seconds, not the three minutes of an active open, so that a few SYNs without an answer do not hold a server for minutes (RFC 4987 section 3.4 names the timer) |
| `noDelay` | `false` | Turns off the Nagle algorithm on each accepted connection |
| `keepAliveMs` | `0` | The idle time before the first keep-alive probe, on each accepted connection. 0 turns keep-alive off. From 0 to 2147483647 |
| `sendBytes` | `0` | The send ring of each accepted connection. 0 takes the builder's size. Any other value needs `TcpBuffersFromAllocator()` and is 536 to 65535 bytes |
| `receiveBytes` | `0` | The receive ring of each accepted connection, with the same rules as `sendBytes` |

### Arrivals

What a segment does when no connection holds its ports (RFC 9293 section 3.10.7.2):

- A SYN to the port of a listener, from a peer that `ConnectTcp()` could reach, opens a passive connection. It goes to SYN-RECEIVED, and its SYN,ACK goes out. The text in the SYN is not queued. The initial sequence number is chosen as for an active open.
- A SYN from a peer that `ConnectTcp()` would refuse as a destination (port 0, our own address, a bad source, or no route) is dropped in silence.
- A SYN that finds no room is dropped in silence, so that the peer tries again. It finds no room when the backlog of the listener is full, or when no slot of the table is free. Each such SYN counts in `connectionsDropped`.
- A SYN to a port with no listener gets the reset of a closed port.
- A RST at RCV.NXT, or another SYN inside the window, ends a listener's connection in SYN-RECEIVED with no error, since the connection goes back to LISTEN. Its slot is then free, and the peer's next SYN opens a new connection.

The backlog counts the connections of a listener that AcceptTcp has not handed out yet, half open and established. A connection leaves the count when AcceptTcp gives it out, and when it ends: a RST from the peer, the handshake time-out, a time-out, or an address change. Its slot is free at once when it ends, since nobody holds it.

A half-open connection ends after `handshakeTimeoutMs` with `connectionTimedOut`. An established connection that nobody accepts has no time-out of its own. If its peer vanished without a FIN or a RST, it stays in the backlog until the keep-alive of `keepAliveMs` ends it. Set `keepAliveMs` in the listener's settings for such a server. Without it, the connection ends only when data is in flight and the give-up time passes.

There are no SYN cookies. The backlog and the handshake time-out are the only bound on half-open connections.

### Listener Example

The example is a server with one listener on port 7. It echoes what each peer sends, with four connections at once and a backlog of two. It has no blocking call: `Step()` polls the interface, accepts a connection when a session is free, and moves each session a little. A connection that nobody accepts waits in the stack, and a SYN that finds no room is dropped, so the peer tries again.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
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


// Six connections: four sessions of accepted peers, and a backlog of two.
inline constexpr auto BuildEchoInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Tcp(6U).TcpListeners(1U);
}


using EchoInterface = TcpIp::Interface<&BuildEchoInterface>;


// One accepted connection, and the bytes it has taken and not yet sent back: they are the bytes from begin to end of the buffer.
struct EchoSession {
	TcpIp::TcpSocket socket;
	std::array<uint8, 256U> buffer{};
	std::size_t begin = 0U;
	std::size_t end = 0U;
};


class EchoServer {
public:
	explicit EchoServer(EthernetLink& link) : stack(link) {
	}


	// Sets the address of the interface, and opens the listener on port 7. A peer that is not accepted after its SYN waits in the backlog.
	ResultStatus Start() {
		ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
		if (addressed != ResultStatus::ok) {
			return addressed;
		}

		TcpIp::TcpListenerSettings settings;
		settings.backlog = 2U;
		settings.noDelay = true;
		settings.keepAliveMs = 60000U;
		Result<TcpIp::TcpListener> opened = stack.ListenTcp(7U, settings);
		if (opened.IsErr()) {
			return opened.Error();
		}

		listener = opened.Value();
		return ResultStatus::ok;
	}


	// One pass of the loop: the interface takes the frames that waited, a waiting connection is accepted into a free session, and each
	// session moves its bytes once. The application calls it in its loop, and it never waits.
	void Step() {
		stack.Poll();
		Accept();
		for (EchoSession& session : sessions) {
			Serve(session);
		}
	}


private:
	EchoInterface stack;
	TcpIp::TcpListener listener{};
	std::array<EchoSession, 4U> sessions{};


	// Takes one established connection into a free session. With every session in use, nothing is taken, and the connection waits in the stack.
	void Accept() {
		EchoSession *freeSession = FindFree();
		if (freeSession == nullptr) {
			return;
		}

		Result<TcpIp::TcpSocket> accepted = stack.AcceptTcp(listener);
		if (accepted.IsOk()) {
			freeSession->socket = accepted.Value();
			freeSession->begin = 0U;
			freeSession->end = 0U;
		}
	}


	// Reads when the buffer is empty, and sends what it holds when it is not. A failure, or the peer's FIN after its last byte, closes the
	// connection: the close sends the bytes that are queued, then the FIN, and the slot is free.
	void Serve(EchoSession& session) {
		if (!session.socket.IsValid()) {
			return;
		}

		if (session.begin == session.end) {
			Result<uint32> received = stack.ReceiveTcp(session.socket, session.buffer);
			if (received.IsOk()) {
				session.begin = 0U;
				session.end = received.Value();
			} else if (received.Error() != ResultStatus::timeout) {
				Release(session);
			}

			return;
		}

		std::span<const uint8> pending(session.buffer.data() + session.begin, session.end - session.begin);
		Result<uint32> sent = stack.SendTcp(session.socket, pending);
		if (sent.IsOk()) {
			session.begin += sent.Value();
		} else if (sent.Error() != ResultStatus::busy) {
			Release(session);
		}
	}


	void Release(EchoSession& session) {
		static_cast<void>(stack.CloseTcp(session.socket));
		session.socket = TcpIp::TcpSocket{};
	}


	EchoSession *FindFree() {
		for (EchoSession& session : sessions) {
			if (!session.socket.IsValid()) {
				return &session;
			}
		}

		return nullptr;
	}
};
```

The application calls `Start()` once and `Step()` in its loop, from one task.

## TIME-WAIT Table

`TcpTimeWait(entries)` keeps the four-tuples of connections that have ended, so that their slots are free at once. The default with `Tcp()` is 4 entries, and `TcpTimeWait(0)` leaves the table out.

- A connection whose handle the application lets go moves into the table once its last output is out. That is from TIME-WAIT, or from FIN-WAIT-2 when the handle was let go, and its slot is free at once. Until then the handle keeps the slot.
- A segment for an entry is answered from the table, by the rules of RFC 9293 section 3.10.7.4 for TIME-WAIT. An answer goes to the source MAC of the frame, with no ARP and no pending slot.
- A RST with the exact RCV.NXT removes the entry. Another RST inside the window gets an ACK, and one outside the window is dropped.
- A SYN inside the window that does not reopen the four-tuple gets an ACK. A peer that has restarted answers it with a RST at RCV.NXT, which removes the entry, and its next SYN opens a new connection.
- A SYN with a sequence number after RCV.NXT, to a port with a listener, reopens the four-tuple (RFC 6191): the entry is removed and a new connection is opened, with an initial sequence number after the entry's SND.NXT. With no room the SYN is dropped and the entry stays.
- An entry lasts 2 MSL, and it expires at a poll.
- A full table replaces its oldest entry.
- The ephemeral search and `ConnectTcp()` with a given port respect the entries: a port held by one is not chosen, and a given one is `addressAlreadyInUse`.
- An address change empties the table.

The cost is measured by the size test. The table of 4 entries takes 112 bytes of RAM and 1296 bytes of text on a Cortex-M4 (112 bytes and 1404 bytes on a Cortex-M0+). Without the table a slot in TIME-WAIT waits for its own 2 MSL, and `ConnectTcp()` on the same port waits with it.

## Out-of-Order Text

`TcpOutOfOrder(ranges)` lets a connection keep text that arrives beyond the next byte it expects, so that the transfer does not wait for the gap to be sent again. It is off by default. With it, `ranges` is the number of separate runs of such text that a connection keeps: 4 when the option is called without a count, and at most 16.

- Text beyond RCV.NXT and inside the window is written ahead in the receive ring, and its range is kept, sorted and merged with the ranges that it touches.
- When the gap fills, the bytes up to the end of the first range are published, RCV.NXT moves over them, and an ACK goes out at once (RFC 5681 section 4.2). Each segment beyond RCV.NXT still owes its duplicate ACK.
- With the list of ranges full, a segment that touches no range is dropped, and its sender sends it again.
- A FIN beyond RCV.NXT is remembered by its number, and it is taken when RCV.NXT reaches it.
- When a later segment carries other bytes for a place that was written ahead, the later bytes are written: the peer is wrong either way. What was published is never touched.
- Release, Abort, Fail and a new open clear the ranges.

The cost is measured by the size test. Four ranges take 44 bytes of RAM for each connection, and 772 bytes of text on a Cortex-M4 (936 bytes on a Cortex-M0+), measured against the same program without the option.

## Memory

A slot holds its connection, its key and handle, and its two rings. With the rings in the table, a slot is 4388 bytes on both cores. The size test gives it as the Tcp(4) row minus the Tcp(1) row, divided by three: 22364 - 9200 = 13164, and 13164 / 3 = 4388. Of that, 2048 bytes are the send ring, 2048 bytes the receive ring, and 292 bytes the connection's state with the key and the handle. The table adds a fixed part of 24 bytes once: its secret, its flag and its ephemeral counter. So the connections add `connections * (sendBytes + receiveBytes + 292) + 24` bytes to the RAM of the interface. For `Tcp(1)` with the default rings that is 4412 bytes, and the TIME-WAIT table of 4 entries adds 112 bytes to it.

### TcpBuffersFromAllocator

`TcpBuffersFromAllocator()` takes the rings out of the table. The rings come from the `IPinnedAllocator` that the application gives with `SetTcpAllocator()`, which is called before the first connection and kept for the life of the interface. The allocator must outlive the interface.

- A claimed slot takes two pinned blocks, one for its send ring and one for its receive ring. A block is asked with alignment 1, since the rings hold bytes. The send block is taken first. A refused receive block gives the send block back, so a refusal holds nothing.
- A free slot gives its blocks back in the next call that can free a slot: `Poll()`, `CloseTcp()`, `AbortTcp()`, `CloseTcpListener()` and an address change. A slot that still holds a handle keeps its blocks until the handle is let go, so the bytes of a failed connection stay readable meanwhile.
- `SetTcpAllocator()` returns `busy` while a slot holds a block of the allocator that was set before, and `ok` otherwise. The destructor of the interface gives back the blocks it still holds.
- Without an allocator, `ConnectTcp()` and `ListenTcp()` return `notReady`.
- With an allocator that refuses a block, `ConnectTcp()` returns `outOfMemory`, and no slot is taken. A SYN that finds no memory for a listener's connection is dropped in silence, and counts in `connectionsDropped`.
- `sendBytes` and `receiveBytes` of `TcpSocketSettings` and `TcpListenerSettings` are 0 for the builder's size, and 536 to 65535 bytes otherwise, with this option only.

The size test measures the cost of the rings from a heap. With `Tcp(4)`, the rings in the table take 22364 bytes of RAM on a Cortex-M4. The rings from a `Memory::Heap` of 8192 bytes take 14644 bytes, and the 8192 bytes of the heap are in that program's RAM. The text of that program is 16588 bytes, against 14912 for the rings in the table.

### Example: the Rings from a Heap

The example gives the interface a `Memory::Heap` of 16 KB, from static memory. Each connection takes two blocks of 1024 bytes from it. The heap is wrapped in a `Memory::PinnedAllocatorOf`, which is the `IPinnedAllocator` of the stack.

```cpp
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


inline constexpr auto BuildHeapInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Tcp(2U).TcpBuffersFromAllocator();
}


using HeapInterface = TcpIp::Interface<&BuildHeapInterface>;


// The memory of the heap. It is static, so the program needs no operator new.
inline uint8 ringMemory[16384U]{};


class HeapRings {
public:
	explicit HeapRings(EthernetLink& link) : stack(link), heap(ringMemory), pinned(heap) {
	}


	// Gives the interface its allocator, then opens a connection with 1024-byte rings. The blocks are taken in the call, and they go back
	// when the connection's slot is free after the handle is let go.
	ResultStatus Open(Endpoint peer, TcpIp::TcpSocket& socket) {
		ResultStatus given = stack.SetTcpAllocator(pinned);
		if (given != ResultStatus::ok) {
			return given;
		}

		TcpIp::TcpSocketSettings settings;
		settings.sendBytes = 1024U;
		settings.receiveBytes = 1024U;
		Result<TcpIp::TcpSocket> opened = stack.ConnectTcp(peer, settings);
		if (opened.IsErr()) {
			return opened.Error();
		}

		socket = opened.Value();
		return ResultStatus::ok;
	}


private:
	HeapInterface stack;
	Memory::Heap<> heap;
	Memory::PinnedAllocatorOf<Memory::Heap<>> pinned;
};
```

Any allocator that gives pinned blocks serves the same way. A `PoolAllocator` built with pinned blocks does so, and so does a `Memory::ManagedHeap` over an own manager, which is described in the [heap manager](../../../Utilities/Memory/HeapManager.md) page.

## Random Source

`Random<&fn>()` takes a function that returns 32 random bits. The interface draws a 16-byte secret from four calls of it, and keeps the secret for its life. The secret keys two SipHash-2-4 hashes (`Utilities/Crypto/SipHash`):

- the initial sequence number of a connection, by RFC 6528 section 3: the interface clock in 4 microsecond ticks, that is 250 ticks per millisecond, plus the hash of the local address, the local port, the remote address and the remote port;
- the local port of an active open that asks for port 0, by RFC 6056 section 3.3.3 algorithm 3, in 49152 to 65535: the hash of the local address and the remote end, with a counter that the interface keeps.

The four calls come at the first `ConnectTcp()` that passes the checks of the address, the route and the free slot. Not at construction, since a generator may not run yet when the interface is built. A `ConnectTcp()` that is refused before that draws nothing. A listener's SYN draws them as well, at the first SYN that finds room for its connection.

A weak source makes the connections guessable. The stack trusts the function. A sequence number that an attacker can predict passes the checks of RFC 5961, since those checks test the number against the window, and a predicted number is in it. A chip with a hardware random number generator should pass that generator. A chip without one may seed a generator from noisy sources, such as ADC readings, its unique ID and a cycle counter at start-up. Such a seed is weaker than a hardware generator, and the sequence numbers and ports of the connections are then only as hard to predict as the seed.

## Limits

- With `Tcp(1)` and `TcpTimeWait(0)`, the active closer keeps the only slot in TIME-WAIT for 2 MSL, 60 seconds by default, and `ConnectTcp()` returns `busy` until then. With the default TIME-WAIT table of 4 entries, the slot of a connection that the application let go is free at once, and its four-tuple is kept in the table for 2 MSL.
- A SYN to a port with no listener gets a reset. A SYN to a listener's port is dropped in silence when the backlog or the table has no room, so the peer tries again.
- Every datagram carries DF, since the stack does not fragment (see [IPv4](Codecs.md#ipv4)). A path with an MTU below 576 bytes, or a router that sends no next-hop MTU, makes the segments too large for it, so the connection ends at the give-up time. The stack does not shorten its segments below 536 bytes.
- Without `TcpOutOfOrder()`, a segment that arrives out of order is dropped, and the peer sends it again. A lossy path slows the transfer for that reason. The retransmission timeout doubles with each loss, up to 60 seconds, and comes down only with a new round-trip sample (RFC 6298 section 5). Between two stacks that both drop such segments, on a path that loses several percent of the frames, a transfer can pause for a minute, and the default give-up time of 100 seconds can end it. Raise `TcpGiveUpMs()` for such a path. With `TcpOutOfOrder()` at both ends, the segments beyond RCV.NXT are kept in the receive ring, so the transfer waits less for them to come again. In the fault test of this module (four mixes of loss, reordering, duplicates and bit errors, eight seeds each, 300 KB each way), the longest of the 32 runs took 183 s without the option and 9 s with it at both ends. The option costs 772 bytes of text and 44 bytes of RAM per connection on Cortex-M4 (936 bytes of text on Cortex-M0+).
- The MSS option that we send is the smaller of the link's MTU less 40 and the receive ring. We send segments of at most the smallest of the MTU less 40, the transmit buffer less 54 and half the send ring: two full segments fit into the ring, so Nagle does not hold the second one until the first is acknowledged (RFC 9293 section 3.7.4). A ring of 2048 bytes gives segments of 1024 bytes. We also send at most the peer's MSS option. Without that option the peer's size is 536 bytes. An MSS option below 64 counts as 64: RFC 9293 section 3.7.1 gives no floor, and a smaller size would let a peer make us send one byte per segment. So a segment can be larger than an option of 1 to 63 bytes. A link or buffer that is too small for 64-byte segments makes `ConnectTcp()` refuse with `messageTooLong`, and a listener drops the SYN.
- No timer ends a connection whose peer still answers. A peer that holds its window at zero and answers the probes keeps the connection while the application holds the handle (RFC 9293 section 3.8.6.1), and so does a peer that sends a byte now and then. An application that must bound such a peer keeps its own time, as `HttpServer` does with its request and response limits, and ends the connection: `AbortTcp()` frees it at once, and after `CloseTcp()` it ends at the give-up time at the latest.
- The calls and `Poll()` are not thread-safe. One task runs them all (see [Runner](SocketPorts.md#runner)).

## Choosing Sizes

The size test (`.test/size/Size.cmake`) measures the programs of this table for a Cortex-M4 and a Cortex-M0+, with arm-none-eabi-g++ 15.2.1 (Arm GNU Toolchain 15.2.Rel1) at -Os, with -std=c++23, -fno-exceptions and -fno-rtti. Each number is in bytes, and it is the cost over the baseline program, which drives the same fake link with no interface. RAM is the data and bss of the program.

For a small client, a small server and four connections:

| Role | Options | Row of the size test | M4 text | M4 RAM | M0+ text | M0+ RAM |
|------|---------|----------------------|--------:|-------:|---------:|--------:|
| Small client, native calls | `Tcp(1)` | `ConfigInterfaceTcp` | 14696 | 9200 | 16480 | 9200 |
| Small client over a socket port | `Tcp(1)`, `SocketPort` | `ConfigSocketPort` | 17050 | 9304 | 18846 | 9304 |
| Small server over a socket listener port | `Tcp(1)`, `TcpListeners(1)`, `SocketListenerPort` with a pool of 1 | `ConfigSocketListenerPort` | 19880 | 9420 | 21952 | 9420 |
| Four connections, rings in the table | `Tcp(4)` | `ConfigInterfaceTcpFourStatic` | 14912 | 22364 | 16728 | 22364 |
| Four connections, rings from a heap | `Tcp(4)`, `TcpBuffersFromAllocator()` | `ConfigInterfaceTcpFourAllocator` | 16588 | 14644 | 18372 | 14644 |

The size test has no row with a listener and four connections. The two rows with four connections are the nearest measured numbers, and they have no listener.

The cost of each option is measured against `Tcp(1)`:

| Option | Row of the size test | M4 text | M4 RAM | M0+ text | M0+ RAM |
|--------|----------------------|--------:|-------:|---------:|--------:|
| `Tcp(1)` with its TIME-WAIT table of 4 entries | `ConfigInterfaceTcp` | 14696 | 9200 | 16480 | 9200 |
| `Tcp(1)` and `TcpTimeWait(0)` | `ConfigInterfaceTcpNoTimeWait` | 13400 | 9088 | 15076 | 9088 |
| `Tcp(1)` and `TcpOutOfOrder(4)` | `ConfigInterfaceTcpOutOfOrder` | 15468 | 9244 | 17416 | 9244 |
| `Tcp(1)` and `Statistics()` | `ConfigInterfaceTcpStatistics` | 15240 | 9304 | 17092 | 9304 |
| `Tcp(1)` and `TcpListeners(1)`, with a program that listens and accepts | `ConfigInterfaceTcpListener` | 15764 | 9252 | 17584 | 9252 |

The TIME-WAIT row is the table's cost: 1296 bytes of text and 112 bytes of RAM on a Cortex-M4. The out-of-order row is 772 bytes of text and 44 bytes of RAM for one connection, which is the program's only connection. The listener row also counts the program's accept, receive and send calls, so it is not the cost of the option alone.

To pick the options: a client that opens one connection at a time needs `Tcp(1)`. `TcpTimeWait(0)` saves 1296 bytes of text and 112 bytes of RAM on a Cortex-M4, and the price is that a slot in TIME-WAIT waits for 2 MSL after each close. A server needs `TcpListeners()`, and enough connections for its backlog and for the sessions that it serves at once. Out-of-order text pays on a lossy path, and it costs 44 bytes of RAM for each connection that has it. Each ring in the table is 2048 bytes of RAM for the default size. With `TcpBuffersFromAllocator()` the rings come from memory that the application sets aside, and the table keeps two pointers for each slot.

## TCP Statistics

With `Tcp()` and `Statistics()`, `GetTcpStatistics()` returns the 10 counters of `TcpStatistics`. Each counts a segment or an event once:

| Counter | Counts |
|---------|--------|
| `connectionsOpened` | Each `ConnectTcp()` that opens a connection, and each passive open of a listener |
| `connectionsFailed` | Each connection whose error goes from `ok` to a status, once, wherever it happens |
| `segmentsSent` | Each TCP segment that the module gives to IPv4 and that IPv4 takes, resets included: the answer to a segment with no connection, the RST of `AbortTcp()`, and the RST of a connection's output. A segment that waits for an ARP reply counts as sent |
| `segmentsReceived` | Each segment that decodes, with a good checksum |
| `segmentsRetransmitted` | Each segment of `segmentsSent` that the connection marks as a retransmission |
| `segmentsDroppedBadChecksum` | Each segment whose checksum does not verify |
| `resetsSent` | Each RST that the stack sends, whatever its cause: an answer to a segment with no connection, the RST of `AbortTcp()`, or the RST of a connection's output |
| `resetsReceived` | Each RST that decodes, whether or not it is accepted |
| `connectionsAccepted` | Each connection that `AcceptTcp()` hands out |
| `connectionsDropped` | Each SYN that finds no room: the backlog is full, or no slot is free, or the memory is refused |

Each reset that the module sends is counted in `segmentsSent` and in `resetsSent`.

## RFCs

The sections are the ones that the code cites in its comments.

| RFC | Sections | Used for |
|-----|----------|----------|
| RFC 9293 | 3.1, 3.3.1, 3.3.2, 3.4, 3.4.2, 3.5.2, 3.6, 3.6.1, 3.7.1, 3.7.4, 3.8.6.1, 3.8.6.2.1, 3.8.6.2.2, 3.8.6.3, 3.9.1, 3.10.1 to 3.10.5, 3.10.7 (with 3.10.7.1 to 3.10.7.4) | The segment, the variables, the states, the sequence numbers, the close and the reset, the MSS, Nagle, the windows and the delayed ACK, the calls, and the arrival of a segment, a SYN without a connection, and TIME-WAIT |
| RFC 4987 | 3.4 | The handshake timer of a half-open connection, the listener's handshake time-out |
| RFC 6191 | - | The reopening of a TIME-WAIT four-tuple by a SYN with a higher sequence number |
| RFC 5961 | 3, 4, 5, 7 | The checks against blind resets, SYNs and ACKs, and the challenge ACK limit |
| RFC 6298 | 2.1, 2.2, 2.4, 2.5, 3, 5.3, 5.5, 5.7 | The retransmission timeout, its minimum and maximum, and Karn's rule |
| RFC 5681 | 2, 3.1, 3.2, 4.1, 4.2 | The congestion window, the initial window, fast retransmit, the restart after idle, and the ACK of a filled gap |
| RFC 6582 | 3.2 | The NewReno fast recovery |
| RFC 6528 | 3 | The initial sequence number |
| RFC 6056 | 3.3.3 (algorithm 3) | The ephemeral port |
| RFC 6335 | 6 | The ephemeral range, 49152 to 65535 |
| RFC 1122 | 3.2.2, 4.2.2.13, 4.2.3.4, 4.2.3.5, 4.2.3.6, 4.2.3.9 | The ICMP rules, the reset of unread bytes, Nagle, the give-up time, keep-alive, and the soft errors |
| RFC 1191 | 5, 6.4 | A router with no next-hop MTU, and the lowering of the segment size |
| RFC 5927 | 4.1 | The check of the quoted sequence number of an ICMP error |
| RFC 2525 | 2.17 | The reset of a close with unread data |
| RFC 792 | (codes) | The Destination Unreachable codes |
