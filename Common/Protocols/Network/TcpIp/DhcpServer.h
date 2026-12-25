#pragma once
// The DHCP server of RFC 2131 section 4.3, for the clients on the interface's link. It leases addresses from a pool of Leases consecutive addresses
// that starts at firstAddress, and it runs on the UDP socket of port 67, which the interface marks for it (the DhcpServer() builder option, with
// MarkDhcpServer, and which lets the socket take a datagram from 0.0.0.0 to the limited broadcast). Start() opens the socket, Stop() closes it, and
// Poll() serves the waiting messages. Poll() is called after the interface's own Poll(). It never blocks and never sleeps.
//
// One slot holds one address of the pool, so a slot is an address. A slot is keyed by its client: by the client identifier (option 61) when that is
// 2 to 24 bytes, and otherwise by the hardware address (RFC 2131 section 4.2). A client identifier never equals a hardware address, even when the
// bytes match. A slot holds one of: an offer (30 seconds), a lease, or a declined address (600 seconds). A free slot has no hold. A binding stays with
// its slot after its hold ends, so a client that comes back gets the same address (RFC 2131 section 4.3.1). A declined slot is unbound, so its client
// gets another address at once. The bindings are kept in RAM only: after a restart the server knows no client, so it is silent for a client that
// asks for its old address (RFC 2131 section 4.3.2), unless the server is authoritative (DhcpServerSettings::authoritative), which then answers with
// ACK or NAK. That answer departs from the MUST of section 4.3.2 on purpose: it is chosen for a link where this server is the only server.
//
// The replies follow RFC 2131 section 4.1 for their destination, Table 3 of section 4.3 for their options, and RFC 6842 section 3 for the client
// identifier, which is sent back unaltered. A reply is padded to 300 octets, the BOOTP minimum (RFC 1542 section 2.1); the padding is a practical
// choice made for clients and relays, not a rule of the server. A message with a relay address (giaddr) is ignored, since this server serves its
// own link only. A message whose hardware type is not Ethernet or whose hardware length is not 6 is ignored. A message is served only when it passes
// the checks of who sent it (MayBeServed): its source address is 0.0.0.0 or on the interface's subnet, its hardware address is unicast, and its
// ciaddr is the one its type allows. A message that fails a check is not answered, changes nothing, and is counted as ignored. A reply to a client
// with ciaddr goes to the client's hardware address, sent with no ARP request. The server does not use option
// overload (RFC 2132 section 9.3), and it does not probe an address before it offers it (RFC 2131 section 3.1, step 2: the stack has no ICMP echo
// client).
//
// The times are the interface's clock, read as differences, as in DhcpClient, so a lease runs across the wrap of the clock. The clock wraps every
// 49.7 days, so Poll() must run at least once in each such span, or time is lost. The lease handler is called from Poll() when a lease is
// acknowledged (active) and when it ends (not active): by a RELEASE, a DECLINE, its expiry, or a change of the pool. Start() calls it too, with an
// inactive event for each lease in force, when it is given a pool with another first address. Offers call no handler.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace TcpIp {


// The settings of the server: the pool, the lease time, the options that are sent when they are set, and whether the server answers a request that
// names an address it has no binding for.
struct DhcpServerSettings {
	// The number of DNS servers that option 6 can carry.
	static constexpr std::size_t dnsServerCount = 2U;

	// The first address of the pool. The pool is this address and the Leases - 1 addresses after it, all of them host addresses of the interface's
	// subnet other than the interface's own address.
	Ipv4Address firstAddress{};

	// The lease time in seconds, at least 60 (Start refuses less with invalidParameter). 0xFFFFFFFF is an infinite lease.
	uint32 leaseSeconds = 3600U;

	// The router of option 3. Zero: the option is not sent.
	Ipv4Address router{};

	// The DNS servers of option 6, in order. A zero entry is not sent, and when no entry is left the option is not sent.
	std::array<Ipv4Address, dnsServerCount> dnsServers{};

	// True: a REQUEST that names an address for a client with no binding is answered, with ACK when the address is free and with NAK when it is
	// taken. This departs from RFC 2131 section 4.3.2, which says a server with no record of the client MUST remain silent; it is meant for a link
	// where this server is the only server, so that a PC gets its old address back after a restart of the device. False (the RFC rule): such a
	// request gets no answer, so that another server on the wire can answer it.
	bool authoritative = false;
};


// The counters of the server, kept when the interface has Statistics(). Each message is counted once, under the reason it was handled for.
struct DhcpServerStatistics {
	uint32 discoversReceived = 0U;
	uint32 offersSent = 0U;
	uint32 requestsReceived = 0U;
	uint32 acknowledgementsSent = 0U;
	uint32 negativeAcknowledgementsSent = 0U;
	uint32 declinesReceived = 0U;
	uint32 releasesReceived = 0U;
	uint32 informsReceived = 0U;
	uint32 discoversWithoutAddress = 0U;
	uint32 requestsWithoutAnswer = 0U;
	uint32 messagesMalformed = 0U;
	uint32 messagesIgnored = 0U;
};


