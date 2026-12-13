#pragma once
// The DHCP client of RFC 2131 (stage 1c-1). It leases the interface's IPv4 address, netmask and router from a DHCP server, and keeps the first
// two DNS servers of the lease for the DNS client (GetDnsServers). It runs on one UDP socket of the interface, on client port 68 (RFC 2131
// section 4.1), and it needs an interface built with Udp(). Start() begins the acquisition and Poll() drives it: Poll() is called after the
// interface's own Poll(), it takes the waiting replies and runs the timers, and it never blocks and never sleeps.
//
// The states are those of RFC 2131 Figure 5: init (not running, or restarting), selecting (DHCPDISCOVER sent), requesting (DHCPREQUEST sent
// for the offer), bound, renewing (T1: DHCPREQUEST unicast to the server) and rebinding (T2: DHCPREQUEST broadcast, to any server). Every
// DISCOVER and REQUEST is sent from 0.0.0.0 to 255.255.255.255 with the broadcast flag set, so that the offers come back as broadcasts,
// and the socket is one the interface marked for that (Interface::MarkUnaddressed). The rules for accepting a reply, the timers, the
// backoff and the events are described in the wiki page of the TCP/IP module.
//
// The client does not read the sname and file fields, and it does not act on option overload (RFC 2132 section 9.3). It does not send a
// DHCPDECLINE after an ARP probe, and it does not do INIT-REBOOT: the RFC 5227 module will supply the probe.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace TcpIp {


// The states of the client (RFC 2131 Figure 5).
enum class DhcpState : uint8 {
	init,
	selecting,
	requesting,
	bound,
	renewing,
	rebinding
};


// The events the handler is called with: a lease is acquired, renewed or rebound, lost (it expired), or refused by a DHCPNAK.
enum class DhcpEvent : uint8 {
	bound,
	renewed,
	lost,
	negativeAcknowledged
};


// The counters of the client, kept when the interface has Statistics(). Each reply that is not used counts once, under the first reason it fails.
struct DhcpStatistics {
	uint32 offersReceived = 0U;
	uint32 acknowledgementsReceived = 0U;
	uint32 negativeAcknowledgementsReceived = 0U;
	uint32 retransmissions = 0U;
	uint32 leasesLost = 0U;
	uint32 repliesMalformed = 0U;
	uint32 repliesNotBootReply = 0U;
	uint32 repliesWrongTransaction = 0U;
	uint32 repliesWrongClient = 0U;
	uint32 repliesNoMessageType = 0U;
	uint32 repliesUnexpectedType = 0U;
	uint32 repliesNoServerIdentifier = 0U;
	uint32 repliesOtherServer = 0U;
	uint32 repliesNoLeaseTime = 0U;
	uint32 repliesUnusableAddress = 0U;
};


// The empty counters of an interface without Statistics().
struct NoDhcpStatistics {
};


template <typename InterfaceType>
class DhcpClient {
	static_assert(InterfaceType::udpEnabled, "TcpIp: DhcpClient needs an interface built with Udp()");
	static_assert(InterfaceType::dhcpEnabled, "TcpIp: DhcpClient needs an interface built with Dhcp(): its socket is marked by the interface");

private:
	using DhcpStatisticsType = std::conditional_t<InterfaceType::statisticsEnabled, DhcpStatistics, NoDhcpStatistics>;


	// The parts of a client message that depend on its type: option 50 when requestedAddress is set, option 54 when serverIdentifier is set, and
	// option 55 when parameterRequest is set. The client identifier (option 61) is always written.
	struct Outgoing {
		uint8 messageType = 0U;
		Ipv4Address requestedAddress;
		Ipv4Address serverIdentifier;
		bool parameterRequest = false;
	};


	static constexpr uint16 clientPort = 68U;
	static constexpr uint16 serverPort = 67U;
	static constexpr uint32 infiniteLeaseSeconds = 0xFFFFFFFFU;
	static constexpr uint32 minimumLeaseSeconds = 60U;
	static constexpr uint32 initialRetrySeconds = 4U;
	static constexpr uint32 maximumRetrySeconds = 64U;
	static constexpr uint32 retryJitterRangeMs = 2001U;
	static constexpr uint32 retryJitterOffsetMs = 1000U;
	static constexpr uint64 minimumRenewalIntervalMs = 60000U;
	static constexpr uint8 maximumAttempts = 6U;
	static constexpr std::size_t sendBufferSize = 300U;
	static constexpr std::size_t receiveBufferSize = 576U;

