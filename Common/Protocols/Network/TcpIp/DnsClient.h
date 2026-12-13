#pragma once
// The DNS client of stage 1c (RFC 1035): one resolution of a host name to an IPv4 address, over the UDP sockets of a TcpIp::Interface that is built
// with Udp(). It uses only the public UDP calls (OpenUdp, SendTo, ReceiveFrom and CloseUdp), and it never blocks. Start() begins a resolution,
// Poll() takes the answer and runs the timers, and GetState() and GetResult() give the outcome. The caller polls the interface too, from the same
// task, as for DatagramPort. Resolve() is the blocking form: it loops over both polls against the interface clock, and it does not sleep.
//
// One resolution runs at a time: Start() returns busy while one runs. A resolution opens one socket, on a random source port from 49152 to 65535
// (RFC 6056 section 3; the ephemeral range of RFC 6335 section 6), sends its query with a random 16-bit id, and closes the socket when it ends.
// A port that is taken is replaced by another random one, up to portAttempts times.
//
// Acceptance (RFC 5452 section 3). A response is used only when all of these hold. Any other datagram is ignored, and it is counted by the first
// rule it breaks:
// - it comes from port 53 of a server that this resolution has sent its query to (the primary, or the secondary once it was tried);
// - its id is the query's id (RFC 5452 section 4.1, RFC 1035 4.1.1);
// - QR is 1;
// - its question is the query's question: the name compared case-insensitively (RFC 1035 2.3.3), with the type A and the class IN.
// A response that passes these and then cannot be parsed (a record that runs past the message, or an A record whose RDLENGTH is not 4) is ignored
// and counted as malformed. A datagram that is larger than the 512-byte receive buffer (RFC 1035 2.3.4) is malformed too.
//
// Answers. RCODE 3 (NXDOMAIN) ends the resolution with notFound. Any other RCODE other than 0 ends it with serviceUnavailable. For RCODE 0 the
// answer is the first A record of class IN whose owner is the query name, or the end of a CNAME chain inside this response (RFC 1034 3.6.2).
// At most 8 CNAMEs are followed; a ninth returns protocolError. No A record for the name ends the resolution with notFound. With TC set, that
// case ends with messageTooLong instead: the response was truncated, and this stage has no TCP fallback. Records of other types and classes are
// passed over. A CNAME target is not queried again.
//
// Timers. The query is sent at Start(), and then at 1 s, 3 s and 7 s (the waits after each send are 1 s, 2 s, 4 s and 4 s). The sends alternate
// between the primary and the secondary, the primary first, when a secondary is set. When the last wait ends, at 11 s, the resolution ends with
// timeout. A retransmission repeats the query with the same id and port.
//
// Cache. With CacheEntries above 0, the client keeps each positive answer for the time to live of its records (the least one of the chain), capped
// at 1 hour. A zero or an unusable TTL (RFC 2181 section 8: the top bit set counts as zero) is not kept. The name is kept whole, not as a hash,
// and a name longer than MaxCachedNameLength bytes on the wire is not kept. When the cache is full, the entry that expires first is replaced.
// With CacheEntries 0 the cache type is empty and costs no storage.
//
// Statistics. With StatisticsEnabled, the counters of DnsStatistics are kept; otherwise the counting code is not built.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsMessage.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>