// The empty counters of an interface without Statistics().
struct NoDhcpServerStatistics {
};


template <typename InterfaceType, std::size_t Leases>
class DhcpServer {
	static_assert(InterfaceType::udpEnabled, "TcpIp: DhcpServer needs an interface built with Udp()");
	static_assert(InterfaceType::dhcpServerEnabled, "TcpIp: DhcpServer needs an interface built with DhcpServer(): its socket is marked by the interface");
	static_assert(Leases >= 1U && Leases <= 254U, "TcpIp: DhcpServer takes 1 to 254 leases");

private:
	using DhcpServerStatisticsType = std::conditional_t<InterfaceType::statisticsEnabled, DhcpServerStatistics, NoDhcpServerStatistics>;


	// The key of a binding: the client identifier, when it is 2 to 24 bytes, or else the hardware address. The hardware address is kept in both cases,
	// since the lease events name it.
	struct ClientKey {
		bool byIdentifier = false;
		uint8 identifierLength = 0U;
		std::array<uint8, 24U> identifier{};
		MacAddress hardwareAddress;
	};


	// What holds a slot: an offer, a lease, or a declined address. A free slot has none.
	enum class Hold : uint8 {
		none,
		offer,
		lease,
		decline
	};


	struct Slot {
		ClientKey client;
		// True while the slot is bound to client. A declined slot is unbound.
		bool bound = false;
		Hold hold = Hold::none;
		bool used = false;
		bool infinite = false;
		uint64 endMs = 0U;
	};


	// What a reply carries: its message type, yiaddr, ciaddr, and the lease options when leased is set (OFFER and ACK of a lease).
	struct Reply {
		uint8 messageType = 0U;
		Ipv4Address yourAddress;
		Ipv4Address clientAddress;
		bool leased = false;
		uint32 leaseSeconds = 0U;
	};


	static constexpr uint16 serverPort = 67U;
	static constexpr uint16 clientPort = 68U;
	static constexpr uint32 infiniteLeaseSeconds = 0xFFFFFFFFU;
	static constexpr uint32 minimumLeaseSeconds = 60U;
	static constexpr uint64 secondMs = 1000U;
	static constexpr uint64 offerHoldMs = 30000U;
	static constexpr uint64 declineHoldMs = 600000U;
	static constexpr std::size_t minimumIdentifierSize = 2U;
	static constexpr std::size_t maximumIdentifierSize = 24U;
	static constexpr std::size_t minimumMessageSize = 300U;
	static constexpr std::size_t bufferSize = 576U;
	static constexpr std::size_t noSlot = Leases;

	InterfaceType& networkInterface;
	DhcpServerSettings settings{};
	Callback::Function<void(Ipv4Address, const MacAddress&, bool)> leaseHandler;
	bool running = false;
	bool poolCurrent = false;
	Ipv4Address checkedAddress;
	Ipv4Address checkedNetmask;
	UdpSocket socket{};
	uint32 poolFirstWord = 0U;
	uint64 nowMs = 0U;
	uint32 lastIntervalMs = 0U;
	std::array<Slot, Leases> slots{};
	std::array<uint8, bufferSize> receiveBuffer{};
	std::array<uint8, bufferSize> sendBuffer{};
	[[no_unique_address]] DhcpServerStatisticsType statistics{};


public:
	// The server of networkInterface. Nothing is opened until Start().
	explicit DhcpServer(InterfaceType& given) : networkInterface(given) {
	}


	// Opens the server's socket on port 67 with broadcast allowed, and starts serving with the pool of given. The pool is checked first (RFC 1122
	// section 3.2.1.3): invalidParameter for an address of the pool that is not a host address of the subnet, or is the interface's own address, and for a
	// lease below 60 seconds. notReady when the interface has no address, busy when the server runs, and addressAlreadyInUse when another socket holds
	// port 67. Bindings are kept across a Stop() and a Start() with the same first address. A different first address drops them.
	ResultStatus Start(const DhcpServerSettings& given) {
		if (running) {
			return ResultStatus::busy;
		}

		if (!networkInterface.HasAddress()) {
			return ResultStatus::notReady;
		}

		ResultStatus checked = CheckSettings(given);
		if (checked != ResultStatus::ok) {
			return checked;
		}

		Result<UdpSocket> opened = networkInterface.OpenUdp(serverPort, true);
		if (opened.IsErr()) {
			return opened.Error();
		}

		ResultStatus marked = networkInterface.MarkDhcpServer(opened.Value());
		if (marked != ResultStatus::ok) {
			static_cast<void>(networkInterface.CloseUdp(opened.Value()));
			return marked;
		}

		socket = opened.Value();
		uint32 firstWord = ToWord(given.firstAddress);
		if (firstWord != poolFirstWord) {
			ForgetBindings();
			poolFirstWord = firstWord;
		}

		settings = given;
		running = true;
		checkedAddress = networkInterface.GetAddress();
		checkedNetmask = networkInterface.GetNetmask();
		poolCurrent = true;
		Advance();
		return ResultStatus::ok;
	}


