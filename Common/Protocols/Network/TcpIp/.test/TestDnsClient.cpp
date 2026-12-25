#include "InterfaceTestSupport.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/DnsMessage.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// The DNS client of stage 1c on a simulated wire. The server responses are frames that the test injects: each one is built with the UDP, IPv4
// and Ethernet encoders around a DNS message that the test writes byte by byte. The one query frame that is checked byte for byte is written out
// with its checksums, which were worked out apart from the encoders. The clock is the fake of the tests, so the timers are moved by the test.
using namespace InterfaceTest;
using TcpIp::DnsCode;
using TcpIp::DnsState;
using TcpIp::DnsStatistics;


namespace {


// The servers of the tests: the primary is addressB, on the link; the secondary is on the link too, with its own MAC address. The address
// 192.168.1.50 is a host that is not a server.
constexpr Ipv4Address primaryAddress = addressB;
constexpr MacAddress primaryMac = macB;
constexpr Ipv4Address secondaryAddress(192, 168, 1, 2);
constexpr MacAddress secondaryMac{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0C } };
constexpr uint16 dnsPort = 53U;
constexpr Ipv4Address answerAddress(93, 184, 216, 34);


// The random values of the client: each resolution takes one for its id and one for its port, in turn, and the sequence repeats.
constexpr std::array<uint32, 8> randomValues = { 0x1234U, 0x0ABCU, 0x5678U, 0x0DEFU, 0x9ABCU, 0x0123U, 0x4567U, 0x89ABU };
std::size_t randomCursor = 0U;


uint32 TestRandom() {
	uint32 value = randomValues[randomCursor % randomValues.size()];
	randomCursor++;
	return value;
}


// The clock of the blocking test. It moves 10 ms on each read, and it delivers the answer of the query once, at 50 ms, when a test asks for it.
uint32 blockingNowMs = 0U;
bool blockingAnswerPending = false;
SimulatedLink* blockingLink = nullptr;


uint32 BlockingNowMs();


inline constexpr auto BuildDnsStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2);
}


inline constexpr auto BuildBlockingStack() {
	return TcpIp::InterfaceBuilder().Clock<&BlockingNowMs>().Udp(2);
}


using DnsStack = TcpIp::Interface<&BuildDnsStack>;
using BlockingStack = TcpIp::Interface<&BuildBlockingStack>;
using Client = TcpIp::DnsClient<DnsStack, 0U, 64U, true>;
using CachedClient = TcpIp::DnsClient<DnsStack, 4U, 64U, true>;
using ShortNameClient = TcpIp::DnsClient<DnsStack, 4U, 10U, true>;
using BlockingClient = TcpIp::DnsClient<BlockingStack, 0U, 64U, true>;


// A DNS message, written field by field. Each method appends its bytes at the end.
class Chunk {
public:
	std::array<uint8, 512> bytes{};
	std::size_t size = 0U;


	void Byte(uint8 value) {
		bytes[size] = value;
		size++;
	}


	void Word(uint16 value) {
		Byte(static_cast<uint8>(value >> 8U));
		Byte(static_cast<uint8>(value & 0xFFU));
	}


	void Long(uint32 value) {
		Word(static_cast<uint16>(value >> 16U));
		Word(static_cast<uint16>(value & 0xFFFFU));
	}


	// A compression pointer to the name at offset (RFC 1035 4.1.4).
	void Pointer(uint16 offset) {
		Word(static_cast<uint16>(0xC000U | offset));
	}


	void Address(Ipv4Address address) {
		for (uint8 index = 0U; index < Ipv4Address::size; index++) {
			Byte(address.bytes[index]);
		}
	}


	// A name written out in labels, without compression.
	void Name(std::string_view dotted) {
		std::size_t labelStart = 0U;
		for (std::size_t index = 0U; index <= dotted.size(); index++) {
			if (index == dotted.size() || dotted[index] == '.') {
				Byte(static_cast<uint8>(index - labelStart));
				for (std::size_t position = labelStart; position < index; position++) {
					Byte(static_cast<uint8>(dotted[position]));
				}

				labelStart = index + 1U;
			}
		}

		Byte(0U);
	}