namespace TcpIp {


// The state of the client: idle before any resolution, resolving while one runs, and finished when GetResult() holds its outcome.
enum class DnsState : uint8 {
	idle,
	resolving,
	finished
};


// The counters of the client. Each ignored response is counted once, under the first rule it breaks (DnsClient.h).
struct DnsStatistics {
	uint32 queriesSent = 0U;
	uint32 retransmissions = 0U;
	uint32 responsesAccepted = 0U;
	uint32 responsesIgnoredWrongSource = 0U;
	uint32 responsesIgnoredWrongId = 0U;
	uint32 responsesIgnoredNotResponse = 0U;
	uint32 responsesIgnoredQuestion = 0U;
	uint32 responsesIgnoredMalformed = 0U;
	uint32 nxdomain = 0U;
	uint32 failures = 0U;
};


// The empty counters of a client built without statistics.
struct NoDnsStatistics {
};


// The empty cache of a client built without one.
struct NoDnsCache {
};


template <typename InterfaceType, std::size_t CacheEntries = 0U, std::size_t MaxCachedNameLength = 64U, bool StatisticsEnabled = false>
class DnsClient {
	static_assert(InterfaceType::udpEnabled, "TcpIp: DnsClient needs an interface built with Udp()");
	static_assert(
		MaxCachedNameLength >= 1U && MaxCachedNameLength <= DnsName::maximumWireLength,
		"TcpIp: DnsClient's MaxCachedNameLength must be between 1 and 255 bytes");

public:
	static constexpr bool cacheBuilt = CacheEntries > 0U;
	static constexpr bool statisticsBuilt = StatisticsEnabled;
	using StatisticsType = std::conditional_t<StatisticsEnabled, DnsStatistics, NoDnsStatistics>;


private:
	static constexpr uint16 dnsPort = 53U;
	static constexpr uint16 ephemeralPortLow = 49152U;
	static constexpr uint32 maximumCacheTtlSeconds = 3600U;
	static constexpr uint32 maximumTtlSeconds = 0x7FFFFFFFU;
	static constexpr std::size_t transmissionLimit = 4U;
	static constexpr std::size_t portAttempts = 4U;
	static constexpr std::size_t maximumChainLength = 8U;
	static constexpr std::size_t maximumUdpMessageSize = 512U;
	static constexpr std::size_t maximumQueryLength = DnsHeader::size + DnsName::maximumWireLength + 4U;
	static constexpr std::array<uint32, transmissionLimit> waitsMs{ 1000U, 2000U, 4000U, 4000U };


	struct CacheEntry {
		std::array<uint8, MaxCachedNameLength> name{};
		std::size_t nameLength = 0U;
		bool used = false;
		Ipv4Address address;
		uint32 expiresMs = 0U;
	};


	using CacheStorage = std::conditional_t<cacheBuilt, std::array<CacheEntry, CacheEntries>, NoDnsCache>;


	InterfaceType& stack;
	uint32 (*randomFunction)();
	Ipv4Address primaryServer;
	std::optional<Ipv4Address> secondaryServer;
	DnsState state = DnsState::idle;
	ResultStatus resultStatus = ResultStatus::notReady;
	Ipv4Address resultAddress;
	UdpSocket socket{};
	bool socketOpen = false;
	uint16 queryId = 0U;
	std::array<uint8, DnsName::maximumWireLength> queryName{};
	std::size_t queryNameLength = 0U;
	std::array<uint8, maximumQueryLength> queryBytes{};
	std::size_t queryLength = 0U;
	std::size_t transmissionCount = 0U;
	uint32 dueMs = 0U;
	bool primaryContacted = false;
	bool secondaryContacted = false;
	std::array<uint8, maximumUdpMessageSize> receiveBuffer{};
	[[no_unique_address]] CacheStorage cache{};
	[[no_unique_address]] StatisticsType statistics{};


public:
	// The client of interface given. randomSource supplies the query id and the source port; it is called for each resolution.
	DnsClient(InterfaceType& given, uint32 (*randomSource)()) : stack(given), randomFunction(randomSource) {
	}


	// Sets the server that the queries go to, and the optional second one. A resolution that runs keeps the servers that it was started with,
	// except that a change takes effect at its next transmission.
	void SetServers(Ipv4Address primary, std::optional<Ipv4Address> secondary) {
		primaryServer = primary;
		secondaryServer = secondary;
	}


	DnsState GetState() const {
		return state;
	}


	// The outcome of the last resolution: its address, or the status that ended it. notReady while no resolution has finished.
	Result<Ipv4Address> GetResult() const {
		if (state != DnsState::finished) {
			return ResultStatus::notReady;
		}

		if (resultStatus != ResultStatus::ok) {
			return resultStatus;
		}

		return resultAddress;
	}


	// The counters, when StatisticsEnabled is set.
	StatisticsType GetStatistics() const {
		return statistics;
	}