	// Takes the waiting messages, then runs the timers: a lease whose time has come ends, and its handler is called. A change of the interface's
	// address re-checks the pool first. Does nothing when the server does not run. Never blocks.
	void Poll() {
		if (!running) {
			return;
		}

		Advance();
		ExpireHolds();
		CheckPoolCurrent();
		ReceiveMessages();
	}


	// Closes the socket. The bindings stay, so a Start() with the same pool serves the same clients the same addresses.
	void Stop() {
		if (!running) {
			return;
		}

		static_cast<void>(networkInterface.CloseUdp(socket));
		socket = UdpSocket{};
		running = false;
	}


	// The number of leases in force, as of the last Poll(). An infinite lease counts.
	std::size_t ActiveLeases() const {
		std::size_t count = 0U;
		for (const Slot& slot : slots) {
			if (slot.hold == Hold::lease) {
				count++;
			}
		}

		return count;
	}


	// The handler of the lease events: the address, the client's hardware address, and whether the lease is active. It is called when a lease is
	// acknowledged or renewed (active), and when it ends (not active). It runs inside Poll(), or inside a Start() that changes the pool. It may read
	// the server and call Stop(), and it must not call Start().
	void SetLeaseHandler(Callback::Function<void(Ipv4Address, const MacAddress&, bool)> handler) {
		leaseHandler = handler;
	}


	// The counters. The function exists only with Statistics() in the interface.
	DhcpServerStatistics GetStatistics() const requires (InterfaceType::statisticsEnabled) {
		return statistics;
	}


private:
	// The server's clock, in milliseconds, that never wraps: the interface's clock is read at each call, and its differences are added.
	void Advance() {
		uint32 current = networkInterface.Now();
		nowMs = nowMs + static_cast<uint32>(current - lastIntervalMs);
		lastIntervalMs = current;
	}


	// Checks the settings for a start: the lease, and each address of the pool. The pool is checked against the interface's current subnet.
	ResultStatus CheckSettings(const DhcpServerSettings& given) const {
		if (given.leaseSeconds < minimumLeaseSeconds) {
			return ResultStatus::invalidParameter;
		}

		uint32 firstWord = ToWord(given.firstAddress);
		for (std::size_t index = 0U; index < Leases; index++) {
			if (!IsHostAddressOfSubnet(FromWord(firstWord + static_cast<uint32>(index)))) {
				return ResultStatus::invalidParameter;
			}
		}

		return ResultStatus::ok;
	}


	// True for a host address of the interface's subnet: on the subnet, neither its network address nor its broadcast address, and not the
	// interface's own address (RFC 1122 section 3.2.1.3).
	bool IsHostAddressOfSubnet(Ipv4Address candidate) const {
		uint32 mask = ToWord(networkInterface.GetNetmask());
		uint32 hostBits = ~mask;
		uint32 word = ToWord(candidate);
		if ((word & mask) != (ToWord(networkInterface.GetAddress()) & mask)) {
			return false;
		}

		if ((word & hostBits) == 0U || (word & hostBits) == hostBits) {
			return false;
		}

		return candidate != networkInterface.GetAddress();
	}


	// True when the address is on the interface's subnet (its network part is the interface's).
	bool IsOnSubnet(Ipv4Address address) const {
		uint32 mask = ToWord(networkInterface.GetNetmask());
		return (ToWord(address) & mask) == (ToWord(networkInterface.GetAddress()) & mask);
	}


	// The address of a slot: the pool's first address plus the slot's index.
	Ipv4Address AddressOf(std::size_t index) const {
		return FromWord(poolFirstWord + static_cast<uint32>(index));
	}


	// The slot of an address, or noSlot when the address is not in the pool.
	std::size_t IndexOf(Ipv4Address address) const {
		uint32 offset = ToWord(address) - poolFirstWord;
		if (offset < Leases) {
			return static_cast<std::size_t>(offset);
		}

		return noSlot;
	}


	// Re-checks the pool when the interface's address or netmask differs from the ones checked last. A pool that is no longer valid ends its leases,
	// with inactive events, and nothing is served until it is valid again (RFC 1122 section 3.2.1.3).
	void CheckPoolCurrent() {
		Ipv4Address address = networkInterface.GetAddress();
		Ipv4Address netmask = networkInterface.GetNetmask();
		if (address == checkedAddress && netmask == checkedNetmask) {
			return;
		}

		checkedAddress = address;
		checkedNetmask = netmask;
		poolCurrent = networkInterface.HasAddress() && CheckSettings(settings) == ResultStatus::ok;
		if (!poolCurrent) {
			ForgetBindings();
		}
	}


	// Ends the holds that have run out: a lease whose end has come, and an offer or a declined address whose hold has ended. A lease that ends gives
	// an inactive event. An infinite lease does not end.
	void ExpireHolds() {
		for (std::size_t index = 0U; index < Leases; index++) {
			const Slot& slot = slots[index];
			bool timed = slot.hold != Hold::none && !slot.infinite;
			if (timed && nowMs >= slot.endMs) {
				Vacate(index);
			}
		}
	}