	void Append(const Chunk& other) {
		for (std::size_t index = 0U; index < other.size; index++) {
			Byte(other.bytes[index]);
		}
	}


	// The header of RFC 1035 4.1.1. It must be the first thing written, so that the question starts at offset 12.
	void Header(uint16 id, uint16 flags, uint16 questions, uint16 answers) {
		Word(id);
		Word(flags);
		Word(questions);
		Word(answers);
		Word(0);
		Word(0);
	}


	// A question of type A in class IN.
	void Question(std::string_view name) {
		Name(name);
		Word(DnsCode::typeA);
		Word(DnsCode::classInternet);
	}


	// A resource record of class IN: its owner, then type, class, TTL, the data length and the data.
	void Record(const Chunk& owner, uint16 type, uint32 timeToLive, const Chunk& data) {
		Append(owner);
		Word(type);
		Word(DnsCode::classInternet);
		Long(timeToLive);
		Word(static_cast<uint16>(data.size));
		Append(data);
	}
};


// The bytes of the UDP datagram, IPv4 packet and Ethernet frame that carry message from sourceAddress to the test's address, and the frame is
// injected into link as if it came from the wire. The frame is addressed to our MAC address.
void InjectDatagram(
	SimulatedLink& link,
	MacAddress sourceMac,
	Ipv4Address sourceAddress,
	uint16 sourcePort,
	uint16 destinationPort,
	const Chunk& message) {
	TcpIp::UdpPacket packet;
	packet.sourcePort = sourcePort;
	packet.destinationPort = destinationPort;
	packet.data = std::span<const uint8>(message.bytes.data(), message.size);
	std::array<uint8, 600> udpBytes{};
	Result<std::size_t> udpBytesSize = packet.Encode(sourceAddress, addressA, udpBytes);

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x0100U;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolUdp;
	datagram.source = sourceAddress;
	datagram.destination = addressA;
	datagram.payload = std::span<const uint8>(udpBytes.data(), udpBytesSize.Value());
	std::array<uint8, 600> ipBytes{};
	Result<std::size_t> ipBytesSize = datagram.Encode(ipBytes);

	TcpIp::EthernetFrame frame;
	frame.destination = macA;
	frame.source = sourceMac;
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = std::span<const uint8>(ipBytes.data(), ipBytesSize.Value());
	std::array<uint8, 600> bytes{};
	Result<std::size_t> frameSize = frame.Encode(bytes);
	static_cast<void>(link.Inject(std::span<const uint8>(bytes.data(), frameSize.Value())));
}


// The last frame that the link sent.
std::span<const uint8> LastSent(const SimulatedLink& link) {
	return link.SentFrame(link.SentCount() - 1U);
}


// The DNS id of a query frame: bytes 42 and 43, after the Ethernet, IPv4 and UDP headers.
uint16 QueryIdOf(std::span<const uint8> frame) {
	return static_cast<uint16>((frame[42] << 8U) | frame[43]);
}


// The source port of a query frame: bytes 34 and 35.
uint16 QueryPortOf(std::span<const uint8> frame) {
	return static_cast<uint16>((frame[34] << 8U) | frame[35]);
}


// The destination address of a frame: bytes 30 to 33, the IPv4 destination.
Ipv4Address DestinationOf(std::span<const uint8> frame) {
	return Ipv4Address(frame[30], frame[31], frame[32], frame[33]);
}


// The answer to a question with one A record of answerAddress, with the name of the question at offset 12.
Chunk AnswerReply(uint16 id, uint16 flags, std::string_view name, uint32 timeToLive) {
	Chunk reply;
	reply.Header(id, flags, 1U, 1U);
	reply.Question(name);
	Chunk owner;
	owner.Pointer(12U);
	Chunk data;
	data.Address(answerAddress);
	reply.Record(owner, DnsCode::typeA, timeToLive, data);
	return reply;
}


