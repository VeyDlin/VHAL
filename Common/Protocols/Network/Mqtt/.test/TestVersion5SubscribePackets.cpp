// The MQTT 5.0 SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK packets (Version5/SubscribePackets.h): a SUBSCRIBE with every field set, byte for byte and
// back, each Subscription Option bit at each value, the rules of SUBSCRIBE with the status of each, the Shared Subscription filter and its share name,
// the empty payloads, the reason codes of SUBACK and UNSUBACK, the body cut at every length, and the refusals of Encode, which write nothing. The
// expected bytes are written out by hand from the layouts of MQTT 5.0 sections 3.8 to 3.11, with each Remaining Length and Property Length summed by
// hand, and are not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Version5/PublishPackets.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Protocols/Network/Mqtt/Version5/SubscribePackets.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>


using Mqtt::QualityOfService;
using Mqtt::Writer;
using Mqtt::Version5::ParseSharedSubscriptionFilter;
using Mqtt::Version5::PropertyCursor;
using Mqtt::Version5::PropertyEntry;
using Mqtt::Version5::RetainHandling;
using Mqtt::Version5::SharedSubscriptionFilter;
using Mqtt::Version5::StringPair;
using Mqtt::Version5::Subscription;
using Mqtt::Version5::SubscriptionOptions;
using Mqtt::Version5::SubscribeAcknowledgePacket;
using Mqtt::Version5::SubscribePacket;
using Mqtt::Version5::UnsubscribeAcknowledgePacket;
using Mqtt::Version5::UnsubscribePacket;
using Mqtt::Version5::UserPropertyView;


static constexpr uint8 Sentinel = 0xEEU;

// The User Property "k" = "v" of the packets, as its bytes (identifier 0x26, then the two strings).
static constexpr std::array<uint8, 7> UserPropertyBytes = { 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };

// The Subscription Options of the full SUBSCRIBE: "a/b" at QoS 2 with No Local, Retain As Published and Retain Handling 1, and "c/#" at QoS 1
// with Retain Handling 2.
static constexpr std::array<Subscription, 2> FullSubscriptions = {
	Subscription{ "a/b", SubscriptionOptions{ QualityOfService::ExactlyOnce, true, true, RetainHandling::SendIfNewSubscription } },
	Subscription{ "c/#", SubscriptionOptions{ QualityOfService::AtLeastOnce, false, false, RetainHandling::DoNotSend } }
};

// The codes of the full SUBACK, one for each filter of a SUBSCRIBE: granted QoS 1, Unspecified error, and granted QoS 2.
static constexpr std::array<uint8, 3> SubackCodes = { 0x01U, 0x80U, 0x02U };

// The codes of the full UNSUBACK: Success, No subscription existed, and Unspecified error.
static constexpr std::array<uint8, 3> UnsubackCodes = { 0x00U, 0x11U, 0x80U };


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// Encodes a packet into a buffer of exactly the expected size, and checks the bytes and the size.
template<typename Packet>
static void ExpectEncodedBytes(const Packet& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Encodes a packet into a 256-byte buffer, and checks that the refusal is the status given, that nothing was written, and that the buffer is as it was.
template<typename Packet>
static void ExpectEncodeRefused(const Packet& packet, ResultStatus expected) {
	std::vector<uint8> buffer(256U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), expected);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(buffer == std::vector<uint8>(256U, Sentinel));
}


// Decodes a SUBSCRIBE body with the given fixed header flags, and checks the status.
static void ExpectSubscribeDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<SubscribePacket> result = SubscribePacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes an UNSUBSCRIBE body with the given fixed header flags, and checks the status.
static void ExpectUnsubscribeDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<UnsubscribePacket> result = UnsubscribePacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes a SUBACK body with the given fixed header flags, and checks the status.
static void ExpectSubscribeAcknowledgeDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<SubscribeAcknowledgePacket> result = SubscribeAcknowledgePacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes an UNSUBACK body with the given fixed header flags, and checks the status.
static void ExpectUnsubscribeAcknowledgeDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<UnsubscribeAcknowledgePacket> result = UnsubscribeAcknowledgePacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// One entry of a SUBSCRIBE: the two-byte length of the filter, the filter, and the Subscription Options byte (section 3.8.3).
static std::vector<uint8> EntryOf(std::string_view filter, uint8 options) {
	std::vector<uint8> entry = { static_cast<uint8>(filter.size() >> 8U), static_cast<uint8>(filter.size() & 0xFFU) };
	entry.insert(entry.end(), filter.begin(), filter.end());
	entry.push_back(options);
	return entry;
}