	// Frees a slot's hold. The slot keeps its binding, and its end time, which orders the free slots. A lease that is freed gives an inactive event.
	void Vacate(std::size_t index) {
		Slot& slot = slots[index];
		bool wasLeased = slot.hold == Hold::lease;
		slot.hold = Hold::none;
		slot.infinite = false;
		if (wasLeased) {
			Emit(index, false);
		}
	}


	// Sets a slot's hold, until the time given. The caller frees a lease first, when the hold replaces one.
	void SetHold(std::size_t index, Hold hold, uint64 untilMs, bool infinite) {
		Slot& slot = slots[index];
		slot.hold = hold;
		slot.endMs = untilMs;
		slot.infinite = infinite;
		slot.used = true;
	}


	// Drops every binding and holds, after the pool has changed. The leases that were in force end with an inactive event first.
	void ForgetBindings() {
		for (std::size_t index = 0U; index < Leases; index++) {
			Vacate(index);
			slots[index] = Slot{};
		}
	}


	void Emit(std::size_t index, bool active) {
		if (leaseHandler) {
			leaseHandler(AddressOf(index), slots[index].client.hardwareAddress, active);
		}
	}


	// The end of a lease that starts now, in milliseconds.
	uint64 LeaseEndMs() const {
		return nowMs + static_cast<uint64>(settings.leaseSeconds) * secondMs;
	}


	void ReceiveMessages() {
		for (;;) {
			Result<UdpDatagram> received = networkInterface.ReceiveFrom(socket, receiveBuffer);
			if (received.IsErr()) {
				return;
			}

			const UdpDatagram& datagram = received.Value();
			HandleMessage(datagram, std::span<const uint8>(receiveBuffer.data(), datagram.size));
		}
	}


	// A message is used when it is a BOOTREQUEST on Ethernet with a hardware length of 6, with no relay address and option 53. A truncated or malformed
	// one is counted as malformed; the rest that are not used are counted as ignored (RFC 2131 section 4.3). While the pool is not valid, nothing is
	// used.
	void HandleMessage(const UdpDatagram& datagram, std::span<const uint8> bytes) {
		if (!poolCurrent) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		if (datagram.truncated) {
			CountStatistic(&DhcpServerStatistics::messagesMalformed);
			return;
		}

		Result<DhcpMessage> decoded = DhcpMessage::Decode(bytes);
		if (decoded.IsErr()) {
			CountStatistic(&DhcpServerStatistics::messagesMalformed);
			return;
		}

		const DhcpMessage& request = decoded.Value();
		bool ethernet = bytes[1] == DhcpMessage::hardwareTypeEthernet && bytes[2] == DhcpMessage::ethernetHardwareLength;
		if (!ethernet || request.operation != DhcpMessage::operationRequest || !request.gatewayAddress.IsZero()) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		std::span<const uint8> typeValue;
		if (!request.options.Find(DhcpOptionCode::messageType, typeValue) || typeValue.size() != 1U) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		uint8 type = typeValue[0];
		if (type == DhcpMessageType::request && HasMalformedServerIdentifier(request)) {
			CountStatistic(&DhcpServerStatistics::messagesMalformed);
			return;
		}

		DispatchMessage(datagram, request, type);
	}


	// Counts the message under its type, then serves it when MayBeServed allows it. A message that is not served is also counted as ignored. A type
	// that the server does not handle is counted as ignored.
	void DispatchMessage(const UdpDatagram& datagram, const DhcpMessage& request, uint8 type) {
		CountReceived(type);
		if (!MayBeServed(datagram, request, type)) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		if (type == DhcpMessageType::discover) {
			HandleDiscover(request);
		} else if (type == DhcpMessageType::request) {
			HandleRequest(request);
		} else if (type == DhcpMessageType::decline) {
			HandleDecline(request);
		} else if (type == DhcpMessageType::release) {
			HandleRelease(request);
		} else if (type == DhcpMessageType::inform) {
			HandleInform(request);
		} else {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
		}
	}


	// The counter of a message's type. A type that the server does not handle has none.
	void CountReceived(uint8 type) {
		if (type == DhcpMessageType::discover) {
			CountStatistic(&DhcpServerStatistics::discoversReceived);
		} else if (type == DhcpMessageType::request) {
			CountStatistic(&DhcpServerStatistics::requestsReceived);
		} else if (type == DhcpMessageType::decline) {
			CountStatistic(&DhcpServerStatistics::declinesReceived);
		} else if (type == DhcpMessageType::release) {
			CountStatistic(&DhcpServerStatistics::releasesReceived);
		} else if (type == DhcpMessageType::inform) {
			CountStatistic(&DhcpServerStatistics::informsReceived);
		}
	}