// The clock of the blocking test: it moves 10 ms on each read, and it injects the answer of the query once, when the time reaches 50 ms.
uint32 BlockingNowMs() {
	blockingNowMs = blockingNowMs + 10U;
	if (blockingAnswerPending && blockingNowMs >= 50U && blockingLink != nullptr) {
		blockingAnswerPending = false;
		std::span<const uint8> query = LastSent(*blockingLink);
		Chunk reply = AnswerReply(QueryIdOf(query), 0x8180U, "example.com", 300U);
		InjectDatagram(*blockingLink, macB, primaryAddress, dnsPort, QueryPortOf(query), reply);
	}

	return blockingNowMs;
}


// One resolution's world: the simulated link with its client interface, the client with its servers set, and the ARP cache of both servers
// filled, so that a query goes out at once. The gratuitous announcement of the address is frame 0 of the link; the first query is frame 1.
template <typename StackType, typename ClientType>
class Harness {
public:
	SimulatedLink link{ macA };
	StackType stack{ link };
	ClientType dns{ stack, &TestRandom };


	Harness() {
		randomCursor = 0U;
		static_cast<void>(stack.SetAddress(addressA, netmask24, noAddress));
		std::array<uint8, 60> primaryReply = ArpReplyFrame(primaryMac, primaryAddress, macA, addressA);
		std::array<uint8, 60> secondaryReply = ArpReplyFrame(secondaryMac, secondaryAddress, macA, addressA);
		static_cast<void>(link.Inject(primaryReply));
		static_cast<void>(link.Inject(secondaryReply));
		stack.Poll();
		dns.SetServers(primaryAddress, secondaryAddress);
	}


	// One step of the caller's loop: the interface takes its waiting frames, then the client runs its polls.
	void Step() {
		stack.Poll();
		dns.Poll();
	}
};


using ClientHarness = Harness<DnsStack, Client>;


// Sends the query of the last resolution's answer from the primary, to the port and id that the query used.
template <typename HarnessType>
void AnswerLastQuery(HarnessType& harness, const Chunk& reply) {
	std::span<const uint8> query = LastSent(harness.link);
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, QueryPortOf(query), reply);
}


// The full resolution (RFC 1035 4.1): the query frame is byte for byte what the client sends for example.com with the id and port its random
// function gave, and the answer comes back as one A record.
void FullResolutionSendsTheExactQueryAndTakesTheAnswer() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);
	VHAL_CHECK_EQ(harness.link.SentCount(), 2U);

	// The query: Ethernet to the primary's MAC, IPv4 from our address with TTL 64 and DF, UDP from port 51900 to 53 (0xCABC), and the DNS query of
	// id 0x1234. The IPv4 header checksum is 0xB757 and the UDP checksum is 0xCFB4; they were worked out apart from the encoders.
	const std::array<uint8, 71> expected = {
		0x02, 0x00, 0x00, 0x00, 0x00, 0x0B, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A,
		0x08, 0x00, 0x45, 0x00, 0x00, 0x39, 0x00, 0x01, 0x40, 0x00, 0x40, 0x11,
		0xB7, 0x57, 0xC0, 0xA8, 0x01, 0x0A, 0xC0, 0xA8, 0x01, 0x01, 0xCA, 0xBC,
		0x00, 0x35, 0x00, 0x25, 0xCF, 0xB4, 0x12, 0x34, 0x01, 0x00, 0x00, 0x01,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x65, 0x78, 0x61, 0x6D, 0x70,
		0x6C, 0x65, 0x03, 0x63, 0x6F, 0x6D, 0x00, 0x00, 0x01, 0x00, 0x01
	};
	ExpectSent("the query of example.com", harness.link, 1U, expected);

	Chunk reply = AnswerReply(0x1234U, 0x8180U, "example.com", 300U);
	AnswerLastQuery(harness, reply);
	harness.Step();

	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	Result<Ipv4Address> result = harness.dns.GetResult();
	VHAL_CHECK(result.IsOk());
	VHAL_CHECK(result.Value() == answerAddress);
	DnsStatistics statistics = harness.dns.GetStatistics();
	VHAL_CHECK_EQ(statistics.queriesSent, 1U);
	VHAL_CHECK_EQ(statistics.responsesAccepted, 1U);
}