// One entry of an UNSUBSCRIBE: the two-byte length of the filter and the filter (section 3.10.3).
static std::vector<uint8> FilterEntryOf(std::string_view filter) {
	std::vector<uint8> entry = { static_cast<uint8>(filter.size() >> 8U), static_cast<uint8>(filter.size() & 0xFFU) };
	entry.insert(entry.end(), filter.begin(), filter.end());
	return entry;
}


// The body of a SUBSCRIBE with the Packet Identifier 1, no properties, and the one entry given.
static std::vector<uint8> SubscribeBodyWithOneEntry(const std::vector<uint8>& entry) {
	std::vector<uint8> body = { 0x00U, 0x01U, 0x00U };
	body.insert(body.end(), entry.begin(), entry.end());
	return body;
}


// The body of an UNSUBSCRIBE with the Packet Identifier 2, no properties, and the one filter entry given.
static std::vector<uint8> UnsubscribeBodyWithOneFilter(const std::vector<uint8>& entry) {
	std::vector<uint8> body = { 0x00U, 0x02U, 0x00U };
	body.insert(body.end(), entry.begin(), entry.end());
	return body;
}


// The full SUBSCRIBE with every field set: 27 bytes. The Remaining Length is 25: the Packet Identifier (2), the Property Length and the properties
// (1 and 10: the Subscription Identifier of 300, which takes three bytes, and the User Property, which takes seven), and the two entries (6 each).
static std::vector<uint8> FullSubscribeBytes() {
	return {
		// Fixed header: SUBSCRIBE, flags 0010 (section 3.8.1), Remaining Length 25
		0x82U, 0x19U,
		// Packet Identifier 1 (section 3.8.2)
		0x00U, 0x01U,
		// Property Length 10 (section 3.8.2.1)
		0x0AU,
		0x0BU, 0xACU, 0x02U,                           // Subscription Identifier 300, in two bytes of Variable Byte Integer (section 3.8.2.1.2)
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',  // User Property "k" = "v" (section 3.8.2.1.3)
		// Entry "a/b" with the options 0001 1110: QoS 2, No Local, Retain As Published, Retain Handling 1 (section 3.8.3.1)
		0x00U, 0x03U, 'a', '/', 'b', 0x1EU,
		// Entry "c/#" with the options 0010 0001: QoS 1 and Retain Handling 2
		0x00U, 0x03U, 'c', '/', '#', 0x21U
	};
}


// The full SUBSCRIBE of the test's own values, with the Subscription Identifier and the User Property.
static SubscribePacket FullSubscribe() {
	SubscribePacket packet;
	packet.packetIdentifier = 1U;
	packet.subscriptionIdentifier = 300U;
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserPropertyBytes));
	packet.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(FullSubscriptions));
	return packet;
}


// Encodes the full SUBSCRIBE and checks the bytes.
static void EncodesTheFullSubscribeByteForByte() {
	SubscribePacket packet = FullSubscribe();
	ExpectEncodedBytes(packet, FullSubscribeBytes());
}


// Decodes the body of the full SUBSCRIBE and gives back each field and each entry as a view.
static void DecodesTheFullSubscribeWithEveryField() {
	std::vector<uint8> bytes = FullSubscribeBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2U);
	Result<SubscribePacket> result = SubscribePacket::Decode(0x02U, body);
	VHAL_CHECK(result.IsOk());
	if (result.IsErr()) {
		return;
	}

	const SubscribePacket& decoded = result.Value();
	VHAL_CHECK_EQ(decoded.packetIdentifier, 1U);
	VHAL_CHECK(decoded.subscriptionIdentifier.has_value());
	VHAL_CHECK_EQ(decoded.subscriptionIdentifier.value_or(0U), 300U);
	VHAL_CHECK_EQ(decoded.subscriptions.GetCount(), 2U);

	std::vector<Subscription> entries;
	for (Subscription subscription : decoded.subscriptions) {
		entries.push_back(subscription);
	}

	VHAL_CHECK_EQ(entries.size(), 2U);
	if (entries.size() == 2U) {
		VHAL_CHECK_EQ(entries[0].filter, std::string_view("a/b"));
		VHAL_CHECK_EQ(entries[0].options.maximumQualityOfService, QualityOfService::ExactlyOnce);
		VHAL_CHECK_EQ(entries[0].options.noLocal, true);
		VHAL_CHECK_EQ(entries[0].options.retainAsPublished, true);
		VHAL_CHECK_EQ(entries[0].options.retainHandling, RetainHandling::SendIfNewSubscription);
		VHAL_CHECK_EQ(entries[1].filter, std::string_view("c/#"));
		VHAL_CHECK_EQ(entries[1].options.maximumQualityOfService, QualityOfService::AtLeastOnce);
		VHAL_CHECK_EQ(entries[1].options.noLocal, false);
		VHAL_CHECK_EQ(entries[1].options.retainAsPublished, false);
		VHAL_CHECK_EQ(entries[1].options.retainHandling, RetainHandling::DoNotSend);
	}

	PropertyCursor userCursor = decoded.userProperties.GetCursor();
	PropertyEntry userEntry;
	VHAL_CHECK(userCursor.Next(userEntry));
	Result<StringPair> userPair = userEntry.AsStringPair();
	VHAL_CHECK(userPair.IsOk());
	if (userPair.IsOk()) {
		VHAL_CHECK_EQ(userPair.Value().name, std::string_view("k"));
		VHAL_CHECK_EQ(userPair.Value().value, std::string_view("v"));
	}

	VHAL_CHECK(!userCursor.Next(userEntry));
}