	InterfaceType& networkInterface;
	uint32 (*randomFunction)();
	Callback::Function<void(DhcpEvent)> eventHandler;
	DhcpState state = DhcpState::init;
	bool running = false;
	UdpSocket socket{};
	uint32 transactionId = 0U;
	uint64 nowMs = 0U;
	uint32 lastIntervalMs = 0U;
	uint64 exchangeStartMs = 0U;
	uint8 sendAttempts = 0U;
	uint32 retrySeconds = initialRetrySeconds;
	uint64 retryDueMs = 0U;
	Ipv4Address serverAddress;
	Ipv4Address offeredAddress;
	bool leaseInfinite = false;
	uint64 renewalMs = 0U;
	uint64 rebindingMs = 0U;
	uint64 expiryMs = 0U;
	std::array<Ipv4Address, 2> dnsServers{};
	std::size_t dnsServerCount = 0U;
	std::array<uint8, sendBufferSize> sendBuffer{};
	std::array<uint8, receiveBufferSize> receiveBuffer{};
	[[no_unique_address]] DhcpStatisticsType statistics{};


public:
	// The client of networkInterface. randomFunction gives the transaction identifiers and the jitter of the retransmissions (RFC 2131 section 4.1):
	// it must not return the same sequence after each reset, and it must be set (the client calls it).
	DhcpClient(InterfaceType& given, uint32 (*randomGiven)()) : networkInterface(given), randomFunction(randomGiven) {
	}


	// Opens the client's socket on port 68 with broadcast allowed, clears any address the interface has (the client owns it while it runs), and
	// begins the acquisition: the first DHCPDISCOVER goes out now. addressAlreadyInUse when another socket holds port 68. busy when the client runs.
	ResultStatus Start() {
		if (running) {
			return ResultStatus::busy;
		}

		if (!socket.IsValid()) {
			Result<UdpSocket> opened = networkInterface.OpenUdp(clientPort, true);
			if (opened.IsErr()) {
				return opened.Error();
			}

			socket = opened.Value();
			ResultStatus marked = networkInterface.MarkUnaddressed(socket);
			if (marked != ResultStatus::ok) {
				return marked;
			}
		}

		networkInterface.ClearAddress();
		running = true;
		Advance();
		EnterInit();
		return ResultStatus::ok;
	}


	// Takes the waiting replies, then runs the timers. Does nothing when the client is not running. Never blocks.
	void Poll() {
		if (!running) {
			return;
		}

		Advance();
		ReceiveReplies();
		RunTimers();
	}


	// Sends a DHCPRELEASE to the server of the lease, if there is one, then clears the address and stops the client. The socket is closed; Start()
	// opens it again. notReady when the client is not running.
	ResultStatus Release() {
		if (!running) {
			return ResultStatus::notReady;
		}

		if (state == DhcpState::bound || state == DhcpState::renewing || state == DhcpState::rebinding) {
			DhcpMessage message = NewClientMessage(networkInterface.GetAddress(), false);
			Outgoing outgoing;
			outgoing.messageType = DhcpMessageType::release;
			outgoing.serverIdentifier = serverAddress;
			static_cast<void>(Send(message, Endpoint{ serverAddress, serverPort }, outgoing));
		}

		networkInterface.ClearAddress();
		static_cast<void>(networkInterface.CloseUdp(socket));
		socket = UdpSocket{};
		running = false;
		state = DhcpState::init;
		leaseInfinite = false;
		dnsServerCount = 0U;
		return ResultStatus::ok;
	}


	DhcpState GetState() const {
		return state;
	}


	// The DNS servers of the lease: the first two of option 6, or none when the server sent none.
	std::span<const Ipv4Address> GetDnsServers() const {
		return std::span<const Ipv4Address>(dnsServers.data(), dnsServerCount);
	}


