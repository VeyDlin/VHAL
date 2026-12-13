#pragma once
// The SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK packets of MQTT 5.0 (sections 3.8 to 3.11), the Subscription Options of section 3.8.3.1, and the
// Shared Subscription Topic Filter of section 4.8.2. Each packet has GetRemainingLength, Encode and Decode, as PublishPackets.h does: Encode checks
// the packet first and writes nothing when a check or the room in the Writer fails, and Decode takes the flags of the fixed header and the body.
// A list of entries that Decode read is a view over the body, and Decode checks every entry before it builds the list, so iterating the list cannot
// fail. A list to send is a view over the caller's array.
//
// The errors follow section 4.13 and the terminology of section 1.2, as PublishPackets.h says. The flags of SUBSCRIBE, UNSUBSCRIBE and of the
// acknowledgements are reserved, and a value other than the one given is a Malformed Packet (MQTT-3.8.1-1, MQTT-3.10.1-1, MQTT-2.1.3-1), invalidData.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Protocols/Network/Mqtt/Version5/PublishPackets.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt::Version5 {


// The fixed header flags of SUBSCRIBE and UNSUBSCRIBE, which are 0010 (MQTT 5.0 sections 3.8.1 and 3.10.1).
inline constexpr uint8 SubscribeFlags = 0x02U;
inline constexpr uint8 UnsubscribeFlags = 0x02U;

// The bits of the Subscription Options byte (MQTT 5.0 section 3.8.3.1): the Maximum QoS in bits 1 and 0, No Local in bit 2, Retain As Published in
// bit 3, and Retain Handling in bits 5 and 4. Bits 7 and 6 are reserved and must be 0 (MQTT-3.8.3-5).
inline constexpr uint8 SubscriptionMaximumQualityOfServiceMask = 0x03U;
inline constexpr uint8 SubscriptionNoLocalFlag = 0x04U;
inline constexpr uint8 SubscriptionRetainAsPublishedFlag = 0x08U;
inline constexpr uint8 SubscriptionRetainHandlingMask = 0x30U;
inline constexpr uint8 SubscriptionRetainHandlingShift = 4U;
inline constexpr uint8 SubscriptionReservedMask = 0xC0U;

// The prefix that marks a Shared Subscription Topic Filter (MQTT 5.0 section 4.8.2).
inline constexpr std::string_view SharedSubscriptionPrefix = "$share/";


// The Retain Handling values of the Subscription Options (MQTT 5.0 section 3.8.3.1). The value 3 is a Protocol Error.
enum class RetainHandling : uint8 {
	SendAtSubscribe = 0,
	SendIfNewSubscription = 1,
	DoNotSend = 2
};


// The Subscription Options of one entry of a SUBSCRIBE (MQTT 5.0 section 3.8.3.1). FromByte reads the byte without checking it, so a caller that
// reads a byte from the wire checks the reserved bits, the QoS and the Retain Handling first, as SubscribePacket::Decode does.
struct SubscriptionOptions {
	QualityOfService maximumQualityOfService = QualityOfService::AtMostOnce;
	bool noLocal = false;
	bool retainAsPublished = false;
	RetainHandling retainHandling = RetainHandling::SendAtSubscribe;


	// The options byte: the Maximum QoS, No Local, Retain As Published and Retain Handling in their bits. The fields must be valid, which the packets check.
	uint8 GetByte() const {
		uint8 value = static_cast<uint8>(maximumQualityOfService);
		if (noLocal) {
			value = static_cast<uint8>(value | SubscriptionNoLocalFlag);
		}

		if (retainAsPublished) {
			value = static_cast<uint8>(value | SubscriptionRetainAsPublishedFlag);
		}

		uint8 retainHandlingValue = static_cast<uint8>(retainHandling);
		return static_cast<uint8>(value | static_cast<uint8>(retainHandlingValue << SubscriptionRetainHandlingShift));
	}