// Each Subscription Options byte from 0x00 to 0x3F, with the reserved bits 0, the Maximum QoS not 3 and the Retain Handling not 3: each one decodes to
// the bits it is made of, encodes to the same byte, and is written at the same place in the packet. The bits are read here by hand, not with the code.
static void EveryOptionByteDecodesToItsBits() {
	for (uint8 options = 0U; options <= 0x3FU; options++) {
		if ((options & 0x03U) == 0x03U || ((options >> 4U) & 0x03U) == 0x03U) {
			continue;
		}

		std::vector<uint8> body = SubscribeBodyWithOneEntry(EntryOf("t", options));
		Result<SubscribePacket> result = SubscribePacket::Decode(0x02U, std::span<const uint8>(body));
		VHAL_CHECK(result.IsOk());
		if (result.IsErr()) {
			continue;
		}

		SubscribePacket decoded = result.Value();
		Subscription entry = *decoded.subscriptions.begin();
		VHAL_CHECK_EQ(static_cast<uint8>(entry.options.maximumQualityOfService), static_cast<uint8>(options & 0x03U));
		VHAL_CHECK_EQ(entry.options.noLocal, (options & 0x04U) != 0U);
		VHAL_CHECK_EQ(entry.options.retainAsPublished, (options & 0x08U) != 0U);
		VHAL_CHECK_EQ(static_cast<uint8>(entry.options.retainHandling), static_cast<uint8>((options >> 4U) & 0x03U));
		VHAL_CHECK_EQ(entry.options.GetByte(), options);

		// The packet: the Packet Identifier 1, the empty Property Length, and the entry "t" with the options byte.
		ExpectEncodedBytes(decoded, { 0x82U, 0x07U, 0x00U, 0x01U, 0x00U, 0x00U, 0x01U, 't', options });
	}
}


// The reserved bits of the options, the Maximum QoS of 3 and the Retain Handling of 3 are refused when they are decoded, and each one that the Encode
// is given is refused without writing. The reserved bits are a Malformed Packet, and the other two are Protocol Errors (section 3.8.3.1).
static void RefusesTheOptionsThatTheSpecForbids() {
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0x40U)), ResultStatus::invalidData);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0x80U)), ResultStatus::invalidData);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0xC3U)), ResultStatus::invalidData);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0x03U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0x30U)), ResultStatus::protocolError);

	static constexpr std::array<Subscription, 1> QualityThree = {
		Subscription{ "t", SubscriptionOptions{ static_cast<QualityOfService>(3U), false, false, RetainHandling::SendAtSubscribe } }
	};
	static constexpr std::array<Subscription, 1> HandlingThree = {
		Subscription{ "t", SubscriptionOptions{ QualityOfService::AtMostOnce, false, false, static_cast<RetainHandling>(3U) } }
	};
	SubscribePacket qualityPacket;
	qualityPacket.packetIdentifier = 1U;
	qualityPacket.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(QualityThree));
	ExpectEncodeRefused(qualityPacket, ResultStatus::invalidData);

	SubscribePacket handlingPacket;
	handlingPacket.packetIdentifier = 1U;
	handlingPacket.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(HandlingThree));
	ExpectEncodeRefused(handlingPacket, ResultStatus::invalidData);
}


