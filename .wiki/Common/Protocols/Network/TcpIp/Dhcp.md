# TCP/IP: DHCP

The DHCP client and the DHCP server of the stack, both over the UDP sockets of an interface. The codec of the messages is `DhcpMessage.h`, which both use. Both need an interface built with `Udp()`, and their hooks need the builder's `Dhcp()` and `DhcpServer()`.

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

The size of the client on `Udp(2)`, without `Statistics()`, is in the `ConfigInterfaceDhcp` row of `.test/size/`: 9904 bytes of text and 7272 of RAM on a Cortex-M4, and 10672 of text on a Cortex-M0+.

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

The size of the server on `Udp(1)`, with `DhcpServer()` and without `Statistics()`, is in the `ConfigInterfaceDhcpServer` row of `.test/size/`: 9596 bytes of text and 6148 of RAM on a Cortex-M4, and 10732 of text on a Cortex-M0+.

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