	// Begins the resolution of hostname. An IPv4 literal and a name in the cache finish at once, with no query. Otherwise the query is sent, and the
	// resolution finishes later in Poll(). Returns ok when the resolution has started or finished, busy when one is running, notReady when no
	// primary server is set, and the status that refused the query otherwise.
	ResultStatus Start(std::string_view hostname) {
		if (state == DnsState::resolving) {
			return ResultStatus::busy;
		}

		Ipv4Address literal;
		if (ParseIpv4Literal(hostname, literal)) {
			SetFinished(ResultStatus::ok, literal);
			return ResultStatus::ok;
		}

		std::array<uint8, DnsName::maximumWireLength> wireName{};
		Result<std::size_t> encoded = DnsName::Encode(hostname, wireName);
		if (encoded.IsErr()) {
			return encoded.Error();
		}

		std::span<const uint8> name(wireName.data(), encoded.Value());
		Ipv4Address cached;
		if (LookupCache(name, cached)) {
			SetFinished(ResultStatus::ok, cached);
			return ResultStatus::ok;
		}

		if (primaryServer.IsZero()) {
			return ResultStatus::notReady;
		}

		uint16 newId = static_cast<uint16>(randomFunction() & 0xFFFFU);
		ResultStatus opened = OpenQuerySocket();
		if (opened != ResultStatus::ok) {
			return opened;
		}

		Result<std::size_t> written = DnsQuery::Encode(newId, name, queryBytes);
		if (written.IsErr()) {
			CloseQuerySocket();
			return written.Error();
		}

		queryId = newId;
		CopyBytes(queryName.data(), name.data(), name.size());
		queryNameLength = name.size();
		queryLength = written.Value();
		primaryContacted = false;
		secondaryContacted = false;
		transmissionCount = 0U;
		state = DnsState::resolving;
		ResultStatus sent = Transmit();
		if (sent != ResultStatus::ok) {
			CloseQuerySocket();
			state = DnsState::idle;
			return sent;
		}

		return ResultStatus::ok;
	}


	// Takes the waiting responses of the socket, and runs the timer of the query: a retransmission when its wait has ended, and the timeout after
	// the last one. It never blocks, and it does not poll the interface: the caller does that.
	void Poll() {
		if (state != DnsState::resolving) {
			return;
		}

		ReceiveResponses();
		if (state != DnsState::resolving) {
			return;
		}

		if (!Ticks::Reached(stack.Now(), dueMs)) {
			return;
		}

		if (transmissionCount >= transmissionLimit) {
			Finish(ResultStatus::timeout, Ipv4Address());
			return;
		}

		static_cast<void>(Transmit());
	}


	// The blocking form of Start() and Poll(): it polls the interface and the client until the resolution finishes, or until timeoutMs has passed on
	// the interface's clock, when the resolution is dropped and timeout is returned. A literal or a cached name returns at once.
	Result<Ipv4Address> Resolve(std::string_view hostname, uint32 timeoutMs) {
		ResultStatus started = Start(hostname);
		if (started != ResultStatus::ok) {
			return started;
		}

		uint32 startedMs = stack.Now();
		while (state == DnsState::resolving) {
			stack.Poll();
			Poll();
			if (state == DnsState::resolving && Ticks::Elapsed(stack.Now(), startedMs, timeoutMs)) {
				Abandon();
				return ResultStatus::timeout;
			}
		}

		return GetResult();
	}


private:
	// Sends the query for transmissionCount: the primary for an even count, and the secondary for an odd one when it is set. The wait after this
	// send is the next entry of waitsMs, and the count moves on whether or not the send was accepted, so a refused send is retried at the next due.
	ResultStatus Transmit() {
		bool toSecondary = secondaryServer.has_value() && (transmissionCount % 2U == 1U);
		Ipv4Address server = toSecondary ? *secondaryServer : primaryServer;
		uint32 wait = waitsMs[transmissionCount];
		transmissionCount++;
		dueMs = stack.Now() + wait;
		ResultStatus status = stack.SendTo(socket, Endpoint{ server, dnsPort }, std::span<const uint8>(queryBytes.data(), queryLength));
		if (status != ResultStatus::ok) {
			return status;
		}

		if (toSecondary) {
			secondaryContacted = true;
		} else {
			primaryContacted = true;
		}

		CountStatistic(&DnsStatistics::queriesSent);
		if (transmissionCount > 1U) {
			CountStatistic(&DnsStatistics::retransmissions);
		}

		return ResultStatus::ok;
	}