	// The fields of an options byte, read without a check.
	static SubscriptionOptions FromByte(uint8 value) {
		SubscriptionOptions options;
		options.maximumQualityOfService = static_cast<QualityOfService>(value & SubscriptionMaximumQualityOfServiceMask);
		options.noLocal = (value & SubscriptionNoLocalFlag) != 0U;
		options.retainAsPublished = (value & SubscriptionRetainAsPublishedFlag) != 0U;
		options.retainHandling = static_cast<RetainHandling>((value & SubscriptionRetainHandlingMask) >> SubscriptionRetainHandlingShift);
		return options;
	}
};


// The Topic Filter and the Subscription Options of one entry of a SUBSCRIBE (MQTT 5.0 section 3.8.3). The filter is a view, so the bytes it
// points to must outlive the struct.
struct Subscription {
	std::string_view filter;
	SubscriptionOptions options;
};


// The parts of a Shared Subscription Topic Filter, $share/{ShareName}/{filter} (MQTT 5.0 section 4.8.2). Both are views into the filter.
struct SharedSubscriptionFilter {
	std::string_view shareName;
	std::string_view filter;
};


// The ShareName and the filter of a Topic Filter that starts with "$share/". A filter that does not start with it is an ordinary filter, and the
// result holds nothing. A filter that does start with it has a ShareName of at least one character with no "/", "+" or "#" (MQTT-4.8.2-1 and
// MQTT-4.8.2-2), then a "/" and a valid Topic Filter (section 4.7). Any other shape is a Protocol Error, which is protocolError. The parts are
// views into the filter given.
inline Result<std::optional<SharedSubscriptionFilter>> ParseSharedSubscriptionFilter(std::string_view topicFilter) {
	std::string_view prefix = SharedSubscriptionPrefix;
	// Built from data() and not with substr, as Topic.h does: with -fno-exceptions, substr links abort.
	if (topicFilter.size() < prefix.size() || std::string_view(topicFilter.data(), prefix.size()) != prefix) {
		return std::optional<SharedSubscriptionFilter>{};
	}

	std::string_view rest(topicFilter.data() + prefix.size(), topicFilter.size() - prefix.size());
	std::size_t slash = rest.find('/');
	if (slash == std::string_view::npos) {
		return ResultStatus::protocolError;
	}

	std::string_view shareName(rest.data(), slash);
	std::string_view filter(rest.data() + slash + 1U, rest.size() - slash - 1U);
	if (shareName.empty() || shareName.find_first_of("+#") != std::string_view::npos) {
		return ResultStatus::protocolError;
	}

	if (!Topic::IsValidFilter(filter)) {
		return ResultStatus::protocolError;
	}

	return std::optional<SharedSubscriptionFilter>{ SharedSubscriptionFilter{ shareName, filter } };
}


// True when a Topic Filter of a SUBSCRIBE or an UNSUBSCRIBE is one the packet may carry. An ordinary filter must be a valid Topic Filter. A
// Shared Subscription must have a valid form (ParseSharedSubscriptionFilter), and it may not have No Local set (MQTT-3.8.3-4), which only a
// SUBSCRIBE carries. UNSUBSCRIBE has no options, so its entries pass noLocal as false.
inline bool IsSubscriptionAllowed(const Subscription& subscription) {
	Result<std::optional<SharedSubscriptionFilter>> shared = ParseSharedSubscriptionFilter(subscription.filter);
	if (shared.IsErr()) {
		return false;
	}

	if (shared.Value().has_value()) {
		return !subscription.options.noLocal;
	}

	return Topic::IsValidFilter(subscription.filter);
}


// The entries of a SUBSCRIBE, read from the encoded bytes or given as a list to send. The bytes of each entry are its two-byte length, its
// Topic Filter, and its Subscription Options byte (MQTT 5.0 section 3.8.3). A decoded list is checked by Decode, so iterating it cannot fail.
class SubscriptionList {
public:
	// The input iterator of the list. It yields each entry by value, so a range-for works for a list to send and for a decoded one.
	class Iterator {
	public:
		using iterator_concept = std::input_iterator_tag;
		using iterator_category = std::input_iterator_tag;
		using value_type = Subscription;
		using difference_type = std::ptrdiff_t;
		using reference = Subscription;