// The responses of RFC 5452 section 3 that the client must not take: each one is counted under its own reason, the resolution goes on, and the
// correct response that follows is accepted. The last one is accepted with its question in capitals, since names compare without case.
void IgnoredResponsesAreCountedAndTheCorrectOneIsAccepted() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	std::span<const uint8> query = LastSent(harness.link);
	uint16 id = QueryIdOf(query);
	uint16 port = QueryPortOf(query);

	// A wrong id.
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, port, AnswerReply(static_cast<uint16>(id + 1U), 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// A wrong source address: a host that is not a server, with the right port and id.
	InjectDatagram(harness.link, macX, addressX, dnsPort, port, AnswerReply(id, 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// A wrong source port: 5353 instead of 53.
	InjectDatagram(harness.link, primaryMac, primaryAddress, 5353U, port, AnswerReply(id, 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// A wrong destination port. The socket never sees it, so it is not counted by the client: the interface answers it with Port Unreachable.
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, static_cast<uint16>(port + 1U), AnswerReply(id, 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// A question that is not ours: example.org.
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, port, AnswerReply(id, 0x8180U, "example.org", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// QR is 0: a query, not a response.
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, port, AnswerReply(id, 0x0180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	// An answer that runs past the message: the record's RDATA is cut short. It is malformed, and it is dropped.
	Chunk cut;
	cut.Header(id, 0x8180U, 1U, 1U);
	cut.Question("example.com");
	Chunk owner;
	owner.Pointer(12U);
	cut.Append(owner);
	cut.Word(DnsCode::typeA);
	cut.Word(DnsCode::classInternet);
	cut.Long(300U);
	cut.Word(4U);
	cut.Byte(93U);
	cut.Byte(184U);
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, port, cut);
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	DnsStatistics ignored = harness.dns.GetStatistics();
	VHAL_CHECK_EQ(ignored.responsesIgnoredWrongId, 1U);
	VHAL_CHECK_EQ(ignored.responsesIgnoredWrongSource, 2U);
	VHAL_CHECK_EQ(ignored.responsesIgnoredQuestion, 1U);
	VHAL_CHECK_EQ(ignored.responsesIgnoredNotResponse, 1U);
	VHAL_CHECK_EQ(ignored.responsesIgnoredMalformed, 1U);
	VHAL_CHECK_EQ(ignored.responsesAccepted, 0U);

	// The correct response, with its question in capitals.
	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, port, AnswerReply(id, 0x8180U, "EXAMPLE.COM", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	Result<Ipv4Address> result = harness.dns.GetResult();
	VHAL_CHECK(result.IsOk());
	VHAL_CHECK(result.Value() == answerAddress);
	VHAL_CHECK_EQ(harness.dns.GetStatistics().responsesAccepted, 1U);
}


// RCODE 3 is NXDOMAIN and gives notFound, and any other RCODE gives serviceUnavailable. Both are counted as failures; NXDOMAIN also in its own counter.
void NxdomainAndServerFailureEndTheResolution() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	std::span<const uint8> query = LastSent(harness.link);
	Chunk nameError;
	nameError.Header(QueryIdOf(query), 0x8183U, 1U, 0U);
	nameError.Question("example.com");
	AnswerLastQuery(harness, nameError);
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsErr());
	VHAL_CHECK_EQ(harness.dns.GetResult().Error(), ResultStatus::notFound);

	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	query = LastSent(harness.link);
	Chunk serverFailure;
	serverFailure.Header(QueryIdOf(query), 0x8182U, 1U, 0U);
	serverFailure.Question("example.com");
	AnswerLastQuery(harness, serverFailure);
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsErr());
	VHAL_CHECK_EQ(harness.dns.GetResult().Error(), ResultStatus::serviceUnavailable);

	DnsStatistics statistics = harness.dns.GetStatistics();
	VHAL_CHECK_EQ(statistics.nxdomain, 1U);
	VHAL_CHECK_EQ(statistics.failures, 2U);
}


// A truncated response (TC set) with no usable A record ends with messageTooLong, since there is no TCP fallback in this stage. A truncated
// response that does carry the A record is used.
void TruncatedResponseWithoutAnAddressEndsWithMessageTooLong() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	Chunk truncated;
	truncated.Header(QueryIdOf(LastSent(harness.link)), 0x8380U, 1U, 0U);
	truncated.Question("example.com");
	AnswerLastQuery(harness, truncated);
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsErr());
	VHAL_CHECK_EQ(harness.dns.GetResult().Error(), ResultStatus::messageTooLong);

	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	AnswerLastQuery(harness, AnswerReply(QueryIdOf(LastSent(harness.link)), 0x8380U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
}


// A CNAME chain of two links inside the response, then the A record of its end (RFC 1034 3.6.2). The owner of the second CNAME is the first
// target, and the A record's owner is the second target.
void CnameChainInsideTheResponseIsFollowed() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("www.example.com"), ResultStatus::ok);
	Chunk reply;
	reply.Header(QueryIdOf(LastSent(harness.link)), 0x8180U, 1U, 3U);
	reply.Question("www.example.com");

	Chunk firstOwner;
	firstOwner.Pointer(12U);
	Chunk firstTarget;
	firstTarget.Name("cdn.example.net");
	reply.Record(firstOwner, DnsCode::typeCname, 3600U, firstTarget);

	Chunk secondOwner;
	secondOwner.Name("cdn.example.net");
	Chunk secondTarget;
	secondTarget.Name("origin.example.net");
	reply.Record(secondOwner, DnsCode::typeCname, 300U, secondTarget);

	Chunk addressOwner;
	addressOwner.Name("origin.example.net");
	Chunk address;
	address.Address(answerAddress);
	reply.Record(addressOwner, DnsCode::typeA, 300U, address);

	AnswerLastQuery(harness, reply);
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
}


// Eight CNAMEs are followed inside one response, and a ninth returns protocolError (the chain limit of DnsClient.h).
void CnameChainIsLimitedToEightLinks() {
	const std::array<std::string_view, 10> names = {
		"c0.example.com", "c1.example.com", "c2.example.com", "c3.example.com", "c4.example.com",
		"c5.example.com", "c6.example.com", "c7.example.com", "c8.example.com", "c9.example.com"
	};

	for (std::size_t links = 8U; links <= 9U; links++) {
		simulatedNowMs = 0U;
		ClientHarness harness;
		VHAL_CHECK_EQ(harness.dns.Start(names[0]), ResultStatus::ok);
		Chunk reply;
		reply.Header(QueryIdOf(LastSent(harness.link)), 0x8180U, 1U, static_cast<uint16>(links + 1U));
		reply.Question(names[0]);
		for (std::size_t link = 0U; link < links; link++) {
			Chunk owner;
			owner.Name(names[link]);
			Chunk target;
			target.Name(names[link + 1U]);
			reply.Record(owner, DnsCode::typeCname, 300U, target);
		}

		Chunk addressOwner;
		addressOwner.Name(names[links]);
		Chunk address;
		address.Address(answerAddress);
		reply.Record(addressOwner, DnsCode::typeA, 300U, address);
		AnswerLastQuery(harness, reply);
		harness.Step();

		VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
		if (links == 8U) {
			VHAL_CHECK(harness.dns.GetResult().IsOk());
		} else {
			VHAL_CHECK(harness.dns.GetResult().IsErr());
			VHAL_CHECK_EQ(harness.dns.GetResult().Error(), ResultStatus::protocolError);
		}
	}
}


// The retransmissions and the timeout (RFC 1035 4.2.1 leaves the timer to the client): the query goes out at 0 s, and again at 1 s, 3 s and 7 s,
// alternating between the primary and the secondary, and the resolution times out at 11 s. Each send has the same id and port. A second Start
// while the resolution runs is busy.
void RetransmissionsAlternateServersAndTheLastWaitTimesOut() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.Start("other.example.com"), ResultStatus::busy);
	VHAL_CHECK_EQ(harness.link.SentCount(), 2U);
	uint16 id = QueryIdOf(LastSent(harness.link));
	uint16 port = QueryPortOf(LastSent(harness.link));
	VHAL_CHECK(DestinationOf(LastSent(harness.link)) == primaryAddress);

	simulatedNowMs = 999U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 2U);

	simulatedNowMs = 1000U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 3U);
	VHAL_CHECK(DestinationOf(LastSent(harness.link)) == secondaryAddress);

	simulatedNowMs = 2999U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 3U);

	simulatedNowMs = 3000U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 4U);
	VHAL_CHECK(DestinationOf(LastSent(harness.link)) == primaryAddress);

	simulatedNowMs = 6999U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 4U);

	simulatedNowMs = 7000U;
	harness.Step();
	VHAL_CHECK_EQ(harness.link.SentCount(), 5U);
	VHAL_CHECK(DestinationOf(LastSent(harness.link)) == secondaryAddress);
	VHAL_CHECK_EQ(QueryIdOf(LastSent(harness.link)), id);
	VHAL_CHECK_EQ(QueryPortOf(LastSent(harness.link)), port);

	simulatedNowMs = 10999U;
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);

	simulatedNowMs = 11000U;
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK_EQ(harness.link.SentCount(), 5U);
	VHAL_CHECK(harness.dns.GetResult().IsErr());
	VHAL_CHECK_EQ(harness.dns.GetResult().Error(), ResultStatus::timeout);

	DnsStatistics statistics = harness.dns.GetStatistics();
	VHAL_CHECK_EQ(statistics.queriesSent, 4U);
	VHAL_CHECK_EQ(statistics.retransmissions, 3U);
	VHAL_CHECK_EQ(statistics.failures, 1U);
}