	// Takes every waiting datagram of the socket, one at a time, and gives each to HandleResponse.
	void ReceiveResponses() {
		while (state == DnsState::resolving) {
			Result<UdpDatagram> received = stack.ReceiveFrom(socket, std::span<uint8>(receiveBuffer));
			if (received.IsErr()) {
				return;
			}

			const UdpDatagram& datagram = received.Value();
			if (datagram.truncated) {
				CountStatistic(&DnsStatistics::responsesIgnoredMalformed);
				continue;
			}

			HandleResponse(std::span<const uint8>(receiveBuffer.data(), datagram.size), datagram.from);
		}
	}


	// Applies the acceptance rules of RFC 5452 section 3 in order, then the answer. Each rule that a response breaks counts it once.
	void HandleResponse(std::span<const uint8> message, Endpoint from) {
		bool fromPrimary = primaryContacted && from.address == primaryServer;
		bool fromSecondary = secondaryContacted && secondaryServer.has_value() && from.address == *secondaryServer;
		if ((!fromPrimary && !fromSecondary) || from.port != dnsPort) {
			CountStatistic(&DnsStatistics::responsesIgnoredWrongSource);
			return;
		}

		Result<DnsHeader> header = DnsHeader::Decode(message);
		if (header.IsErr()) {
			CountStatistic(&DnsStatistics::responsesIgnoredMalformed);
			return;
		}

		if (header.Value().id != queryId) {
			CountStatistic(&DnsStatistics::responsesIgnoredWrongId);
			return;
		}

		if (!header.Value().isResponse) {
			CountStatistic(&DnsStatistics::responsesIgnoredNotResponse);
			return;
		}

		if (header.Value().questionCount != 1U) {
			CountStatistic(&DnsStatistics::responsesIgnoredQuestion);
			return;
		}

		std::array<uint8, DnsName::maximumWireLength> askedName{};
		Result<DnsQuestion> decodedQuestion = DnsQuestion::Decode(message, DnsHeader::size, askedName);
		if (decodedQuestion.IsErr()) {
			CountStatistic(&DnsStatistics::responsesIgnoredMalformed);
			return;
		}

		std::span<const uint8> asked(askedName.data(), decodedQuestion.Value().nameLength);
		std::span<const uint8> sent(queryName.data(), queryNameLength);
		bool sameQuestion = DnsName::Same(asked, sent) && decodedQuestion.Value().type == DnsCode::typeA &&
			decodedQuestion.Value().recordClass == DnsCode::classInternet;
		if (!sameQuestion) {
			CountStatistic(&DnsStatistics::responsesIgnoredQuestion);
			return;
		}

		if (header.Value().responseCode == DnsHeader::responseCodeNameError) {
			CountStatistic(&DnsStatistics::responsesAccepted);
			CountStatistic(&DnsStatistics::nxdomain);
			Finish(ResultStatus::notFound, Ipv4Address());
			return;
		}

		if (header.Value().responseCode != DnsHeader::responseCodeNoError) {
			CountStatistic(&DnsStatistics::responsesAccepted);
			Finish(ResultStatus::serviceUnavailable, Ipv4Address());
			return;
		}

		Ipv4Address address;
		uint32 timeToLive = 0U;
		ResultStatus answer = ResolveAnswer(message, decodedQuestion.Value().nextOffset, header.Value().answerCount, address, timeToLive);
		if (answer == ResultStatus::invalidData) {
			CountStatistic(&DnsStatistics::responsesIgnoredMalformed);
			return;
		}

		CountStatistic(&DnsStatistics::responsesAccepted);
		if (answer == ResultStatus::ok) {
			StoreCache(sent, address, timeToLive);
			Finish(ResultStatus::ok, address);
			return;
		}

		if (answer == ResultStatus::notFound && header.Value().truncated) {
			Finish(ResultStatus::messageTooLong, Ipv4Address());
			return;
		}

		Finish(answer, Ipv4Address());
	}