	// The handler of the events (DhcpEvent). It is called from Poll(), after the state has changed.
	void SetEventHandler(Callback::Function<void(DhcpEvent)> handler) {
		eventHandler = handler;
	}


	// The counters. The function exists only with Statistics() in the interface.
	DhcpStatistics GetStatistics() const requires (InterfaceType::statisticsEnabled) {
		return statistics;
	}


private:
	// The client's clock, in milliseconds, that never wraps: the interface's clock is read at each call, and its differences are added.
	void Advance() {
		uint32 current = networkInterface.Now();
		nowMs = nowMs + static_cast<uint32>(current - lastIntervalMs);
		lastIntervalMs = current;
	}


	// Starts a new exchange with a new transaction identifier and sends the first DHCPDISCOVER. Used at Start() and on every restart.
	void EnterInit() {
		BeginExchange();
		SendDiscover();
	}


	void BeginExchange() {
		transactionId = randomFunction();
		exchangeStartMs = nowMs;
		sendAttempts = 0U;
		retrySeconds = initialRetrySeconds;
	}


	void SendDiscover() {
		DhcpMessage message = NewClientMessage(Ipv4Address(), true);
		Outgoing outgoing;
		outgoing.messageType = DhcpMessageType::discover;
		outgoing.parameterRequest = true;
		static_cast<void>(Send(message, Endpoint{ Ipv4Address(255U, 255U, 255U, 255U), serverPort }, outgoing));
		state = DhcpState::selecting;
		sendAttempts = static_cast<uint8>(sendAttempts + 1U);
		ScheduleRetry();
	}


	// The DHCPREQUEST that answers an offer (RFC 2131 section 4.3.2, Table 5): option 50 is the offered address and option 54 the server.
	void SendRequest() {
		DhcpMessage message = NewClientMessage(Ipv4Address(), true);
		Outgoing outgoing;
		outgoing.messageType = DhcpMessageType::request;
		outgoing.requestedAddress = offeredAddress;
		outgoing.serverIdentifier = serverAddress;
		outgoing.parameterRequest = true;
		static_cast<void>(Send(message, Endpoint{ Ipv4Address(255U, 255U, 255U, 255U), serverPort }, outgoing));
		state = DhcpState::requesting;
		sendAttempts = static_cast<uint8>(sendAttempts + 1U);
		ScheduleRetry();
	}


	// The DHCPREQUEST of renewing (unicast to the server, with ciaddr set) or of rebinding (broadcast, with ciaddr set). Neither has option 50
	// or option 54 (RFC 2131 section 4.4.5). The retransmission interval of these states is that of RFC 2131 section 4.4.5, not the backoff.
	void SendRenewRequest(bool unicastToServer) {
		DhcpMessage message = NewClientMessage(networkInterface.GetAddress(), !unicastToServer);
		Outgoing outgoing;
		outgoing.messageType = DhcpMessageType::request;
		outgoing.parameterRequest = true;
		Ipv4Address destination = unicastToServer ? serverAddress : Ipv4Address(255U, 255U, 255U, 255U);
		static_cast<void>(Send(message, Endpoint{ destination, serverPort }, outgoing));
	}


	// The header of a client message: the transaction, the seconds since the exchange began, the broadcast flag, ciaddr, and the hardware address.
	DhcpMessage NewClientMessage(Ipv4Address clientAddress, bool broadcast) {
		DhcpMessage message;
		message.operation = DhcpMessage::operationRequest;
		message.transactionId = transactionId;
		message.seconds = SecondsSinceExchangeStart();
		message.broadcast = broadcast;
		message.clientAddress = clientAddress;
		message.clientHardwareAddress = networkInterface.LinkMacAddress();
		return message;
	}


	uint16 SecondsSinceExchangeStart() const {
		uint64 elapsedSeconds = (nowMs - exchangeStartMs) / 1000U;
		if (elapsedSeconds > 0xFFFFU) {
			return 0xFFFFU;
		}

		return static_cast<uint16>(elapsedSeconds);
	}