	private:
		std::span<const Subscription> items;
		std::span<const uint8> entries;
		std::size_t index = 0U;
		bool decoded = false;


	public:
		Iterator() = default;


		Iterator(const SubscriptionList& list, std::size_t startIndex) : items(list.subscriptions), entries(list.encodedEntries), index(startIndex), decoded(list.decoded) {
		}


		Subscription operator*() const {
			if (!decoded) {
				return items[index];
			}

			std::string_view filter = ReadEncodedTopicFilter(entries);
			uint8 optionsByte = entries[GetEncodedEntrySize(entries) - 1U];
			return Subscription{ filter, SubscriptionOptions::FromByte(optionsByte) };
		}


		Iterator& operator++() {
			index++;
			if (decoded) {
				entries = entries.subspan(GetEncodedEntrySize(entries));
			}

			return *this;
		}


		void operator++(int) {
			++(*this);
		}


		bool operator==(const Iterator& other) const {
			return index == other.index;
		}
	};


private:
	friend struct SubscribePacket;

	std::span<const Subscription> subscriptions;
	std::span<const uint8> encodedEntries;
	std::size_t count = 0U;
	bool decoded = false;


public:
	// An empty list. A SUBSCRIBE with no entries is refused by Encode and by Decode.
	SubscriptionList() = default;


	// A list to send, a view over the caller's array. The list is not copied.
	explicit SubscriptionList(std::span<const Subscription> subscriptionsToSend) : subscriptions(subscriptionsToSend), count(subscriptionsToSend.size()) {
	}


	// The number of entries: the size of the caller's array, or the number that Decode read.
	std::size_t GetCount() const {
		return count;
	}


	Iterator begin() const {
		return Iterator{ *this, 0U };
	}


	Iterator end() const {
		return Iterator{ *this, count };
	}


private:
	SubscriptionList(std::span<const uint8> entries, std::size_t entryCount) : encodedEntries(entries), count(entryCount), decoded(true) {
	}


	// The bytes of one encoded entry: the two-byte length, the filter, and the options byte.
	static std::size_t GetEncodedEntrySize(std::span<const uint8> entries) {
		return 2U + ReadEncodedTopicFilter(entries).size() + 1U;
	}


	// The bytes of the filter at the start of an encoded entry, after its two-byte length. Decode has checked the entry.
	static std::string_view ReadEncodedTopicFilter(std::span<const uint8> entries) {
		std::size_t length = (static_cast<std::size_t>(entries[0]) << 8U) | static_cast<std::size_t>(entries[1]);
		return std::string_view(reinterpret_cast<const char*>(entries.data() + 2U), length);
	}
};


// The Topic Filters of an UNSUBSCRIBE, read from the encoded bytes or given as a list to send. Each entry is a two-byte length and a Topic Filter,
// with no options byte, so the iterator yields a string_view.
class TopicFilterList {
public:
	// The input iterator of the list. It yields each filter by value, so a range-for works for a list to send and for a decoded one.
	class Iterator {
	public:
		using iterator_concept = std::input_iterator_tag;
		using iterator_category = std::input_iterator_tag;
		using value_type = std::string_view;
		using difference_type = std::ptrdiff_t;
		using reference = std::string_view;


	private:
		std::span<const std::string_view> items;
		std::span<const uint8> entries;
		std::size_t index = 0U;
		bool decoded = false;


	public:
		Iterator() = default;


		Iterator(const TopicFilterList& list, std::size_t startIndex) : items(list.filters), entries(list.encodedEntries), index(startIndex), decoded(list.decoded) {
		}


		std::string_view operator*() const {
			if (!decoded) {
				return items[index];
			}

			return ReadEncodedTopicFilter(entries);
		}


		Iterator& operator++() {
			index++;
			if (decoded) {
				entries = entries.subspan(GetEncodedEntrySize(entries));
			}

			return *this;
		}


		void operator++(int) {
			++(*this);
		}


		bool operator==(const Iterator& other) const {
			return index == other.index;
		}
	};


private:
	friend struct UnsubscribePacket;