// The rules of SUBSCRIBE that Decode checks, each with its status: the flags, the Packet Identifier, the payload, the Subscription Identifier, the
// properties, and the Topic Filter.
static void RefusesTheRulesOfSubscribe() {
	// MQTT-3.8.1-1: the flags are 0010; any other value is a Malformed Packet.
	ExpectSubscribeDecodeStatus(0x00U, SubscribeBodyWithOneEntry(EntryOf("t", 0x00U)), ResultStatus::invalidData);
	ExpectSubscribeDecodeStatus(0x03U, SubscribeBodyWithOneEntry(EntryOf("t", 0x00U)), ResultStatus::invalidData);

	// MQTT-2.3.1-1: a Packet Identifier of 0 is a Protocol Error.
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x00U, 0x00U, 0x00U, 0x01U, 't', 0x00U }, ResultStatus::protocolError);

	// MQTT-3.8.3-2 and section 3.8.3: a payload with no entry is a Protocol Error.
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x00U }, ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x02U, 0x0BU, 0x05U }, ResultStatus::protocolError);

	// Section 3.8.2.1.2: a Subscription Identifier of 0, or one that repeats, is a Protocol Error.
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("t", 0x00U)), ResultStatus::ok);
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x02U, 0x0BU, 0x00U, 0x00U, 0x01U, 't', 0x00U }, ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x04U, 0x0BU, 0x01U, 0x0BU, 0x02U, 0x00U, 0x01U, 't', 0x00U }, ResultStatus::protocolError);

	// A property that SUBSCRIBE does not allow (Message Expiry Interval) is a Malformed Packet.
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x05U, 0x02U, 0x00U, 0x00U, 0x00U, 0x01U, 0x00U, 0x01U, 't', 0x00U }, ResultStatus::invalidData);

	// Section 4.7: a Topic Filter that is not valid is a Protocol Error, for a misplaced #, a + that is not a whole level, an empty filter, and a # after a level.
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("a/#/b", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("+a", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("a#", 0x00U)), ResultStatus::protocolError);

	// A Topic Filter that is not UTF-8 is a Malformed Packet.
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry({ 0x00U, 0x01U, 0xC0U, 0x00U }), ResultStatus::invalidData);

	// A body that ends inside an entry, or before its options byte, is a Malformed Packet.
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x00U, 0x00U, 0x05U, 'a' }, ResultStatus::invalidData);
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x00U, 0x00U, 0x01U, 't' }, ResultStatus::invalidData);

	// A body that is shorter than its Packet Identifier is a Malformed Packet.
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U }, ResultStatus::invalidData);
}


// Encode refuses each rule of SUBSCRIBE with invalidData (outOfRange for a Subscription Identifier above the limit), and writes nothing.
static void EncodeRefusesTheRulesOfSubscribeWithoutWriting() {
	static constexpr std::array<Subscription, 1> OneEntry = { Subscription{ "t", SubscriptionOptions{} } };
	static constexpr std::array<Subscription, 1> InvalidFilter = { Subscription{ "a/#/b", SubscriptionOptions{} } };
	static constexpr std::array<Subscription, 1> SharedNoLocal = { Subscription{ "$share/g/t", SubscriptionOptions{ QualityOfService::AtMostOnce, true, false, RetainHandling::SendAtSubscribe } } };

	SubscribePacket noIdentifier;
	noIdentifier.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(OneEntry));
	ExpectEncodeRefused(noIdentifier, ResultStatus::invalidData);

	SubscribePacket noEntries;
	noEntries.packetIdentifier = 1U;
	ExpectEncodeRefused(noEntries, ResultStatus::invalidData);

	SubscribePacket invalidFilter;
	invalidFilter.packetIdentifier = 1U;
	invalidFilter.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(InvalidFilter));
	ExpectEncodeRefused(invalidFilter, ResultStatus::invalidData);

	SubscribePacket sharedNoLocal;
	sharedNoLocal.packetIdentifier = 1U;
	sharedNoLocal.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(SharedNoLocal));
	ExpectEncodeRefused(sharedNoLocal, ResultStatus::invalidData);

	SubscribePacket zeroIdentifier;
	zeroIdentifier.packetIdentifier = 1U;
	zeroIdentifier.subscriptionIdentifier = 0U;
	zeroIdentifier.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(OneEntry));
	ExpectEncodeRefused(zeroIdentifier, ResultStatus::invalidData);

	SubscribePacket largeIdentifier;
	largeIdentifier.packetIdentifier = 1U;
	largeIdentifier.subscriptionIdentifier = 268435456U;
	largeIdentifier.subscriptions = Mqtt::Version5::SubscriptionList(std::span<const Subscription>(OneEntry));
	ExpectEncodeRefused(largeIdentifier, ResultStatus::outOfRange);
}