	// The one check of who sent a message and what its addresses say. The source of the datagram is 0.0.0.0 or on the subnet, and the hardware address
	// is a unicast address. ciaddr is zero in a DISCOVER, in a DECLINE, and in a REQUEST that has a server identifier (SELECTING) or option 50
	// (INIT-REBOOT) (RFC 2131 section 4.3.2 and Table 5). In a REQUEST that carries ciaddr (RENEWING, REBINDING) the source is 0.0.0.0 or ciaddr. In a
	// RELEASE the source is ciaddr (RFC 2131 section 4.3.4). In an INFORM the source is 0.0.0.0 or ciaddr, and ciaddr is a host address of the subnet
	// (RFC 2131 section 4.3.5). A message that fails a check is not served.
	bool MayBeServed(const UdpDatagram& datagram, const DhcpMessage& request, uint8 type) const {
		Ipv4Address source = datagram.from.address;
		Ipv4Address clientAddress = request.clientAddress;
		if (!source.IsZero() && !IsOnSubnet(source)) {
			return false;
		}

		if (!IsUnicastHardwareAddress(request.clientHardwareAddress)) {
			return false;
		}

		bool sourceIsClient = source.IsZero() || source == clientAddress;
		if (type == DhcpMessageType::discover || type == DhcpMessageType::decline) {
			return clientAddress.IsZero();
		}

		if (type == DhcpMessageType::request) {
			if (HasOption(request, DhcpOptionCode::serverIdentifier) || HasOption(request, DhcpOptionCode::requestedAddress)) {
				return clientAddress.IsZero();
			}

			return clientAddress.IsZero() || sourceIsClient;
		}

		if (type == DhcpMessageType::release) {
			return source == clientAddress;
		}

		if (type == DhcpMessageType::inform) {
			return IsHostAddressOfSubnet(clientAddress) && sourceIsClient;
		}

		return true;
	}


	// True for the hardware address of one station: not zero, and without the group bit, the lowest bit of the first octet. The broadcast address has it.
	static bool IsUnicastHardwareAddress(const MacAddress& address) {
		return !address.IsZero() && (address.bytes[0] & 0x01U) == 0U;
	}


	// True when the message has the option code, whatever its value.
	static bool HasOption(const DhcpMessage& message, uint8 code) {
		std::span<const uint8> value;
		return message.options.Find(code, value);
	}


	// True when option 54 is present and is not four bytes. Such a REQUEST is malformed, whatever its other options.
	static bool HasMalformedServerIdentifier(const DhcpMessage& request) {
		std::span<const uint8> identifierBytes;
		return request.options.Find(DhcpOptionCode::serverIdentifier, identifierBytes) && identifierBytes.size() != Ipv4Address::size;
	}


	// DISCOVER (RFC 2131 section 4.3.1): the address is chosen, and an OFFER holds it for 30 seconds. With no address to offer, there is no answer.
	void HandleDiscover(const DhcpMessage& request) {
		ClientKey key = KeyOf(request);
		Ipv4Address requested;
		bool hasRequested = ReadAddressOption(request, DhcpOptionCode::requestedAddress, requested);
		std::size_t index = ChooseSlot(key, requested, hasRequested);
		if (index == noSlot) {
			CountStatistic(&DhcpServerStatistics::discoversWithoutAddress);
			return;
		}

		Bind(index, key);
		if (slots[index].hold != Hold::lease) {
			SetHold(index, Hold::offer, nowMs + offerHoldMs, false);
		}

		SendReply(request, LeasedReply(DhcpMessageType::offer, index, Ipv4Address()));
		CountStatistic(&DhcpServerStatistics::offersSent);
	}


	// The choice of an address (RFC 2131 section 4.3.1): the client's own binding, unless it is declined; else the requested address when it is free;
	// else an address never used; else the free address whose hold ended first. noSlot when no address is free.
	std::size_t ChooseSlot(const ClientKey& key, Ipv4Address requested, bool hasRequested) const {
		std::size_t own = FindClientSlot(key);
		if (own != noSlot) {
			return own;
		}

		if (hasRequested) {
			std::size_t wanted = IndexOf(requested);
			if (wanted != noSlot && slots[wanted].hold == Hold::none) {
				return wanted;
			}
		}

		std::size_t never = FindNeverUsed();
		if (never != noSlot) {
			return never;
		}

		return FindEndedFirst();
	}


	// The first slot that was never used, or noSlot.
	std::size_t FindNeverUsed() const {
		for (std::size_t index = 0U; index < Leases; index++) {
			if (!slots[index].used) {
				return index;
			}
		}

		return noSlot;
	}


	// The free slot whose hold ended first, or noSlot when no slot is free.
	std::size_t FindEndedFirst() const {
		std::size_t best = noSlot;
		for (std::size_t index = 0U; index < Leases; index++) {
			if (slots[index].hold != Hold::none) {
				continue;
			}

			if (best == noSlot || slots[index].endMs < slots[best].endMs) {
				best = index;
			}
		}

		return best;
	}


	// The slot bound to the client, or noSlot. A declined slot is unbound, so it is never found.
	std::size_t FindClientSlot(const ClientKey& key) const {
		for (std::size_t index = 0U; index < Leases; index++) {
			if (slots[index].bound && SameClient(slots[index].client, key)) {
				return index;
			}
		}

		return noSlot;
	}


	// True when the slot is bound to the client, whatever holds the slot now. A declined slot is unbound.
	bool IsBoundTo(std::size_t index, const ClientKey& key) const {
		return slots[index].bound && SameClient(slots[index].client, key);
	}