	std::span<const std::string_view> filters;
	std::span<const uint8> encodedEntries;
	std::size_t count = 0U;
	bool decoded = false;


public:
	// An empty list. An UNSUBSCRIBE with no filters is refused by Encode and by Decode.
	TopicFilterList() = default;


	// A list to send, a view over the caller's array. The list is not copied.
	explicit TopicFilterList(std::span<const std::string_view> filtersToSend) : filters(filtersToSend), count(filtersToSend.size()) {
	}


	// The number of filters: the size of the caller's array, or the number that Decode read.
	std::size_t GetCount() const {
		return count;
	}


	Iterator begin() const {
		return Iterator{ *this, 0U };
	}


	Iterator end() const {
		return Iterator{ *this, count };
	}


private:
	TopicFilterList(std::span<const uint8> entries, std::size_t entryCount) : encodedEntries(entries), count(entryCount), decoded(true) {
	}


	static std::size_t GetEncodedEntrySize(std::span<const uint8> entries) {
		return 2U + ReadEncodedTopicFilter(entries).size();
	}


	static std::string_view ReadEncodedTopicFilter(std::span<const uint8> entries) {
		std::size_t length = (static_cast<std::size_t>(entries[0]) << 8U) | static_cast<std::size_t>(entries[1]);
		return std::string_view(reinterpret_cast<const char*>(entries.data() + 2U), length);
	}
};


// The SUBSCRIBE packet, which the client sends to create or change subscriptions (MQTT 5.0 section 3.8). Its properties are the Subscription
// Identifier, which is at most one (section 3.8.2.1.2), and the User Properties. The payload is the list of entries, and it has at least one.
struct SubscribePacket {
	uint16 packetIdentifier = 0U;
	// 1 to 268,435,455 (section 3.8.2.1.2). Zero is refused, and the property may not repeat.
	std::optional<uint32> subscriptionIdentifier;
	UserPropertyView userProperties;
	// The User Properties to send, as name and value pairs, written after userProperties in their order (MQTT 5.0 section 3.8.2.1.3).
	std::span<const StringPair> userPropertyPairs;
	SubscriptionList subscriptions;