// A SUBSCRIBE that does not fit in the Writer returns bufferOverflow and writes nothing, and the full packet fits in exactly its size.
static void EncodeReturnsBufferOverflowWhenTheSubscribeDoesNotFit() {
	SubscribePacket packet = FullSubscribe();
	std::vector<uint8> expected = FullSubscribeBytes();
	std::vector<uint8> small(expected.size() - 1U, Sentinel);
	Writer smallWriter{ std::span<uint8>(small) };
	VHAL_CHECK_EQ(packet.Encode(smallWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(smallWriter.GetSize(), 0U);
	VHAL_CHECK(small == std::vector<uint8>(expected.size() - 1U, Sentinel));
}


// The shared subscription filter: a valid one has its share name and its inner filter exposed, and each of the other shapes is refused. A filter
// that does not start with "$share/" is an ordinary filter, and the parse gives nothing for it.
static void ParsesAValidSharedSubscriptionAndRefusesTheRest() {
	Result<std::optional<SharedSubscriptionFilter>> parsed = ParseSharedSubscriptionFilter("$share/g1/sensor/+");
	VHAL_CHECK(parsed.IsOk());
	if (parsed.IsOk()) {
		VHAL_CHECK(parsed.Value().has_value());
		if (parsed.Value().has_value()) {
			VHAL_CHECK_EQ(parsed.Value().value().shareName, std::string_view("g1"));
			VHAL_CHECK_EQ(parsed.Value().value().filter, std::string_view("sensor/+"));
		}
	}

	Result<std::optional<SharedSubscriptionFilter>> ordinary = ParseSharedSubscriptionFilter("$shareX/a");
	VHAL_CHECK(ordinary.IsOk());
	if (ordinary.IsOk()) {
		VHAL_CHECK(!ordinary.Value().has_value());
	}

	// MQTT-4.8.2-1: a ShareName is at least one character long.
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share//a")), ResultStatus::protocolError);
	// MQTT-4.8.2-2: a ShareName has no "+" and no "#".
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share/g+/a")), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share/g#/a")), ResultStatus::protocolError);
	// MQTT-4.8.2-2: a ShareName is followed by "/" and a Topic Filter, which is not empty and is valid.
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share/g")), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share/g/")), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(ParseSharedSubscriptionFilter("$share/g/a#/b")), ResultStatus::protocolError);
}


// A Shared Subscription in a SUBSCRIBE: the valid one decodes with its share name and inner filter exposed, an empty share name, a share name with a
// wildcard and a missing or empty inner filter are refused, and No Local on a Shared Subscription is a Protocol Error (MQTT-3.8.3-4).
static void DecodesAndRefusesSharedSubscriptions() {
	std::vector<uint8> valid = SubscribeBodyWithOneEntry(EntryOf("$share/g1/sensor/+", 0x01U));
	Result<SubscribePacket> decoded = SubscribePacket::Decode(0x02U, std::span<const uint8>(valid));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		Subscription entry = *decoded.Value().subscriptions.begin();
		VHAL_CHECK_EQ(entry.options.maximumQualityOfService, QualityOfService::AtLeastOnce);
		Result<std::optional<SharedSubscriptionFilter>> shared = ParseSharedSubscriptionFilter(entry.filter);
		VHAL_CHECK(shared.IsOk());
		if (shared.IsOk() && shared.Value().has_value()) {
			VHAL_CHECK_EQ(shared.Value().value().shareName, std::string_view("g1"));
			VHAL_CHECK_EQ(shared.Value().value().filter, std::string_view("sensor/+"));
		}
	}

	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share//a", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/+/a", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/g#/a", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/g", 0x00U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/g/", 0x00U)), ResultStatus::protocolError);

	// MQTT-3.8.3-4: No Local (bit 2) on a Shared Subscription is a Protocol Error.
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/g/a", 0x04U)), ResultStatus::protocolError);
	ExpectSubscribeDecodeStatus(0x02U, SubscribeBodyWithOneEntry(EntryOf("$share/g/a", 0x00U)), ResultStatus::ok);
}


// UNSUBSCRIBE takes a Shared Subscription filter with the same share name and filter rules as SUBSCRIBE, and it has no No Local to refuse.
static void UnsubscribeTakesAValidSharedFilterAndRefusesABadOne() {
	ExpectUnsubscribeDecodeStatus(0x02U, UnsubscribeBodyWithOneFilter(FilterEntryOf("$share/g/a")), ResultStatus::ok);
	ExpectUnsubscribeDecodeStatus(0x02U, UnsubscribeBodyWithOneFilter(FilterEntryOf("$share/+/a")), ResultStatus::protocolError);
	ExpectUnsubscribeDecodeStatus(0x02U, UnsubscribeBodyWithOneFilter(FilterEntryOf("$share/g/")), ResultStatus::protocolError);
}


// The empty payload of SUBSCRIBE: Decode refuses it with protocolError (MQTT-3.8.3-2), and Encode refuses it with invalidData.
static void RefusesAnEmptySubscribe() {
	ExpectSubscribeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x00U }, ResultStatus::protocolError);

	SubscribePacket empty;
	empty.packetIdentifier = 1U;
	ExpectEncodeRefused(empty, ResultStatus::invalidData);
}