	// True when the slot is bound to the client and holds an offer or a lease for it.
	bool IsHeldBy(std::size_t index, const ClientKey& key) const {
		const Slot& slot = slots[index];
		bool held = slot.hold == Hold::offer || slot.hold == Hold::lease;
		return held && IsBoundTo(index, key);
	}


	// Binds the slot to the client. The binding stays until the client declines the address.
	void Bind(std::size_t index, const ClientKey& key) {
		slots[index].client = key;
		slots[index].bound = true;
	}


	// REQUEST (RFC 2131 section 4.3.2). With a server identifier, the client is in SELECTING and answers an offer. Without one, the request names an
	// address (option 50, INIT-REBOOT) or the client's ciaddr (RENEWING, REBINDING), and is a request to verify the binding.
	void HandleRequest(const DhcpMessage& request) {
		std::span<const uint8> identifierBytes;
		if (request.options.Find(DhcpOptionCode::serverIdentifier, identifierBytes)) {
			HandleSelecting(request, AddressCodec::GetIpv4Address(identifierBytes, 0U));
			return;
		}

		Ipv4Address claimed = request.clientAddress;
		Ipv4Address requested;
		if (ReadAddressOption(request, DhcpOptionCode::requestedAddress, requested)) {
			claimed = requested;
		}

		if (claimed.IsZero()) {
			CountStatistic(&DhcpServerStatistics::requestsWithoutAnswer);
			return;
		}

		HandleVerification(request, claimed);
	}


	// The REQUEST of SELECTING. For another server's identifier, the offer made by this server is freed and nothing is sent. For this server's, the
	// address that option 50 names is acknowledged when its slot is bound to the client, whether the slot is offered, leased or free again: a repeated
	// REQUEST gets the same ACK, and so does a REQUEST that comes after the offer has ended, while nobody else has taken the slot. A slot that another
	// client has taken, or that was declined, is not bound to this client, and the request is refused with a NAK.
	void HandleSelecting(const DhcpMessage& request, Ipv4Address server) {
		if (server != networkInterface.GetAddress()) {
			std::size_t offered = FindClientSlot(KeyOf(request));
			if (offered != noSlot && slots[offered].hold == Hold::offer) {
				Vacate(offered);
			}

			CountStatistic(&DhcpServerStatistics::requestsWithoutAnswer);
			return;
		}

		Ipv4Address requested;
		if (ReadAddressOption(request, DhcpOptionCode::requestedAddress, requested)) {
			std::size_t index = IndexOf(requested);
			if (index != noSlot && IsBoundTo(index, KeyOf(request))) {
				Acknowledge(request, index);
				return;
			}
		}

		Refuse(request);
	}


	// The REQUEST of INIT-REBOOT, RENEWING or REBINDING: the address the client claims must be on this subnet, or it is refused. A client with a
	// binding is acknowledged when the binding has that address, and refused when it does not. A client with no binding is answered only when the
	// server is authoritative (RFC 2131 section 4.3.2).
	void HandleVerification(const DhcpMessage& request, Ipv4Address claimed) {
		if (!IsOnSubnet(claimed)) {
			Refuse(request);
			return;
		}

		std::size_t known = FindClientSlot(KeyOf(request));
		if (known != noSlot) {
			if (AddressOf(known) == claimed) {
				Acknowledge(request, known);
			} else {
				Refuse(request);
			}

			return;
		}

		if (!settings.authoritative) {
			CountStatistic(&DhcpServerStatistics::requestsWithoutAnswer);
			return;
		}

		std::size_t index = IndexOf(claimed);
		if (index != noSlot && slots[index].hold == Hold::none) {
			Acknowledge(request, index);
			return;
		}

		Refuse(request);
	}


	// DECLINE (RFC 2131 section 4.3.3), with this server's identifier, from the client that holds the declined address as an offer or a lease. The
	// address is held for 600 seconds, a lease on it ends, and the slot forgets its client. Any other DECLINE is ignored.
	void HandleDecline(const DhcpMessage& request) {
		Ipv4Address declined;
		if (!IsOurIdentifier(request) || !ReadAddressOption(request, DhcpOptionCode::requestedAddress, declined)) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		std::size_t index = IndexOf(declined);
		if (index == noSlot || !IsHeldBy(index, KeyOf(request))) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		Vacate(index);
		slots[index].bound = false;
		slots[index].client = ClientKey{};
		SetHold(index, Hold::decline, nowMs + declineHoldMs, false);
	}


	// RELEASE (RFC 2131 section 4.3.4), with this server's identifier and the bound address in ciaddr: the lease ends, and the binding stays.
	void HandleRelease(const DhcpMessage& request) {
		if (!IsOurIdentifier(request)) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		std::size_t index = FindClientSlot(KeyOf(request));
		if (index == noSlot || slots[index].hold != Hold::lease || AddressOf(index) != request.clientAddress) {
			CountStatistic(&DhcpServerStatistics::messagesIgnored);
			return;
		}

		slots[index].endMs = nowMs;
		Vacate(index);
	}