// The secondary answers its retransmission: the response comes from the server that was sent to, so it is accepted.
void SecondaryAnswerToItsRetransmissionIsAccepted() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	simulatedNowMs = 1000U;
	harness.Step();
	std::span<const uint8> query = LastSent(harness.link);
	VHAL_CHECK(DestinationOf(query) == secondaryAddress);
	InjectDatagram(harness.link, secondaryMac, secondaryAddress, dnsPort, QueryPortOf(query), AnswerReply(QueryIdOf(query), 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
}


// An IPv4 literal resolves at once, with no query, and with no server set. A name with an octet of 256, or with a leading zero, is a name and is
// queried. Without a primary server a name is refused with notReady.
void IpLiteralResolvesWithoutAQuery() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	std::size_t sentBefore = harness.link.SentCount();
	VHAL_CHECK_EQ(harness.dns.Start("192.168.1.77"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	VHAL_CHECK(harness.dns.GetResult().Value() == Ipv4Address(192, 168, 1, 77));
	VHAL_CHECK_EQ(harness.link.SentCount(), sentBefore);

	VHAL_CHECK_EQ(harness.dns.Start("192.168.1.256"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);
	VHAL_CHECK_EQ(harness.link.SentCount(), sentBefore + 1U);

	ClientHarness unset;
	unset.dns.SetServers(Ipv4Address(), std::nullopt);
	VHAL_CHECK_EQ(unset.dns.Start("10.0.0.1"), ResultStatus::ok);
	VHAL_CHECK_EQ(unset.dns.Start("example.com"), ResultStatus::notReady);
}


// The cache (CacheEntries 4): an answer is kept for its TTL. A hit inside the TTL sends no query, and the name is matched without its case.
// After the TTL the name is queried again.
void CacheAnswersInsideTheTtlAndExpiresAfterIt() {
	simulatedNowMs = 0U;
	Harness<DnsStack, CachedClient> harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	AnswerLastQuery(harness, AnswerReply(QueryIdOf(LastSent(harness.link)), 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	std::size_t sentAfterAnswer = harness.link.SentCount();

	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
	VHAL_CHECK_EQ(harness.link.SentCount(), sentAfterAnswer);

	simulatedNowMs = 299999U;
	VHAL_CHECK_EQ(harness.dns.Start("EXAMPLE.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK_EQ(harness.link.SentCount(), sentAfterAnswer);

	simulatedNowMs = 300000U;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::resolving);
	VHAL_CHECK_EQ(harness.link.SentCount(), sentAfterAnswer + 1U);
}


// The TTL is capped at one hour: an answer with a TTL of a day is kept for 3600 s and no longer. A name longer than MaxCachedNameLength bytes
// on the wire is not kept at all.
void CacheCapsTheTtlAtOneHourAndSkipsLongNames() {
	simulatedNowMs = 1000U;
	Harness<DnsStack, CachedClient> capped;
	VHAL_CHECK_EQ(capped.dns.Start("big.example.com"), ResultStatus::ok);
	AnswerLastQuery(capped, AnswerReply(QueryIdOf(LastSent(capped.link)), 0x8180U, "big.example.com", 86400U));
	capped.Step();
	std::size_t sentAfterAnswer = capped.link.SentCount();

	simulatedNowMs = 1000U + 3599999U;
	VHAL_CHECK_EQ(capped.dns.Start("big.example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(capped.link.SentCount(), sentAfterAnswer);

	simulatedNowMs = 1000U + 3600000U;
	VHAL_CHECK_EQ(capped.dns.Start("big.example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(capped.dns.GetState(), DnsState::resolving);
	VHAL_CHECK_EQ(capped.link.SentCount(), sentAfterAnswer + 1U);

	simulatedNowMs = 0U;
	Harness<DnsStack, ShortNameClient> small;
	VHAL_CHECK_EQ(small.dns.Start("a.bc"), ResultStatus::ok);
	AnswerLastQuery(small, AnswerReply(QueryIdOf(LastSent(small.link)), 0x8180U, "a.bc", 300U));
	small.Step();
	std::size_t smallSent = small.link.SentCount();
	VHAL_CHECK_EQ(small.dns.Start("a.bc"), ResultStatus::ok);
	VHAL_CHECK_EQ(small.link.SentCount(), smallSent);

	VHAL_CHECK_EQ(small.dns.Start("www.example.com"), ResultStatus::ok);
	AnswerLastQuery(small, AnswerReply(QueryIdOf(LastSent(small.link)), 0x8180U, "www.example.com", 300U));
	small.Step();
	smallSent = small.link.SentCount();
	VHAL_CHECK_EQ(small.dns.Start("www.example.com"), ResultStatus::ok);
	VHAL_CHECK_EQ(small.dns.GetState(), DnsState::resolving);
	VHAL_CHECK_EQ(small.link.SentCount(), smallSent + 1U);
}


// The blocking form: Resolve polls the interface and the client against the clock, and it returns the address when the answer arrives inside
// the timeout. Without an answer it returns timeout, drops the resolution, and a new Start is accepted. A literal returns at once.
void ResolveBlocksUntilTheAnswerOrTheTimeout() {
	blockingNowMs = 0U;
	blockingAnswerPending = false;
	Harness<BlockingStack, BlockingClient> answered;
	blockingLink = &answered.link;
	blockingNowMs = 0U;
	blockingAnswerPending = true;
	Result<Ipv4Address> result = answered.dns.Resolve("example.com", 1000U);
	VHAL_CHECK(result.IsOk());
	VHAL_CHECK(result.Value() == answerAddress);
	VHAL_CHECK_EQ(answered.dns.GetState(), DnsState::finished);

	blockingNowMs = 0U;
	blockingAnswerPending = false;
	Harness<BlockingStack, BlockingClient> silent;
	blockingLink = &silent.link;
	Result<Ipv4Address> timedOut = silent.dns.Resolve("nothing.example.com", 100U);
	VHAL_CHECK(timedOut.IsErr());
	VHAL_CHECK_EQ(timedOut.Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(silent.dns.GetState(), DnsState::idle);

	Result<Ipv4Address> literal = silent.dns.Resolve("10.1.2.3", 0U);
	VHAL_CHECK(literal.IsOk());
	VHAL_CHECK_EQ(silent.dns.Start("again.example.com"), ResultStatus::ok);
	blockingLink = nullptr;
}


// A cancelled resolution is over: its socket is closed, so the port it used is free again, the state is idle and no result is held, and a
// second cancel does nothing. The first resolution takes id 0x1234 and port 49152 + 0x0ABC, which is 51900.
void CancelEndsTheResolutionAndClosesItsSocket() {
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK(harness.dns.GetState() == DnsState::resolving);
	VHAL_CHECK(harness.stack.OpenUdp(51900U).Error() == ResultStatus::addressAlreadyInUse);

	harness.dns.Cancel();
	VHAL_CHECK(harness.dns.GetState() == DnsState::idle);
	VHAL_CHECK(harness.dns.GetResult().Error() == ResultStatus::notReady);
	Result<TcpIp::UdpSocket> reopened = harness.stack.OpenUdp(51900U);
	VHAL_CHECK(reopened.IsOk());
	VHAL_CHECK_EQ(harness.stack.CloseUdp(reopened.Value()), ResultStatus::ok);

	harness.dns.Cancel();
	VHAL_CHECK(harness.dns.GetState() == DnsState::idle);
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	VHAL_CHECK(harness.dns.GetState() == DnsState::resolving);
}


// The answer to a cancelled query arrives at a port that is closed, so the second resolution does not take it. The second resolution takes id
// 0x5678 and port 49152 + 0x0DEF, and its own answer is the one that finishes it.
void LateAnswerToACancelledQueryIsNotTaken() {
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	uint16 firstId = QueryIdOf(LastSent(harness.link));
	uint16 firstPort = QueryPortOf(LastSent(harness.link));
	harness.dns.Cancel();

	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	uint16 secondId = QueryIdOf(LastSent(harness.link));
	uint16 secondPort = QueryPortOf(LastSent(harness.link));
	VHAL_CHECK(secondId == 0x5678U);
	VHAL_CHECK(secondPort == static_cast<uint16>(49152U + 0x0DEFU));

	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, firstPort, AnswerReply(firstId, 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK(harness.dns.GetState() == DnsState::resolving);

	InjectDatagram(harness.link, primaryMac, primaryAddress, dnsPort, secondPort, AnswerReply(secondId, 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK(harness.dns.GetState() == DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
}


// The sizes of the client: a client with no cache costs nothing for its MaxCachedNameLength, and a cache of four entries costs more.
void CacheEntriesZeroCostsNothing() {
	using NoCacheShortNames = TcpIp::DnsClient<DnsStack, 0U, 10U, true>;
	static_assert(!Client::cacheBuilt);
	static_assert(CachedClient::cacheBuilt);
	VHAL_CHECK_EQ(sizeof(Client), sizeof(NoCacheShortNames));
	VHAL_CHECK(sizeof(CachedClient) > sizeof(Client));
}


}


// Cancel gives up a query in flight only: a resolution that has finished keeps its answer for the caller (DnsClient::Cancel).
void CancelAfterTheAnswerKeepsTheResult() {
	simulatedNowMs = 0U;
	ClientHarness harness;
	VHAL_CHECK_EQ(harness.dns.Start("example.com"), ResultStatus::ok);
	AnswerLastQuery(harness, AnswerReply(QueryIdOf(LastSent(harness.link)), 0x8180U, "example.com", 300U));
	harness.Step();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);

	harness.dns.Cancel();
	VHAL_CHECK_EQ(harness.dns.GetState(), DnsState::finished);
	VHAL_CHECK(harness.dns.GetResult().IsOk());
	VHAL_CHECK(harness.dns.GetResult().Value() == answerAddress);
}


int main() {
	CancelAfterTheAnswerKeepsTheResult();
	FullResolutionSendsTheExactQueryAndTakesTheAnswer();
	IgnoredResponsesAreCountedAndTheCorrectOneIsAccepted();
	NxdomainAndServerFailureEndTheResolution();
	TruncatedResponseWithoutAnAddressEndsWithMessageTooLong();
	CnameChainInsideTheResponseIsFollowed();
	CnameChainIsLimitedToEightLinks();
	RetransmissionsAlternateServersAndTheLastWaitTimesOut();
	SecondaryAnswerToItsRetransmissionIsAccepted();
	IpLiteralResolvesWithoutAQuery();
	CacheAnswersInsideTheTtlAndExpiresAfterIt();
	CacheCapsTheTtlAtOneHourAndSkipsLongNames();
	ResolveBlocksUntilTheAnswerOrTheTimeout();
	CacheEntriesZeroCostsNothing();
	CancelEndsTheResolutionAndClosesItsSocket();
	LateAnswerToACancelledQueryIsNotTaken();
	return VhalCheck::Finish("TestDnsClient");
}
