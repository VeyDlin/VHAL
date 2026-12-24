# TCP/IP: DNS client

`DnsClient` resolves a host name to an IPv4 address over the UDP sockets of an interface (RFC 1035). It is in `DnsClient.h`, and its codec, the names and the messages, is in `DnsMessage.h`. The client is `TcpIp::DnsClient<InterfaceType, CacheEntries = 0, MaxCachedNameLength = 64, StatisticsEnabled = false>`. It needs an interface built with `Udp()`; without it the build fails with "TcpIp: DnsClient needs an interface built with Udp()". It uses only the public UDP calls, `OpenUdp`, `SendTo`, `ReceiveFrom` and `CloseUdp`, so it does not depend on the interface's internals. The [socket port](SocketPorts.md) takes a `DnsClient` as its resolver.

## API

- `DnsClient(InterfaceType& stack, uint32 (*randomFunction)())` takes the random function that gives the query id and the source port.
- `SetServers(Ipv4Address primary, std::optional<Ipv4Address> secondary)` sets the servers. A resolution that runs keeps them, and a change applies from its next transmission.
- `Start(hostname)` begins one resolution. It returns `ok` when the resolution has begun or has finished at once (an IPv4 literal, or a cached name), `busy` while one runs, `notReady` when no primary server is set, and the status that refused the query otherwise.
- `Poll()` takes the waiting responses and runs the timers. It does not poll the interface: the caller polls the interface and the client from one task, as for `DatagramPort`.
- `GetState()` gives `DnsState::idle`, `resolving` or `finished`. `GetResult()` gives `Result<Ipv4Address>` once the state is `finished`, and `notReady` before.
- `Resolve(hostname, timeoutMs)` is the blocking form. It loops over `interface.Poll()` and `Poll()` on the interface's clock, and it does not sleep. At the timeout it drops the resolution and returns `timeout`.
- `Cancel()` ends the resolution that runs, without a result: its socket is closed, the state is `idle` again, and a new `Start()` is accepted. The counters do not change. With no resolution running it does nothing. A caller that stops polling a resolution must cancel it, since nothing else moves it on. `SocketPort` cancels its own resolution when its deadline passes.
- `GetStatistics()` gives the counters of `DnsStatistics` when `StatisticsEnabled` is set.

One resolution runs at a time. A second `Start()` while one runs returns `busy`.

## Each Query

Each resolution opens one socket on a random source port from 49152 to 65535 (RFC 6056 section 3; the ephemeral range of RFC 6335 section 6). It sends its query with a random 16-bit id (RFC 5452 section 4.1), with RD set, and the question is an A record in class IN. If the port is taken, the client tries another random port, up to four times. The socket is closed when the resolution ends.

A retransmission repeats the same query, with the same id and port. The sends are at 0 s, 1 s, 3 s and 7 s, and the waits after them are 1 s, 2 s, 4 s and 4 s. The sends alternate between the primary and the secondary, the primary first, when a secondary is set. When the last wait ends, at 11 s, the resolution ends with `timeout`.

## Acceptance

A response is used only when all of these hold (RFC 5452 section 3). The first rule that a datagram breaks is the one that counts it:

- it comes from port 53 of a server that this resolution has sent its query to (RFC 5452 section 3: the response comes from the address the query went to);
- its id is the query's id (RFC 5452 section 4.1);
- QR is 1 (RFC 1035 4.1.1);
- its question is the query's question: the name compared without case (RFC 1035 2.3.3), with the type A and the class IN (RFC 5452 section 3).

A response that passes these and then cannot be read (a record that runs past the message, an A record whose RDLENGTH is not 4, or a datagram larger than the 512-byte buffer of RFC 1035 2.3.4) is ignored and counted as malformed. The counters are `responsesIgnoredWrongSource`, `responsesIgnoredWrongId`, `responsesIgnoredNotResponse`, `responsesIgnoredQuestion` and `responsesIgnoredMalformed`. A datagram to another port of ours never reaches the client, and the interface answers it with Port Unreachable.

## Answers and Statuses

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

## Compression Defences

Names are read with the pointers of RFC 1035 4.1.4, and a message built to abuse them is refused, not followed:

- a pointer must point before its own position, so a forward pointer, and a pointer to itself, are refused;
- a name has at most 16 pointers, which stops a loop that goes backward through labels and pointers;
- the expanded name is at most 255 bytes on the wire;
- a pointer outside the message, a label that runs past the message, and the reserved label types 0x40 and 0x80 are refused.

A name that the caller gives is checked too (RFC 1035 2.3.1 and 2.3.4): a label is 1 to 63 bytes, the name is at most 255 bytes on the wire, and only letters, digits and hyphens are allowed. A trailing dot is accepted.

## Cache

With `CacheEntries` above 0, the client keeps each positive answer for its time to live, the least of the records in the chain, capped at one hour. A time to live of 0, or one with the top bit set (RFC 2181 section 8), is not kept. The full name is kept, not a hash, and a name longer than `MaxCachedNameLength` bytes on the wire is not kept. A hit inside the time to live sends no query, and it matches the name without its case. When the cache is full, the entry that expires first is replaced. With `CacheEntries` 0 the cache type is empty and costs no storage.

The cost of the client over the baseline of the size table, on an interface with `Udp(2)` at -Os, is 7490 bytes of text and 7360 of RAM on a Cortex-M4, and 8234 and 7360 on a Cortex-M0+, without the cache. A four-entry cache adds 304 bytes of text and 320 of RAM on the M4, and 384 and 320 on the M0+.

## Not Done in This Stage

- There is no TCP fallback. A truncated response with no A record ends with `messageTooLong`.
- A CNAME target is not queried again. The chain must be inside one response.
- There is no AAAA query, and no EDNS. The query is 512 bytes at most.
- There is one resolution at a time, and no retry of a resolution that failed.

## Example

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