	// INFORM (RFC 2131 section 4.3.5): an ACK to ciaddr with the parameters and no lease. MayBeServed has checked that ciaddr is a host address of the
	// subnet.
	void HandleInform(const DhcpMessage& request) {
		Reply reply;
		reply.messageType = DhcpMessageType::acknowledge;
		reply.clientAddress = request.clientAddress;
		SendReply(request, reply);
		CountStatistic(&DhcpServerStatistics::acknowledgementsSent);
	}


	// Acknowledges the slot's address with a lease, and binds the slot to the client (RFC 2131 section 4.3.2). The ACK is sent first: when the send
	// fails, the slot keeps its hold and its binding as they were, so the client's next REQUEST is acknowledged again. A lease that is renewed gives an
	// active event.
	void Acknowledge(const DhcpMessage& request, std::size_t index) {
		ResultStatus sent = SendReply(request, LeasedReply(DhcpMessageType::acknowledge, index, request.clientAddress));
		if (sent != ResultStatus::ok) {
			return;
		}

		Bind(index, KeyOf(request));
		SetHold(index, Hold::lease, LeaseEndMs(), settings.leaseSeconds == infiniteLeaseSeconds);
		CountStatistic(&DhcpServerStatistics::acknowledgementsSent);
		Emit(index, true);
	}


	// The NAK of a request that the server refuses (RFC 2131 section 4.3.2): broadcast, with the server identifier and the client identifier.
	void Refuse(const DhcpMessage& request) {
		Reply reply;
		reply.messageType = DhcpMessageType::negativeAcknowledge;
		SendReply(request, reply);
		CountStatistic(&DhcpServerStatistics::negativeAcknowledgementsSent);
	}


	// The reply of an offer or an acknowledgement of a lease: the address, and the lease time.
	Reply LeasedReply(uint8 messageType, std::size_t index, Ipv4Address clientAddress) const {
		Reply reply;
		reply.messageType = messageType;
		reply.yourAddress = AddressOf(index);
		reply.clientAddress = clientAddress;
		reply.leased = true;
		reply.leaseSeconds = settings.leaseSeconds;
		return reply;
	}


	// Writes a reply and sends it. The header takes the transaction, the broadcast flag, ciaddr, yiaddr and the client's hardware address, and the
	// options follow. The message is padded to 300 bytes.
	ResultStatus SendReply(const DhcpMessage& request, const Reply& reply) {
		DhcpMessage header;
		header.operation = DhcpMessage::operationReply;
		header.transactionId = request.transactionId;
		header.broadcast = request.broadcast;
		header.clientAddress = reply.clientAddress;
		header.yourAddress = reply.yourAddress;
		header.clientHardwareAddress = request.clientHardwareAddress;
		Result<std::size_t> headerLength = header.EncodeHeader(sendBuffer);
		if (headerLength.IsErr()) {
			return headerLength.Error();
		}

		Result<std::size_t> optionsLength = WriteOptions(request, reply);
		if (optionsLength.IsErr()) {
			return optionsLength.Error();
		}

		std::size_t used = optionsLength.Value();
		std::size_t length = used < minimumMessageSize ? minimumMessageSize : used;
		std::fill(sendBuffer.begin() + static_cast<std::ptrdiff_t>(used), sendBuffer.begin() + static_cast<std::ptrdiff_t>(length), 0U);
		std::span<const uint8> message(sendBuffer.data(), length);
		return Deliver(request, reply, message);
	}


	// The options of a reply, in the order this server writes them (RFC 2132 gives no order): message type (53), server identifier (54),
	// the lease options (51, 58, 59) for an offer or an acknowledgement of a lease, the subnet mask (1), router (3) and DNS servers (6)
	// for every reply except a NAK, and the client identifier as the client sent it (61, RFC 6842 section 3).
	// Returns the length of the used part of the buffer.
	Result<std::size_t> WriteOptions(const DhcpMessage& request, const Reply& reply) {
		DhcpOptionWriter writer(sendBuffer, DhcpMessage::optionsOffset);
		bool negative = reply.messageType == DhcpMessageType::negativeAcknowledge;
		writer.AddByte(DhcpOptionCode::messageType, reply.messageType);
		writer.AddAddress(DhcpOptionCode::serverIdentifier, networkInterface.GetAddress());
		if (reply.leased) {
			AddLeaseOptions(writer, reply.leaseSeconds);
		}

		if (!negative) {
			AddParameterOptions(writer);
		}

		AddEchoedClientIdentifier(writer, request);
		return writer.Finish();
	}


	// The lease time, then T1 (half of it) and T2 (seven eighths of it), as RFC 2131 section 4.4.5 gives them by default. The product for T2 is taken in
	// 64 bits and divided at the end, so that T2 is exact for every lease time.
	static void AddLeaseOptions(DhcpOptionWriter& writer, uint32 leaseSeconds) {
		uint64 rebinding = static_cast<uint64>(leaseSeconds) * 7U / 8U;
		writer.AddUint32(DhcpOptionCode::leaseTime, leaseSeconds);
		writer.AddUint32(DhcpOptionCode::renewalTime, leaseSeconds / 2U);
		writer.AddUint32(DhcpOptionCode::rebindingTime, static_cast<uint32>(rebinding));
	}