	// The Remaining Length: the Packet Identifier, the Property Length and the properties, then each entry. A check that fails returns invalidData,
	// and a length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = PacketIdentifierLength + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		for (Subscription subscription : subscriptions) {
			length += 3U + subscription.filter.size();
		}

		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the buffer; the
	// other refusals are those of GetRemainingLength.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Subscribe, SubscribeFlags, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteProperties(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (Subscription subscription : subscriptions) {
			status = writer.WriteString(subscription.filter);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = writer.WriteByte(subscription.options.GetByte());
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the body of a SUBSCRIBE. The flags must be 0010 (MQTT-3.8.1-1, invalidData otherwise), and the Packet Identifier must not be 0 (MQTT-2.3.1-1).
	// The rules of each entry, with the reason of each:
	//   a reserved bit of the options byte is set, a Malformed Packet (MQTT-3.8.3-5), invalidData;
	//   the Maximum QoS is 3 (section 3.8.3.1), a Protocol Error, and so is a Retain Handling of 3 (section 3.8.3.1);
	//   No Local on a Shared Subscription is a Protocol Error (MQTT-3.8.3-4);
	//   a Topic Filter that is not valid, or a Shared Subscription with a bad ShareName or filter, is a Protocol Error (section 4.7 and section 4.8.2);
	//   a payload with no entry is a Protocol Error (MQTT-3.8.3-2), and so is a Subscription Identifier of 0 or one that repeats (section 2.2.2.2).
	// A body that ends inside an entry returns invalidData, and so does a property that is not allowed in SUBSCRIBE.
	static Result<SubscribePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != SubscribeFlags) {
			return ResultStatus::invalidData;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Subscribe), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		std::span<const uint8> entries = body.last(reader.GetRemaining());
		std::size_t count = 0U;
		while (reader.GetRemaining() > 0U) {
			Result<std::string_view> filter = reader.ReadString();
			if (filter.IsErr()) {
				return ResultStatus::invalidData;
			}

			Result<uint8> optionsByte = reader.ReadByte();
			if (optionsByte.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT-3.8.3-5: the reserved bits are 0, and a Malformed Packet is refused.
			if ((optionsByte.Value() & SubscriptionReservedMask) != 0U) {
				return ResultStatus::invalidData;
			}

			// Section 3.8.3.1: a Maximum QoS of 3 is a Protocol Error.
			if ((optionsByte.Value() & SubscriptionMaximumQualityOfServiceMask) > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
				return ResultStatus::protocolError;
			}

			// Section 3.8.3.1: a Retain Handling of 3 is a Protocol Error.
			uint8 retainHandlingValue = static_cast<uint8>((optionsByte.Value() & SubscriptionRetainHandlingMask) >> SubscriptionRetainHandlingShift);
			if (retainHandlingValue > static_cast<uint8>(RetainHandling::DoNotSend)) {
				return ResultStatus::protocolError;
			}

			Subscription subscription{ filter.Value(), SubscriptionOptions::FromByte(optionsByte.Value()) };
			if (!IsSubscriptionAllowed(subscription)) {
				return ResultStatus::protocolError;
			}

			count++;
		}

		// MQTT-3.8.3-2: the payload has at least one Topic Filter and Subscription Options pair.
		if (count == 0U) {
			return ResultStatus::protocolError;
		}

		PropertyReader readProperties = properties.Value();
		SubscribePacket packet;
		packet.packetIdentifier = identifier.Value();
		std::optional<PropertyEntry> identifierEntry = readProperties.Find(PropertyIdentifier::SubscriptionIdentifier);
		if (identifierEntry.has_value()) {
			Result<uint32> value = identifierEntry->AsVariableByteInteger();
			if (value.IsErr()) {
				return ResultStatus::invalidData;
			}

			packet.subscriptionIdentifier = value.Value();
		}

		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		packet.subscriptions = SubscriptionList(entries, count);
		return packet;
	}


private:
	// The checks of the fields that the packet does not allow. Each one returns invalidData, and nothing is written.
	ResultStatus CheckFields() const {
		// MQTT-2.3.1-1: the Packet Identifier is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT-3.8.3-2: the payload has at least one entry.
		if (subscriptions.GetCount() == 0U) {
			return ResultStatus::invalidData;
		}

		// Section 3.8.2.1.2: a Subscription Identifier is 1 to 268,435,455.
		if (subscriptionIdentifier.has_value()) {
			if (*subscriptionIdentifier == 0U) {
				return ResultStatus::invalidData;
			}

			if (*subscriptionIdentifier > MaxVariableByteInteger) {
				return ResultStatus::outOfRange;
			}
		}

		if (!AreStringPairsValid(userPropertyPairs)) {
			return ResultStatus::invalidData;
		}

		for (Subscription subscription : subscriptions) {
			// Section 3.8.3.1: the Maximum QoS and the Retain Handling are not 3, and the reserved bits are 0.
			if (static_cast<uint8>(subscription.options.maximumQualityOfService) > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
				return ResultStatus::invalidData;
			}

			if (static_cast<uint8>(subscription.options.retainHandling) > static_cast<uint8>(RetainHandling::DoNotSend)) {
				return ResultStatus::invalidData;
			}

			if (!IsSubscriptionAllowed(subscription)) {
				return ResultStatus::invalidData;
			}

			// MQTT-3.8.3-1: the Topic Filter is a UTF-8 string of at most 65535 bytes.
			if (subscription.filter.size() > MaxStringBytes) {
				return ResultStatus::invalidData;
			}
		}

		return ResultStatus::ok;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = userProperties.GetSize();
		size += GetStringPairsSize(userPropertyPairs);
		if (subscriptionIdentifier.has_value()) {
			size += PropertyWriter::GetVariableByteIntegerSize(*subscriptionIdentifier);
		}

		return size;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (subscriptionIdentifier.has_value()) {
			status = properties.WriteVariableByteInteger(PropertyIdentifier::SubscriptionIdentifier, *subscriptionIdentifier);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		status = userProperties.Write(properties);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WriteStringPairs(properties, userPropertyPairs);
	}
};