	// Writes the header and the options, in the order of RFC 2132: message type (53), requested address (50), server identifier (54), client
	// identifier (61, type 1 and the hardware address), and parameter request list (55). Then it sends the message from the client's socket.
	ResultStatus Send(const DhcpMessage& header, Endpoint destination, const Outgoing& outgoing) {
		Result<std::size_t> headerLength = header.EncodeHeader(sendBuffer);
		if (headerLength.IsErr()) {
			return headerLength.Error();
		}

		DhcpOptionWriter writer(sendBuffer, DhcpMessage::optionsOffset);
		writer.AddByte(DhcpOptionCode::messageType, outgoing.messageType);
		if (!outgoing.requestedAddress.IsZero()) {
			writer.AddAddress(DhcpOptionCode::requestedAddress, outgoing.requestedAddress);
		}

		if (!outgoing.serverIdentifier.IsZero()) {
			writer.AddAddress(DhcpOptionCode::serverIdentifier, outgoing.serverIdentifier);
		}

		std::array<uint8, 7> clientIdentifier{};
		clientIdentifier[0] = DhcpMessage::hardwareTypeEthernet;
		AddressCodec::PutMacAddress(clientIdentifier, 1U, networkInterface.LinkMacAddress());
		writer.Add(DhcpOptionCode::clientIdentifier, clientIdentifier);
		if (outgoing.parameterRequest) {
			std::array<uint8, 6> parameters = {
				DhcpOptionCode::subnetMask,
				DhcpOptionCode::router,
				DhcpOptionCode::domainNameServer,
				DhcpOptionCode::leaseTime,
				DhcpOptionCode::renewalTime,
				DhcpOptionCode::rebindingTime
			};
			writer.Add(DhcpOptionCode::parameterRequestList, parameters);
		}

		Result<std::size_t> length = writer.Finish();
		if (length.IsErr()) {
			return length.Error();
		}

		return networkInterface.SendTo(socket, destination, std::span<const uint8>(sendBuffer.data(), length.Value()));
	}


	// Sets the time of the next retransmission: the backoff of RFC 2131 section 4.1, 4 seconds and then doubled up to 64, randomized by a uniform
	// value in -1 to +1 seconds.
	void ScheduleRetry() {
		uint32 jitterMs = randomFunction() % retryJitterRangeMs;
		retryDueMs = nowMs + static_cast<uint64>(retrySeconds) * 1000U + jitterMs - retryJitterOffsetMs;
		if (retrySeconds < maximumRetrySeconds) {
			retrySeconds = retrySeconds * 2U;
		}
	}


	// The retransmission interval of renewing and rebinding (RFC 2131 section 4.4.5): half of the time left until the deadline, and at least 60 s.
	uint64 RenewalRetryDueMs(uint64 deadlineMs) const {
		uint64 remainingMs = deadlineMs > nowMs ? deadlineMs - nowMs : 0U;
		uint64 halfMs = remainingMs / 2U;
		uint64 intervalMs = halfMs > minimumRenewalIntervalMs ? halfMs : minimumRenewalIntervalMs;
		return nowMs + intervalMs;
	}


	void ReceiveReplies() {
		for (;;) {
			Result<UdpDatagram> received = networkInterface.ReceiveFrom(socket, receiveBuffer);
			if (received.IsErr()) {
				return;
			}

			const UdpDatagram& datagram = received.Value();
			std::span<const uint8> message(receiveBuffer.data(), datagram.size);
			HandleReply(message, datagram.truncated);
		}
	}