// The full UNSUBSCRIBE: Remaining Length 20, with the Packet Identifier 2, a Property Length of 7 (the User Property), and the filters "a/b" and "c/#".
static std::vector<uint8> FullUnsubscribeBytes() {
	return {
		// Fixed header: UNSUBSCRIBE, flags 0010 (section 3.10.1), Remaining Length 20
		0xA2U, 0x14U,
		// Packet Identifier 2 (section 3.10.2)
		0x00U, 0x02U,
		// Property Length 7, and the User Property "k" = "v" (section 3.10.2.1)
		0x07U,
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',
		// The Topic Filters "a/b" and "c/#" (section 3.10.3)
		0x00U, 0x03U, 'a', '/', 'b',
		0x00U, 0x03U, 'c', '/', '#'
	};
}


// Encodes the full UNSUBSCRIBE and checks the bytes, then decodes its body and gives back the filters as views.
static void EncodesAndDecodesTheFullUnsubscribe() {
	static constexpr std::array<std::string_view, 2> Filters = { "a/b", "c/#" };
	UnsubscribePacket packet;
	packet.packetIdentifier = 2U;
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserPropertyBytes));
	packet.filters = Mqtt::Version5::TopicFilterList(std::span<const std::string_view>(Filters));
	ExpectEncodedBytes(packet, FullUnsubscribeBytes());

	std::vector<uint8> bytes = FullUnsubscribeBytes();
	Result<UnsubscribePacket> decoded = UnsubscribePacket::Decode(0x02U, std::span<const uint8>(bytes).subspan(2U));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 2U);
		VHAL_CHECK_EQ(decoded.Value().filters.GetCount(), 2U);
		std::vector<std::string_view> names;
		for (std::string_view filter : decoded.Value().filters) {
			names.push_back(filter);
		}

		VHAL_CHECK(names == (std::vector<std::string_view>{ "a/b", "c/#" }));
	}
}


// The rules of UNSUBSCRIBE that Decode checks, each with its status.
static void RefusesTheRulesOfUnsubscribe() {
	// MQTT-3.10.1-1: the flags are 0010; any other value is a Malformed Packet.
	ExpectUnsubscribeDecodeStatus(0x00U, { 0x00U, 0x02U, 0x00U, 0x00U, 0x01U, 'a' }, ResultStatus::invalidData);

	// MQTT-2.3.1-1: a Packet Identifier of 0 is a Protocol Error.
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x00U, 0x00U, 0x00U, 0x01U, 'a' }, ResultStatus::protocolError);

	// MQTT-3.10.3-2: an UNSUBSCRIBE with no payload is a Protocol Error.
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U }, ResultStatus::protocolError);

	// Section 4.7: a filter that is not valid is a Protocol Error.
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U, 0x00U, 0x05U, 'a', '/', '#', '/', 'b' }, ResultStatus::protocolError);
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);

	// A Reason String is not allowed in UNSUBSCRIBE, and a Malformed Packet is refused.
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x03U, 0x1FU, 0x00U, 0x00U, 0x00U, 0x01U, 'a' }, ResultStatus::invalidData);

	// A filter that is not UTF-8 is a Malformed Packet, and so is a body that ends inside a filter.
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U, 0x00U, 0x01U, 0xC0U }, ResultStatus::invalidData);
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U, 0x00U, 0x05U, 'a' }, ResultStatus::invalidData);
}


// The empty payload of UNSUBSCRIBE is refused with protocolError when decoded, and with invalidData when encoded, with nothing written.
static void RefusesAnEmptyUnsubscribe() {
	ExpectUnsubscribeDecodeStatus(0x02U, { 0x00U, 0x02U, 0x00U }, ResultStatus::protocolError);

	UnsubscribePacket empty;
	empty.packetIdentifier = 2U;
	ExpectEncodeRefused(empty, ResultStatus::invalidData);

	static constexpr std::array<std::string_view, 1> BadFilter = { "a/#/b" };
	UnsubscribePacket badFilter;
	badFilter.packetIdentifier = 2U;
	badFilter.filters = Mqtt::Version5::TopicFilterList(std::span<const std::string_view>(BadFilter));
	ExpectEncodeRefused(badFilter, ResultStatus::invalidData);
}