// The SUBACK packet, the server's answer to a SUBSCRIBE (MQTT 5.0 section 3.9). It carries the Packet Identifier, the Reason String and the User
// Properties, and then one Reason Code for each Topic Filter, in the order of the SUBSCRIBE (section 3.9.3). The codes are the bytes of the payload,
// each the value of a ReasonCode that SUBACK may carry (section 3.9.3, Table 3-8), so a decoded SUBACK points into the packet.
struct SubscribeAcknowledgePacket {
	uint16 packetIdentifier = 0U;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;
	std::span<const uint8> reasonCodes;


	// The Remaining Length: the Packet Identifier, the Property Length and the properties, then one byte for each Reason Code.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = PacketIdentifierLength + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize + reasonCodes.size();
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the buffer.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::SubscribeAcknowledge, 0U, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteProperties(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBytes(reasonCodes);
	}


	// Reads the body of a SUBACK. The flags must be 0000 (MQTT-2.1.3-1, invalidData otherwise), and the Packet Identifier must not be 0 (MQTT-2.3.1-7).
	// The payload has a Reason Code for each Topic Filter, so at least one (MQTT-3.8.3-2), and each must be one that SUBACK may carry, or it is a
	// Protocol Error (section 3.9.3, MQTT-3.9.3-2).
	static Result<SubscribeAcknowledgePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::invalidData;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::SubscribeAcknowledge), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		std::span<const uint8> codes = body.last(reader.GetRemaining());
		if (codes.empty()) {
			return ResultStatus::protocolError;
		}

		for (uint8 code : codes) {
			if (!IsReasonCodeAllowed(code, PacketType::SubscribeAcknowledge)) {
				return ResultStatus::protocolError;
			}
		}

		PropertyReader readProperties = properties.Value();
		SubscribeAcknowledgePacket packet;
		packet.packetIdentifier = identifier.Value();
		packet.reasonString = readProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		packet.reasonCodes = codes;
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		// MQTT-2.3.1-7: the Packet Identifier is that of a SUBSCRIBE, which is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		if (reasonCodes.empty()) {
			return ResultStatus::invalidData;
		}

		for (uint8 code : reasonCodes) {
			if (!IsReasonCodeAllowed(code, PacketType::SubscribeAcknowledge)) {
				return ResultStatus::invalidData;
			}
		}

		if (reasonString.has_value() && !IsValidString(*reasonString)) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = userProperties.GetSize();
		if (reasonString.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*reasonString);
		}

		return size;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return userProperties.Write(properties);
	}
};


// The UNSUBSCRIBE packet, which the client sends to remove subscriptions (MQTT 5.0 section 3.10). Its properties are the User Properties only, and
// its payload is a list of Topic Filters with at least one (MQTT-3.10.3-2). A Shared Subscription filter is valid by the same rules as in SUBSCRIBE.
struct UnsubscribePacket {
	uint16 packetIdentifier = 0U;
	UserPropertyView userProperties;
	TopicFilterList filters;