	// A reply is used when it is a BOOTREPLY with our transaction identifier and our hardware address, and it has option 53 (RFC 2131 section
	// 4.1). An OFFER is taken in SELECTING only. An ACK or NAK is taken in REQUESTING and later, from the server that the client selected, except in
	// REBINDING, where RFC 2131 section 4.4.5 has any server answer. Everything else is ignored, and counted under the first reason it fails.
	void HandleReply(std::span<const uint8> bytes, bool truncated) {
		if (truncated) {
			CountStatistic(&DhcpStatistics::repliesMalformed);
			return;
		}

		Result<DhcpMessage> decoded = DhcpMessage::Decode(bytes);
		if (decoded.IsErr()) {
			CountStatistic(&DhcpStatistics::repliesMalformed);
			return;
		}

		const DhcpMessage& reply = decoded.Value();
		if (reply.operation != DhcpMessage::operationReply) {
			CountStatistic(&DhcpStatistics::repliesNotBootReply);
			return;
		}

		if (reply.transactionId != transactionId) {
			CountStatistic(&DhcpStatistics::repliesWrongTransaction);
			return;
		}

		if (reply.clientHardwareAddress != networkInterface.LinkMacAddress()) {
			CountStatistic(&DhcpStatistics::repliesWrongClient);
			return;
		}

		std::span<const uint8> typeValue;
		if (!reply.options.Find(DhcpOptionCode::messageType, typeValue) || typeValue.size() != 1U) {
			CountStatistic(&DhcpStatistics::repliesNoMessageType);
			return;
		}

		uint8 type = typeValue[0];
		if (state == DhcpState::selecting) {
			if (type != DhcpMessageType::offer) {
				CountStatistic(&DhcpStatistics::repliesUnexpectedType);
				return;
			}

			HandleOffer(reply);
			return;
		}

		bool awaitsAcknowledgement = state == DhcpState::requesting || state == DhcpState::renewing || state == DhcpState::rebinding;
		if (!awaitsAcknowledgement) {
			CountStatistic(&DhcpStatistics::repliesUnexpectedType);
			return;
		}

		if (type != DhcpMessageType::acknowledge && type != DhcpMessageType::negativeAcknowledge) {
			CountStatistic(&DhcpStatistics::repliesUnexpectedType);
			return;
		}

		std::span<const uint8> serverValue;
		if (!reply.options.Find(DhcpOptionCode::serverIdentifier, serverValue) || serverValue.size() != Ipv4Address::size) {
			CountStatistic(&DhcpStatistics::repliesNoServerIdentifier);
			return;
		}

		Ipv4Address server = AddressCodec::GetIpv4Address(serverValue, 0U);
		if (state != DhcpState::rebinding && server != serverAddress) {
			CountStatistic(&DhcpStatistics::repliesOtherServer);
			return;
		}

		if (type == DhcpMessageType::negativeAcknowledge) {
			HandleNegativeAcknowledgement();
			return;
		}

		HandleAcknowledgement(reply, server);
	}


	// The offer is taken: its address is requested from its server (SELECTING to REQUESTING). An offer without a server identifier, or with an
	// address that cannot be a host's, is ignored. The first valid offer is the one chosen (RFC 2131 section 4.4.1 leaves the choice open).
	void HandleOffer(const DhcpMessage& reply) {
		std::span<const uint8> serverValue;
		if (!reply.options.Find(DhcpOptionCode::serverIdentifier, serverValue) || serverValue.size() != Ipv4Address::size) {
			CountStatistic(&DhcpStatistics::repliesNoServerIdentifier);
			return;
		}

		if (!IsUsableLeaseAddress(reply.yourAddress)) {
			CountStatistic(&DhcpStatistics::repliesUnusableAddress);
			return;
		}

		CountStatistic(&DhcpStatistics::offersReceived);
		offeredAddress = reply.yourAddress;
		serverAddress = AddressCodec::GetIpv4Address(serverValue, 0U);
		sendAttempts = 0U;
		retrySeconds = initialRetrySeconds;
		SendRequest();
	}