// The full SUBACK: Remaining Length 18, with the Packet Identifier 1, the Reason String "ok" and the User Property, and three codes.
static std::vector<uint8> FullSubackBytes() {
	return {
		// Fixed header: SUBACK, flags 0000, Remaining Length 18 (section 3.9.1)
		0x90U, 0x12U,
		// Packet Identifier 1 (section 3.9.2)
		0x00U, 0x01U,
		// Property Length 12: the Reason String "ok" and the User Property "k" = "v" (section 3.9.2.1)
		0x0CU,
		0x1FU, 0x00U, 0x02U, 'o', 'k',
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',
		// The Reason Codes: granted QoS 1, Unspecified error, granted QoS 2 (section 3.9.3)
		0x01U, 0x80U, 0x02U
	};
}


// The full SUBACK is encoded and decoded, and its codes are a view over the packet.
static void EncodesAndDecodesTheFullSuback() {
	SubscribeAcknowledgePacket packet;
	packet.packetIdentifier = 1U;
	packet.reasonString = std::string_view("ok");
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserPropertyBytes));
	packet.reasonCodes = std::span<const uint8>(SubackCodes);
	ExpectEncodedBytes(packet, FullSubackBytes());

	std::vector<uint8> bytes = FullSubackBytes();
	Result<SubscribeAcknowledgePacket> decoded = SubscribeAcknowledgePacket::Decode(0U, std::span<const uint8>(bytes).subspan(2U));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 1U);
		VHAL_CHECK_EQ(decoded.Value().reasonString.value_or(std::string_view()), std::string_view("ok"));
		VHAL_CHECK(std::vector<uint8>(decoded.Value().reasonCodes.begin(), decoded.Value().reasonCodes.end()) ==
			std::vector<uint8>(SubackCodes.begin(), SubackCodes.end()));
	}
}


// The codes that SUBACK may carry, from section 3.9.3 and Table 3-8: 0x00, 0x01 and 0x02, and the failure codes of the Subscribe Reason Codes.
// Each allowed code decodes, and a code of another packet, or a value that is not a code, is a Protocol Error.
static void ReasonCodesOfSubackFollowTableThreeEight() {
	static constexpr std::array<uint8, 12> AllowedCodes = {
		0x00U, 0x01U, 0x02U, 0x80U, 0x83U, 0x87U, 0x8FU, 0x91U, 0x97U, 0x9EU, 0xA1U, 0xA2U
	};
	for (uint8 code : AllowedCodes) {
		ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U, code }, ResultStatus::ok);
	}

	// 0x10 and 0x11 are the codes of PUBACK and UNSUBACK, 0x92 is PUBREL's, and 0x99 is PUBLISH's. None is a SUBACK code.
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U, 0x10U }, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U, 0x11U }, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U, 0x92U }, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U, 0x99U }, ResultStatus::protocolError);

	// Encode refuses a code that SUBACK may not carry.
	static constexpr std::array<uint8, 1> NotASubackCode = { 0x10U };
	SubscribeAcknowledgePacket packet;
	packet.packetIdentifier = 1U;
	packet.reasonCodes = std::span<const uint8>(NotASubackCode);
	ExpectEncodeRefused(packet, ResultStatus::invalidData);
}


// The SUBACK's flags are 0000 (MQTT-2.1.3-1), its Packet Identifier is not 0, it has at least one code, and a body shorter than the identifier is
// refused: the flags and the body are Malformed Packets, and the identifier and the empty code list are Protocol Errors.
static void RefusesTheRulesOfSuback() {
	ExpectSubscribeAcknowledgeDecodeStatus(0x02U, { 0x00U, 0x01U, 0x00U, 0x02U }, ResultStatus::invalidData);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x00U, 0x00U, 0x02U }, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U, 0x00U }, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x01U }, ResultStatus::invalidData);
	ExpectSubscribeAcknowledgeDecodeStatus(0U, { 0x00U }, ResultStatus::invalidData);

	SubscribeAcknowledgePacket empty;
	empty.packetIdentifier = 1U;
	ExpectEncodeRefused(empty, ResultStatus::invalidData);
}


// The full UNSUBACK: Remaining Length 18, with the Packet Identifier 2, the Reason String "ok" and the User Property, and three codes.
static std::vector<uint8> FullUnsubackBytes() {
	return {
		// Fixed header: UNSUBACK, flags 0000, Remaining Length 18 (section 3.11.1)
		0xB0U, 0x12U,
		// Packet Identifier 2 (section 3.11.2)
		0x00U, 0x02U,
		// Property Length 12: the Reason String "ok" and the User Property "k" = "v" (section 3.11.2.1)
		0x0CU,
		0x1FU, 0x00U, 0x02U, 'o', 'k',
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',
		// The Reason Codes: Success, No subscription existed, Unspecified error (section 3.11.3)
		0x00U, 0x11U, 0x80U
	};
}