	// The Remaining Length: the Packet Identifier, the Property Length and the User Properties, then each filter with its two-byte length. A check that
	// fails returns invalidData, and a length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = userProperties.GetSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = PacketIdentifierLength + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		for (std::string_view filter : filters) {
			length += 2U + filter.size();
		}

		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the buffer.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Unsubscribe, UnsubscribeFlags, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteProperties(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::string_view filter : filters) {
			status = writer.WriteString(filter);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the body of an UNSUBSCRIBE. The flags must be 0010 (MQTT-3.10.1-1, invalidData otherwise), and the Packet Identifier must not be 0 (MQTT-2.3.1-1).
	// A payload with no filter is a Protocol Error (MQTT-3.10.3-2), and a filter that is not valid is a Protocol Error (section 4.7 and section 4.8.2).
	// A property that is not allowed in UNSUBSCRIBE is a Malformed Packet.
	static Result<UnsubscribePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != UnsubscribeFlags) {
			return ResultStatus::invalidData;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Unsubscribe), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		std::span<const uint8> entries = body.last(reader.GetRemaining());
		std::size_t count = 0U;
		while (reader.GetRemaining() > 0U) {
			Result<std::string_view> filter = reader.ReadString();
			if (filter.IsErr()) {
				return ResultStatus::invalidData;
			}

			Subscription subscription{ filter.Value(), SubscriptionOptions{} };
			if (!IsSubscriptionAllowed(subscription)) {
				return ResultStatus::protocolError;
			}

			count++;
		}

		// MQTT-3.10.3-2: the payload has at least one Topic Filter.
		if (count == 0U) {
			return ResultStatus::protocolError;
		}

		PropertyReader readProperties = properties.Value();
		UnsubscribePacket packet;
		packet.packetIdentifier = identifier.Value();
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		packet.filters = TopicFilterList(entries, count);
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		// MQTT-2.3.1-1: the Packet Identifier is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT-3.10.3-2: the payload has at least one Topic Filter.
		if (filters.GetCount() == 0U) {
			return ResultStatus::invalidData;
		}

		for (std::string_view filter : filters) {
			Subscription subscription{ filter, SubscriptionOptions{} };
			if (!IsSubscriptionAllowed(subscription)) {
				return ResultStatus::invalidData;
			}

			if (filter.size() > MaxStringBytes) {
				return ResultStatus::invalidData;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(userProperties.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		return userProperties.Write(properties);
	}
};


// The UNSUBACK packet, the server's answer to an UNSUBSCRIBE (MQTT 5.0 section 3.11). It carries the Packet Identifier, the Reason String and the
// User Properties, and then one Reason Code for each Topic Filter, in the order of the UNSUBSCRIBE (section 3.11.3). The codes are bytes, each the value
// of a ReasonCode that UNSUBACK may carry, and a decoded UNSUBACK points into the packet.
struct UnsubscribeAcknowledgePacket {
	uint16 packetIdentifier = 0U;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;
	std::span<const uint8> reasonCodes;


	// The Remaining Length: the Packet Identifier, the Property Length and the properties, then one byte for each Reason Code.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = PacketIdentifierLength + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize + reasonCodes.size();
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the buffer.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::UnsubscribeAcknowledge, 0U, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteProperties(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBytes(reasonCodes);
	}


	// Reads the body of an UNSUBACK. The flags must be 0000 (MQTT-2.1.3-1, invalidData otherwise), and the Packet Identifier must not be 0 (MQTT-2.3.1-7).
	// The payload has a Reason Code for each filter of the UNSUBSCRIBE, so at least one, and each must be one that UNSUBACK may carry (section 3.11.3),
	// or it is a Protocol Error.
	static Result<UnsubscribeAcknowledgePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::invalidData;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::UnsubscribeAcknowledge), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		std::span<const uint8> codes = body.last(reader.GetRemaining());
		if (codes.empty()) {
			return ResultStatus::protocolError;
		}

		for (uint8 code : codes) {
			if (!IsReasonCodeAllowed(code, PacketType::UnsubscribeAcknowledge)) {
				return ResultStatus::protocolError;
			}
		}

		PropertyReader readProperties = properties.Value();
		UnsubscribeAcknowledgePacket packet;
		packet.packetIdentifier = identifier.Value();
		packet.reasonString = readProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		packet.reasonCodes = codes;
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		// MQTT-2.3.1-7: the Packet Identifier is that of an UNSUBSCRIBE, which is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		if (reasonCodes.empty()) {
			return ResultStatus::invalidData;
		}

		for (uint8 code : reasonCodes) {
			if (!IsReasonCodeAllowed(code, PacketType::UnsubscribeAcknowledge)) {
				return ResultStatus::invalidData;
			}
		}

		if (reasonString.has_value() && !IsValidString(*reasonString)) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = userProperties.GetSize();
		if (reasonString.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*reasonString);
		}

		return size;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return userProperties.Write(properties);
	}
};


}