	// The lease is taken (RFC 2131 section 4.4.1, 4.4.5). The address, netmask and router are set on the interface. The netmask is option 1; with none,
	// the classful mask of the address is used (see ClassfulMask). The router is option 3, its first address, and it is kept only when it lies on the
	// lease's subnet. The lease is option 51, and it is at least 60 seconds. T1 and T2 are options 58 and 59, or 0.5 and 0.875 of the lease when
	// absent; each is capped by the lease, and T1 by T2. The lease of 0xFFFFFFFF is infinite, and then the client never renews.
	void HandleAcknowledgement(const DhcpMessage& reply, Ipv4Address server) {
		std::span<const uint8> leaseValue;
		if (!reply.options.Find(DhcpOptionCode::leaseTime, leaseValue) || leaseValue.size() != 4U) {
			CountStatistic(&DhcpStatistics::repliesNoLeaseTime);
			return;
		}

		if (!IsUsableLeaseAddress(reply.yourAddress)) {
			CountStatistic(&DhcpStatistics::repliesUnusableAddress);
			return;
		}

		uint32 leaseSeconds = ByteOrderCodec::Get<uint32, ByteOrder::big>(leaseValue, 0U);
		Ipv4Address netmask = ClassfulMask(reply.yourAddress);
		std::span<const uint8> maskValue;
		if (reply.options.Find(DhcpOptionCode::subnetMask, maskValue) && maskValue.size() == Ipv4Address::size) {
			netmask = AddressCodec::GetIpv4Address(maskValue, 0U);
		}

		Ipv4Address router;
		std::span<const uint8> routerValue;
		if (reply.options.Find(DhcpOptionCode::router, routerValue) && routerValue.size() >= Ipv4Address::size) {
			Ipv4Address candidate = AddressCodec::GetIpv4Address(routerValue, 0U);
			if (IsOnSubnet(candidate, reply.yourAddress, netmask)) {
				router = candidate;
			}
		}

		ResultStatus set = networkInterface.SetAddress(reply.yourAddress, netmask, router);
		if (set == ResultStatus::invalidParameter) {
			CountStatistic(&DhcpStatistics::repliesUnusableAddress);
			return;
		}

		bool renewed = state == DhcpState::renewing || state == DhcpState::rebinding;
		CountStatistic(&DhcpStatistics::acknowledgementsReceived);
		serverAddress = server;
		StoreDnsServers(reply);
		StoreLeaseTimes(reply, leaseSeconds);
		state = DhcpState::bound;
		sendAttempts = 0U;
		Emit(renewed ? DhcpEvent::renewed : DhcpEvent::bound);
	}


	// The lease times of an acknowledgement: the expiry, T1 (renewalMs) and T2 (rebindingMs), each as an offset from now.
	void StoreLeaseTimes(const DhcpMessage& reply, uint32 leaseSeconds) {
		leaseInfinite = leaseSeconds == infiniteLeaseSeconds;
		if (leaseInfinite) {
			renewalMs = 0U;
			rebindingMs = 0U;
			expiryMs = 0U;
			return;
		}

		uint32 effectiveSeconds = leaseSeconds < minimumLeaseSeconds ? minimumLeaseSeconds : leaseSeconds;
		uint64 leaseMs = static_cast<uint64>(effectiveSeconds) * 1000U;
		uint64 renewalOffsetMs = leaseMs / 2U;
		uint64 rebindingOffsetMs = leaseMs / 8U * 7U;
		std::span<const uint8> value;
		if (reply.options.Find(DhcpOptionCode::renewalTime, value) && value.size() == 4U) {
			renewalOffsetMs = static_cast<uint64>(ByteOrderCodec::Get<uint32, ByteOrder::big>(value, 0U)) * 1000U;
		}

		if (reply.options.Find(DhcpOptionCode::rebindingTime, value) && value.size() == 4U) {
			rebindingOffsetMs = static_cast<uint64>(ByteOrderCodec::Get<uint32, ByteOrder::big>(value, 0U)) * 1000U;
		}

		if (rebindingOffsetMs > leaseMs) {
			rebindingOffsetMs = leaseMs;
		}

		if (renewalOffsetMs > rebindingOffsetMs) {
			renewalOffsetMs = rebindingOffsetMs;
		}

		expiryMs = nowMs + leaseMs;
		renewalMs = nowMs + renewalOffsetMs;
		rebindingMs = nowMs + rebindingOffsetMs;
	}


	// The first two servers of option 6. The list of the lease replaces the one before, and is empty when the server sent none.
	void StoreDnsServers(const DhcpMessage& reply) {
		dnsServerCount = 0U;
		std::span<const uint8> value;
		if (!reply.options.Find(DhcpOptionCode::domainNameServer, value)) {
			return;
		}

		for (std::size_t offset = 0U; offset + Ipv4Address::size <= value.size() && dnsServerCount < dnsServers.size(); offset += Ipv4Address::size) {
			dnsServers[dnsServerCount] = AddressCodec::GetIpv4Address(value, offset);
			dnsServerCount++;
		}
	}