	void AddParameterOptions(DhcpOptionWriter& writer) const {
		writer.AddAddress(DhcpOptionCode::subnetMask, FromWord(ToWord(networkInterface.GetNetmask())));
		if (!settings.router.IsZero()) {
			writer.AddAddress(DhcpOptionCode::router, settings.router);
		}

		AddDnsOption(writer);
	}


	// Option 6 with the DNS servers that are set, in order. Nothing is written when none is set.
	void AddDnsOption(DhcpOptionWriter& writer) const {
		std::array<uint8, DhcpServerSettings::dnsServerCount * Ipv4Address::size> bytes{};
		std::size_t count = 0U;
		for (const Ipv4Address& server : settings.dnsServers) {
			if (!server.IsZero()) {
				AddressCodec::PutIpv4Address(bytes, count * Ipv4Address::size, server);
				count++;
			}
		}

		if (count > 0U) {
			writer.Add(DhcpOptionCode::domainNameServer, std::span<const uint8>(bytes.data(), count * Ipv4Address::size));
		}
	}


	// The client identifier of the request, as the client sent it (RFC 6842 section 3). Nothing is written when the request has none.
	static void AddEchoedClientIdentifier(DhcpOptionWriter& writer, const DhcpMessage& request) {
		std::span<const uint8> value;
		if (request.options.Find(DhcpOptionCode::clientIdentifier, value)) {
			writer.Add(DhcpOptionCode::clientIdentifier, value);
		}
	}


	// The destination of a reply (RFC 2131 section 4.1). A NAK goes to the broadcast address. A reply with ciaddr set goes to ciaddr, sent to the client's
	// hardware address with no ARP request, so that it takes no pending slot. A client that set the broadcast flag gets the broadcast. Otherwise the
	// reply goes to the client's hardware address and to yiaddr.
	ResultStatus Deliver(const DhcpMessage& request, const Reply& reply, std::span<const uint8> message) {
		bool negative = reply.messageType == DhcpMessageType::negativeAcknowledge;
		if (!negative && !request.clientAddress.IsZero()) {
			return networkInterface.SendToMac(socket, request.clientHardwareAddress, Endpoint{ request.clientAddress, clientPort }, message);
		}

		if (negative || request.broadcast) {
			return networkInterface.SendTo(socket, Endpoint{ Ipv4Address(255U, 255U, 255U, 255U), clientPort }, message);
		}

		return networkInterface.SendToMac(socket, request.clientHardwareAddress, Endpoint{ reply.yourAddress, clientPort }, message);
	}


	// True when option 54 of the message is this server's address.
	bool IsOurIdentifier(const DhcpMessage& request) const {
		Ipv4Address server;
		return ReadAddressOption(request, DhcpOptionCode::serverIdentifier, server) && server == networkInterface.GetAddress();
	}


	// The key of a request's client: its client identifier when it is 2 to 24 bytes, else its hardware address.
	static ClientKey KeyOf(const DhcpMessage& request) {
		ClientKey key;
		key.hardwareAddress = request.clientHardwareAddress;
		std::span<const uint8> value;
		if (request.options.Find(DhcpOptionCode::clientIdentifier, value) && value.size() >= minimumIdentifierSize && value.size() <= maximumIdentifierSize) {
			key.byIdentifier = true;
			key.identifierLength = static_cast<uint8>(value.size());
			CopyBytes(key.identifier.data(), value.data(), value.size());
		}

		return key;
	}


	static bool SameClient(const ClientKey& first, const ClientKey& second) {
		if (first.byIdentifier != second.byIdentifier) {
			return false;
		}

		if (!first.byIdentifier) {
			return first.hardwareAddress == second.hardwareAddress;
		}

		return first.identifierLength == second.identifierLength &&
			std::equal(first.identifier.begin(), first.identifier.begin() + first.identifierLength, second.identifier.begin());
	}


	// The address of an option of four bytes. False when the option is absent or of another length.
	static bool ReadAddressOption(const DhcpMessage& message, uint8 code, Ipv4Address& value) {
		std::span<const uint8> bytes;
		if (!message.options.Find(code, bytes) || bytes.size() != Ipv4Address::size) {
			return false;
		}

		value = AddressCodec::GetIpv4Address(bytes, 0U);
		return true;
	}


	static uint32 ToWord(Ipv4Address address) {
		return (static_cast<uint32>(address.bytes[0]) << 24U) | (static_cast<uint32>(address.bytes[1]) << 16U) |
			(static_cast<uint32>(address.bytes[2]) << 8U) | static_cast<uint32>(address.bytes[3]);
	}


	static Ipv4Address FromWord(uint32 word) {
		return Ipv4Address(
			static_cast<uint8>(word >> 24U),
			static_cast<uint8>(word >> 16U),
			static_cast<uint8>(word >> 8U),
			static_cast<uint8>(word));
	}


	// Adds one to a counter, when the interface has Statistics(). Without it the call compiles to nothing.
	void CountStatistic(uint32 DhcpServerStatistics::* counter) {
		if constexpr (InterfaceType::statisticsEnabled) {
			statistics.*counter = statistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}
};


}