	// Finds the address of the query name in the answer section: the first A record of the name, or of the end of a CNAME chain of at most
	// maximumChainLength links inside the response. Returns ok with the address and the least time to live of the records used, notFound when the
	// response has no such A record, protocolError when the chain is longer, and invalidData when a record is malformed.
	ResultStatus ResolveAnswer(std::span<const uint8> message, std::size_t answerOffset, uint16 answerCount, Ipv4Address& address, uint32& timeToLive) const {
		std::array<uint8, DnsName::maximumWireLength> current{};
		CopyBytes(current.data(), queryName.data(), queryNameLength);
		std::size_t currentLength = queryNameLength;
		uint32 minimumTimeToLive = 0xFFFFFFFFU;
		for (std::size_t links = 0U;; links++) {
			std::span<const uint8> owner(current.data(), currentLength);
			DnsResourceRecord record;
			ResultStatus found = FindRecord(message, answerOffset, answerCount, owner, DnsCode::typeA, record);
			if (found == ResultStatus::ok) {
				std::span<const uint8> data = record.Data(message);
				if (data.size() != 4U) {
					return ResultStatus::invalidData;
				}

				address = Ipv4Address(data[0], data[1], data[2], data[3]);
				timeToLive = std::min(minimumTimeToLive, EffectiveTimeToLive(record.timeToLive));
				return ResultStatus::ok;
			}

			if (found != ResultStatus::notFound) {
				return found;
			}

			ResultStatus alias = FindRecord(message, answerOffset, answerCount, owner, DnsCode::typeCname, record);
			if (alias == ResultStatus::notFound) {
				return ResultStatus::notFound;
			}

			if (alias != ResultStatus::ok) {
				return alias;
			}

			if (links == maximumChainLength) {
				return ResultStatus::protocolError;
			}

			Result<DnsDecodedName> target = DnsName::Decode(message, record.dataOffset, current);
			if (target.IsErr()) {
				return ResultStatus::invalidData;
			}

			if (target.Value().nextOffset > record.dataOffset + record.dataLength) {
				return ResultStatus::invalidData;
			}

			currentLength = target.Value().wireLength;
			minimumTimeToLive = std::min(minimumTimeToLive, EffectiveTimeToLive(record.timeToLive));
		}
	}


	// Walks the answer records from firstOffset, and returns the first record of wantedType and class IN whose owner is owner. Records of other
	// types and classes are passed over. A record that cannot be read returns invalidData.
	static ResultStatus FindRecord(
		std::span<const uint8> message,
		std::size_t firstOffset,
		uint16 recordCount,
		std::span<const uint8> owner,
		uint16 wantedType,
		DnsResourceRecord& found) {
		std::array<uint8, DnsName::maximumWireLength> ownerBuffer{};
		std::size_t offset = firstOffset;
		for (uint16 index = 0U; index < recordCount; index++) {
			Result<DnsResourceRecord> record = DnsResourceRecord::Decode(message, offset, ownerBuffer);
			if (record.IsErr()) {
				return ResultStatus::invalidData;
			}

			DnsResourceRecord current = record.Value();
			offset = current.nextOffset;
			std::span<const uint8> currentOwner(ownerBuffer.data(), current.ownerLength);
			if (current.recordClass == DnsCode::classInternet && current.type == wantedType && DnsName::Same(currentOwner, owner)) {
				found = current;
				return ResultStatus::ok;
			}
		}

		return ResultStatus::notFound;
	}


	// A time to live with the top bit set counts as zero (RFC 2181 section 8).
	static uint32 EffectiveTimeToLive(uint32 timeToLive) {
		if (timeToLive > maximumTtlSeconds) {
			return 0U;
		}

		return timeToLive;
	}


	// Opens the socket on a random source port. A port that is taken is replaced by another random one, up to portAttempts times.
	ResultStatus OpenQuerySocket() {
		for (std::size_t attempt = 0U; attempt < portAttempts; attempt++) {
			uint16 port = static_cast<uint16>(ephemeralPortLow + (randomFunction() & 0x3FFFU));
			Result<UdpSocket> opened = stack.OpenUdp(port);
			if (opened.IsOk()) {
				socket = opened.Value();
				socketOpen = true;
				return ResultStatus::ok;
			}

			if (opened.Error() != ResultStatus::addressAlreadyInUse) {
				return opened.Error();
			}
		}

		return ResultStatus::addressAlreadyInUse;
	}


	void CloseQuerySocket() {
		if (socketOpen) {
			static_cast<void>(stack.CloseUdp(socket));
			socketOpen = false;
		}
	}