	// A NAK ends the lease: the address is cleared and the client restarts from INIT (RFC 2131 section 4.4.4).
	void HandleNegativeAcknowledgement() {
		CountStatistic(&DhcpStatistics::negativeAcknowledgementsReceived);
		networkInterface.ClearAddress();
		Emit(DhcpEvent::negativeAcknowledged);
		EnterInit();
	}


	void RunTimers() {
		if (state == DhcpState::init) {
			return;
		}

		bool leased = state == DhcpState::bound || state == DhcpState::renewing || state == DhcpState::rebinding;
		if (leased && !leaseInfinite && nowMs >= expiryMs) {
			CountStatistic(&DhcpStatistics::leasesLost);
			networkInterface.ClearAddress();
			Emit(DhcpEvent::lost);
			EnterInit();
			return;
		}

		if (state == DhcpState::bound) {
			if (!leaseInfinite && nowMs >= renewalMs) {
				state = DhcpState::renewing;
				BeginExchange();
				SendRenewRequest(true);
				retryDueMs = RenewalRetryDueMs(rebindingMs);
			}

			return;
		}

		if (state == DhcpState::renewing && nowMs >= rebindingMs) {
			state = DhcpState::rebinding;
			BeginExchange();
			SendRenewRequest(false);
			retryDueMs = RenewalRetryDueMs(expiryMs);
			return;
		}

		if (state == DhcpState::renewing || state == DhcpState::rebinding) {
			if (nowMs >= retryDueMs) {
				CountStatistic(&DhcpStatistics::retransmissions);
				bool unicast = state == DhcpState::renewing;
				SendRenewRequest(unicast);
				retryDueMs = RenewalRetryDueMs(unicast ? rebindingMs : expiryMs);
			}

			return;
		}

		if (nowMs >= retryDueMs) {
			RetryAcquisition();
		}
	}


	// The retransmission of DHCPDISCOVER or DHCPREQUEST: after the last attempt the client restarts from INIT, and otherwise it sends again.
	void RetryAcquisition() {
		if (sendAttempts >= maximumAttempts) {
			EnterInit();
			return;
		}

		CountStatistic(&DhcpStatistics::retransmissions);
		if (state == DhcpState::selecting) {
			SendDiscover();
		} else {
			SendRequest();
		}
	}


	void Emit(DhcpEvent event) {
		if (eventHandler) {
			eventHandler(event);
		}
	}


	// True for an address that a host may take from a lease: not 0, not 127 (loopback), and not a class D or E address (RFC 1122 section 3.2.1.3).
	static bool IsUsableLeaseAddress(Ipv4Address address) {
		uint8 firstOctet = address.bytes[0];
		return firstOctet != 0U && firstOctet != 127U && firstOctet < 0xE0U;
	}


	// The mask of the address's class, for a lease without option 1 (RFC 1122 section 3.2.1.3 and the classful addresses of RFC 791 section 3.2).
	static Ipv4Address ClassfulMask(Ipv4Address address) {
		uint8 firstOctet = address.bytes[0];
		if (firstOctet < 0x80U) {
			return Ipv4Address(255U, 0U, 0U, 0U);
		}

		if (firstOctet < 0xC0U) {
			return Ipv4Address(255U, 255U, 0U, 0U);
		}

		return Ipv4Address(255U, 255U, 255U, 0U);
	}


	static bool IsOnSubnet(Ipv4Address candidate, Ipv4Address address, Ipv4Address netmask) {
		for (uint8 index = 0U; index < Ipv4Address::size; index++) {
			if ((candidate.bytes[index] & netmask.bytes[index]) != (address.bytes[index] & netmask.bytes[index])) {
				return false;
			}
		}

		return true;
	}


	// Adds one to a counter, when the interface has Statistics(). Without it the call compiles to nothing.
	void CountStatistic(uint32 DhcpStatistics::* counter) {
		if constexpr (InterfaceType::statisticsEnabled) {
			statistics.*counter = statistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}
};


}