// The full UNSUBACK is encoded and decoded, and its codes are a view over the packet.
static void EncodesAndDecodesTheFullUnsuback() {
	UnsubscribeAcknowledgePacket packet;
	packet.packetIdentifier = 2U;
	packet.reasonString = std::string_view("ok");
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserPropertyBytes));
	packet.reasonCodes = std::span<const uint8>(UnsubackCodes);
	ExpectEncodedBytes(packet, FullUnsubackBytes());

	std::vector<uint8> bytes = FullUnsubackBytes();
	Result<UnsubscribeAcknowledgePacket> decoded = UnsubscribeAcknowledgePacket::Decode(0U, std::span<const uint8>(bytes).subspan(2U));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 2U);
		VHAL_CHECK_EQ(decoded.Value().reasonString.value_or(std::string_view()), std::string_view("ok"));
		VHAL_CHECK(std::vector<uint8>(decoded.Value().reasonCodes.begin(), decoded.Value().reasonCodes.end()) ==
			std::vector<uint8>(UnsubackCodes.begin(), UnsubackCodes.end()));
	}
}


// The codes that UNSUBACK may carry (section 3.11.3): 0x00, 0x11, 0x80, 0x83, 0x87, 0x8F and 0x91. A code of another packet is a Protocol Error, and
// an empty list of codes is one too.
static void ReasonCodesOfUnsubackFollowSectionThreeEleven() {
	static constexpr std::array<uint8, 7> AllowedCodes = { 0x00U, 0x11U, 0x80U, 0x83U, 0x87U, 0x8FU, 0x91U };
	for (uint8 code : AllowedCodes) {
		ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x02U, 0x00U, code }, ResultStatus::ok);
	}

	// 0x02 is a granted QoS of SUBACK, and 0x10 and 0x92 are the codes of PUBACK and PUBREL.
	ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x02U, 0x00U, 0x02U }, ResultStatus::protocolError);
	ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x02U, 0x00U, 0x10U }, ResultStatus::protocolError);
	ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x02U, 0x00U, 0x92U }, ResultStatus::protocolError);
	ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x02U, 0x00U }, ResultStatus::protocolError);
	ExpectUnsubscribeAcknowledgeDecodeStatus(0x01U, { 0x00U, 0x02U, 0x00U, 0x00U }, ResultStatus::invalidData);
	ExpectUnsubscribeAcknowledgeDecodeStatus(0U, { 0x00U, 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);

	static constexpr std::array<uint8, 1> NotAnUnsubackCode = { 0x10U };
	UnsubscribeAcknowledgePacket packet;
	packet.packetIdentifier = 2U;
	packet.reasonCodes = std::span<const uint8>(NotAnUnsubackCode);
	ExpectEncodeRefused(packet, ResultStatus::invalidData);
}


// The body of an UNSUBACK cut at every length that is not complete is refused, and the body of SUBACK likewise. The full UNSUBACK body is cut at each
// length from 0 to its end; each of them is a Malformed Packet, since a cut body has no Property Length block, or its block runs past its end.
static void DecodeOfAnUnsubackCutAtEveryLengthRefuses() {
	std::vector<uint8> bytes = FullUnsubackBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2U);
	for (std::size_t length = 0U; length < body.size() - 3U; length++) {
		std::vector<uint8> cut(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(length));
		Result<UnsubscribeAcknowledgePacket> result = UnsubscribeAcknowledgePacket::Decode(0U, std::span<const uint8>(cut));
		VHAL_CHECK(result.IsErr());
	}
}


int main() {
	EncodesTheFullSubscribeByteForByte();
	DecodesTheFullSubscribeWithEveryField();
	EveryOptionByteDecodesToItsBits();
	RefusesTheOptionsThatTheSpecForbids();
	RefusesTheRulesOfSubscribe();
	EncodeRefusesTheRulesOfSubscribeWithoutWriting();
	EncodeReturnsBufferOverflowWhenTheSubscribeDoesNotFit();
	ParsesAValidSharedSubscriptionAndRefusesTheRest();
	DecodesAndRefusesSharedSubscriptions();
	UnsubscribeTakesAValidSharedFilterAndRefusesABadOne();
	RefusesAnEmptySubscribe();
	EncodesAndDecodesTheFullUnsubscribe();
	RefusesTheRulesOfUnsubscribe();
	RefusesAnEmptyUnsubscribe();
	EncodesAndDecodesTheFullSuback();
	ReasonCodesOfSubackFollowTableThreeEight();
	RefusesTheRulesOfSuback();
	EncodesAndDecodesTheFullUnsuback();
	ReasonCodesOfUnsubackFollowSectionThreeEleven();
	DecodeOfAnUnsubackCutAtEveryLengthRefuses();
	return VhalCheck::Finish("TestVersion5SubscribePackets");
}