	// Ends the resolution with status and address: the socket is closed, and a failure is counted.
	void Finish(ResultStatus status, Ipv4Address address) {
		CloseQuerySocket();
		SetFinished(status, address);
		if (status != ResultStatus::ok) {
			CountStatistic(&DnsStatistics::failures);
		}
	}


	// Drops the resolution that runs, as the blocking form does at its timeout. Nothing is counted, since the caller gave up, not the server.
	void Abandon() {
		CloseQuerySocket();
		state = DnsState::idle;
	}


	void SetFinished(ResultStatus status, Ipv4Address address) {
		state = DnsState::finished;
		resultStatus = status;
		resultAddress = address;
	}


	// True when text is a dotted IPv4 address: four decimal numbers of at most three digits, each at most 255, with no leading zero.
	static bool ParseIpv4Literal(std::string_view text, Ipv4Address& address) {
		std::array<uint8, 4> octets{};
		std::size_t index = 0U;
		for (std::size_t part = 0U; part < 4U; part++) {
			if (part > 0U) {
				if (index >= text.size() || text[index] != '.') {
					return false;
				}

				index++;
			}

			uint32 value = 0U;
			std::size_t digits = 0U;
			while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
				if (digits > 0U && value == 0U) {
					return false;
				}

				value = value * 10U + static_cast<uint32>(text[index] - '0');
				if (value > 255U) {
					return false;
				}

				digits++;
				index++;
			}

			if (digits == 0U) {
				return false;
			}

			octets[part] = static_cast<uint8>(value);
		}

		if (index != text.size()) {
			return false;
		}

		address = Ipv4Address(octets[0], octets[1], octets[2], octets[3]);
		return true;
	}


	// Looks name up in the cache. An entry that has expired does not match.
	bool LookupCache(std::span<const uint8> name, Ipv4Address& address) const {
		if constexpr (cacheBuilt) {
			uint32 now = stack.Now();
			for (const CacheEntry& entry : cache) {
				std::span<const uint8> kept(entry.name.data(), entry.nameLength);
				if (entry.used && !Ticks::Reached(now, entry.expiresMs) && DnsName::Same(kept, name)) {
					address = entry.address;
					return true;
				}
			}

			return false;
		} else {
			static_cast<void>(name);
			static_cast<void>(address);
			return false;
		}
	}


	// Keeps an answer. The entry of the same name is replaced; otherwise a free or expired entry is taken, and otherwise the one that expires first.
	void StoreCache(std::span<const uint8> name, Ipv4Address address, uint32 timeToLive) {
		if constexpr (cacheBuilt) {
			if (timeToLive == 0U || name.size() > MaxCachedNameLength) {
				return;
			}

			uint32 seconds = timeToLive > maximumCacheTtlSeconds ? maximumCacheTtlSeconds : timeToLive;
			uint32 now = stack.Now();
			CacheEntry* chosen = nullptr;
			for (CacheEntry& entry : cache) {
				std::span<const uint8> kept(entry.name.data(), entry.nameLength);
				if (entry.used && DnsName::Same(kept, name)) {
					chosen = &entry;
					break;
				}
			}

			if (chosen == nullptr) {
				for (CacheEntry& entry : cache) {
					if (!entry.used || Ticks::Reached(now, entry.expiresMs)) {
						chosen = &entry;
						break;
					}
				}
			}

			if (chosen == nullptr) {
				chosen = &cache[0];
				for (CacheEntry& entry : cache) {
					if (Ticks::Reached(chosen->expiresMs, entry.expiresMs)) {
						chosen = &entry;
					}
				}
			}

			chosen->used = true;
			chosen->nameLength = name.size();
			CopyBytes(chosen->name.data(), name.data(), name.size());
			chosen->address = address;
			chosen->expiresMs = now + seconds * 1000U;
		} else {
			static_cast<void>(name);
			static_cast<void>(address);
			static_cast<void>(timeToLive);
		}
	}


	// Adds one to a counter, when StatisticsEnabled is set. Without it the call compiles to nothing.
	void CountStatistic(uint32 DnsStatistics::* counter) {
		if constexpr (statisticsBuilt) {
			statistics.*counter = statistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}
};


}
