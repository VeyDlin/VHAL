#pragma once
// The SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK packets of MQTT 3.1.1 (sections 3.8 to 3.11), with the rules of those sections that MUST
// hold, and the Packet Identifier rule of section 2.3.1 that they share. A SUBSCRIBE and an UNSUBSCRIBE carry a list of Topic Filters. A list
// that Decode read is a view over the body it was given: Decode checks every entry before it builds the list, so iterating the list cannot
// fail. A list to send is a view over the caller's array. One list type covers both, so a broker can encode a packet it received. The return
// codes of a SUBACK are the bytes of its payload, so a decoded SUBACK points into the packet. Each packet has GetRemainingLength, Encode and
// Decode, and they follow ConnectPacket.h: Encode checks the packet before it writes, and writes nothing when a check or the room in the
// Writer fails. Decode takes the flags of the fixed header and the body. A body that does not have the layout of its packet returns
// invalidData, and a body that parses but breaks a MUST returns protocolError. Every method takes a ProtocolVersion, and Version5 returns
// notSupported until MQTT 5.0 is added.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <iterator>
#include <span>
#include <string_view>


namespace Mqtt {


// The fixed header flags of SUBSCRIBE and UNSUBSCRIBE, which are 0010 (MQTT 3.1.1 section 3.8.1 and 3.10.1).
inline constexpr uint8 SubscribeFlags = 0x02U;
inline constexpr uint8 UnsubscribeFlags = 0x02U;

// The Packet Identifier of every packet of this file: two bytes, most significant first (MQTT 3.1.1 section 2.3.1).
inline constexpr uint32 PacketIdentifierLength = 2U;

// The bits of the Requested QoS byte that are reserved and must be 0 (MQTT 3.1.1 section 3.8.3, MQTT-3.8.3-4). The lowest two bits hold the QoS.
inline constexpr uint8 RequestedQualityReservedMask = 0xFCU;


// The return codes of a SUBACK, one for each Topic Filter (MQTT 3.1.1 section 3.9.3, Figure 3.26). Every other value is reserved and must
// not be used (MQTT-3.9.3-2).
enum class SubscribeReturnCode : uint8 {
	MaximumQualityOfServiceZero = 0x00,
	MaximumQualityOfServiceOne = 0x01,
	MaximumQualityOfServiceTwo = 0x02,
	Failure = 0x80
};


// The Topic Filter and the Requested QoS of one entry of a SUBSCRIBE (MQTT 3.1.1 section 3.8.3). The filter is a view, so the bytes it points
// to must outlive the struct.
struct Subscription {
	std::string_view filter;
	QualityOfService quality;
};


// The bytes of a Topic Filter at the start of an encoded entry, after its two-byte length (MQTT 3.1.1 section 3.8.3 and 3.10.3). The caller
// has checked the entry, so the filter is a valid one.
inline std::string_view ReadEncodedTopicFilter(std::span<const uint8> entries) {
	std::size_t length = (static_cast<std::size_t>(entries[0]) << 8U) | static_cast<std::size_t>(entries[1]);
	return std::string_view(reinterpret_cast<const char*>(entries.data() + 2U), length);
}


// The Topic Filter / Requested QoS pairs of a SUBSCRIBE. To send, the list is a view over the caller's array, and Encode refuses an entry
// that is not valid. Decode builds the list over the entries of the body, after it has checked each one, and then iterating the list cannot
// fail. The entries are read in place, so iteration copies no string.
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
			return Subscription{ filter, static_cast<QualityOfService>(entries[GetEncodedEntrySize(entries) - 1U]) };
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
	// The entries of a decoded list: the bytes after the Packet Identifier, and the number of them that Decode checked.
	SubscriptionList(std::span<const uint8> entries, std::size_t entryCount) : encodedEntries(entries), count(entryCount), decoded(true) {
	}


	// The bytes one encoded entry takes: the two-byte length, the filter, and the Requested QoS byte.
	static std::size_t GetEncodedEntrySize(std::span<const uint8> entries) {
		return 2U + ReadEncodedTopicFilter(entries).size() + 1U;
	}
};


// The Topic Filter list of an UNSUBSCRIBE (MQTT 3.1.1 section 3.10.3). It has the same two forms as SubscriptionList, but each entry is a
// Topic Filter with no Requested QoS byte, so it yields a string_view.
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


	// The bytes one encoded entry takes: the two-byte length and the filter.
	static std::size_t GetEncodedEntrySize(std::span<const uint8> entries) {
		return 2U + ReadEncodedTopicFilter(entries).size();
	}
};


// The SUBSCRIBE packet, which the client sends to create one or more subscriptions (MQTT 3.1.1 section 3.8). Encode writes the fixed header,
// the Packet Identifier and the list. The Packet Identifier must not be 0, the list must have at least one entry, and each Topic Filter must be
// valid with a Requested QoS of 0, 1 or 2 with its reserved bits 0.
struct SubscribePacket {
	uint16 packetIdentifier = 0U;
	SubscriptionList subscriptions;


	// The Remaining Length: the Packet Identifier, then each filter with its two-byte length and its Requested QoS byte. A check that fails
	// returns invalidData, and a length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return CheckAndMeasureBody();
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the
	// buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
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

		for (Subscription subscription : subscriptions) {
			status = writer.WriteString(subscription.filter);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = writer.WriteByte(static_cast<uint8>(subscription.quality));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the body of a SUBSCRIBE, as Decode does, except that the Topic Filter rules of MQTT 4.7.1 and 4.7.3 are not checked. A filter
	// that is not valid is returned in the list, and the caller refuses it: a server answers it with the failure return code of that
	// filter (MQTT 3.1.1 section 3.8.4, MQTT-3.8.4-5), and does not close the connection. The string rules (MQTT 1.5.3) are still checked,
	// since a filter that is not a UTF-8 string with no U+0000 is not a string at all. A body with no filter returns protocolError.
	static Result<SubscribePacket> DecodeFiltersUnchecked(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != SubscribeFlags) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		std::span<const uint8> entries = body.subspan(PacketIdentifierLength);
		std::size_t count = 0U;
		while (reader.GetRemaining() > 0U) {
			Result<std::string_view> filter = reader.ReadString();
			if (filter.IsErr()) {
				return ResultStatus::invalidData;
			}

			Result<uint8> requestedQuality = reader.ReadByte();
			if (requestedQuality.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT 3.8.3, MQTT-3.8.3-4: the upper six bits of the Requested QoS are reserved and must be 0.
			if ((requestedQuality.Value() & RequestedQualityReservedMask) != 0U) {
				return ResultStatus::protocolError;
			}

			// MQTT 3.8.3, MQTT-3.8.3-4: the QoS must be 0, 1 or 2.
			if (requestedQuality.Value() > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
				return ResultStatus::protocolError;
			}

			count++;
		}

		// MQTT 3.8.3, MQTT-3.8.3-3: the payload has at least one Topic Filter / QoS pair.
		if (count == 0U) {
			return ResultStatus::protocolError;
		}

		return SubscribePacket{ identifier.Value(), SubscriptionList(entries, count) };
	}


	// Reads the body of a SUBSCRIBE, as a client's peer must send it. The flags must be 0010 (MQTT 3.8.1, MQTT-3.8.1-1), and the Packet
	// Identifier must not be 0 (MQTT 2.3.1, MQTT-2.3.1-1). Each filter is a UTF-8 string (MQTT 3.8.3, MQTT-3.8.3-1) and a valid Topic Filter
	// (MQTT 4.7.1 and 4.7.3), which is a protocolError when it is not. Each Requested QoS byte has its reserved bits at 0 and is 0, 1 or 2
	// (MQTT 3.8.3, MQTT-3.8.3-4). A body with no filter returns protocolError (MQTT 3.8.3, MQTT-3.8.3-3). A body that ends inside an entry, or
	// is shorter than its Packet Identifier, returns invalidData. The list is a view over the body.
	static Result<SubscribePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		Result<SubscribePacket> decoded = DecodeFiltersUnchecked(version, flags, body);
		if (decoded.IsErr()) {
			return decoded;
		}

		for (Subscription subscription : decoded.Value().subscriptions) {
			// MQTT 4.7.1 and 4.7.3: a Topic Filter is at least one character, and its wildcards are placed as the spec gives.
			if (!Topic::IsValidFilter(subscription.filter)) {
				return ResultStatus::protocolError;
			}
		}

		return decoded;
	}


private:
	// The Remaining Length of the body, after the checks of the fields. Each check that the spec does not allow is made here, so that
	// Encode writes nothing for a packet that breaks one.
	Result<uint32> CheckAndMeasureBody() const {
		// MQTT 2.3.1, MQTT-2.3.1-1: the Packet Identifier of a SUBSCRIBE is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.8.3, MQTT-3.8.3-3: the payload has at least one Topic Filter / QoS pair.
		if (subscriptions.GetCount() == 0U) {
			return ResultStatus::invalidData;
		}

		std::size_t length = PacketIdentifierLength;
		for (Subscription subscription : subscriptions) {
			// MQTT 4.7.1 and 4.7.3: a Topic Filter is valid.
			if (!Topic::IsValidFilter(subscription.filter)) {
				return ResultStatus::invalidData;
			}

			// MQTT 3.8.3, MQTT-3.8.3-4: the QoS must be 0, 1 or 2.
			if (static_cast<uint8>(subscription.quality) > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
				return ResultStatus::invalidData;
			}

			// The two-byte length, the filter, and the Requested QoS byte.
			length += 3U + subscription.filter.size();
			if (length > MaxVariableByteInteger) {
				return ResultStatus::outOfRange;
			}
		}

		return static_cast<uint32>(length);
	}
};


// The SUBACK packet, the server's answer to a SUBSCRIBE (MQTT 3.1.1 section 3.9). The return codes are one byte each, in the order of the
// Topic Filters of the SUBSCRIBE, and they are the bytes of the payload, so a decoded SUBACK points into the packet. The codes are the
// values of SubscribeReturnCode.
struct SubscribeAcknowledgePacket {
	uint16 packetIdentifier = 0U;
	std::span<const uint8> returnCodes;


	// The Remaining Length: the Packet Identifier, then one byte per return code. A code that is not one of the four allowed values returns
	// invalidData (MQTT 3.9.3, MQTT-3.9.3-2).
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return CheckAndMeasureBody();
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the
	// buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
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

		return writer.WriteBytes(returnCodes);
	}


	// Reads the body of a SUBACK. The flags must be 0000 (MQTT 2.2.2, Table 2.2), and the Packet Identifier must not be 0 (MQTT 2.3.1,
	// MQTT-2.3.1-7). The body must have at least one return code (MQTT 3.8.4, MQTT-3.8.4-5), and each code must be one of the four allowed
	// values (MQTT 3.9.3, MQTT-3.9.3-2). A body shorter than its Packet Identifier returns invalidData, and a body with no return code, or a
	// code that is not allowed, returns protocolError. The codes are a view over the body.
	static Result<SubscribeAcknowledgePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		std::span<const uint8> codes = body.subspan(PacketIdentifierLength);

		// MQTT 3.8.4, MQTT-3.8.4-5: the SUBACK has a return code for each Topic Filter, and a SUBSCRIBE has at least one.
		if (codes.empty()) {
			return ResultStatus::protocolError;
		}

		for (uint8 code : codes) {
			// MQTT 3.9.3, MQTT-3.9.3-2: the other values are reserved and must not be used.
			if (!IsValidReturnCode(code)) {
				return ResultStatus::protocolError;
			}
		}

		return SubscribeAcknowledgePacket{ identifier.Value(), codes };
	}


private:
	// The Remaining Length of the body, after the checks of the fields.
	Result<uint32> CheckAndMeasureBody() const {
		// MQTT 2.3.1, MQTT-2.3.1-7: a SUBACK carries the Packet Identifier of a SUBSCRIBE, which is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.8.4, MQTT-3.8.4-5: the SUBACK has a return code for each Topic Filter, and a SUBSCRIBE has at least one.
		if (returnCodes.empty()) {
			return ResultStatus::invalidData;
		}

		for (uint8 code : returnCodes) {
			// MQTT 3.9.3, MQTT-3.9.3-2: the other values are reserved and must not be used.
			if (!IsValidReturnCode(code)) {
				return ResultStatus::invalidData;
			}
		}

		std::size_t length = PacketIdentifierLength + returnCodes.size();
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	static bool IsValidReturnCode(uint8 code) {
		return code == static_cast<uint8>(SubscribeReturnCode::MaximumQualityOfServiceZero) ||
			code == static_cast<uint8>(SubscribeReturnCode::MaximumQualityOfServiceOne) ||
			code == static_cast<uint8>(SubscribeReturnCode::MaximumQualityOfServiceTwo) ||
			code == static_cast<uint8>(SubscribeReturnCode::Failure);
	}
};


// The UNSUBSCRIBE packet, which the client sends to remove subscriptions (MQTT 3.1.1 section 3.10). Its rules are those of SUBSCRIBE, except
// that each entry is a Topic Filter with no Requested QoS byte.
struct UnsubscribePacket {
	uint16 packetIdentifier = 0U;
	TopicFilterList filters;


	// The Remaining Length: the Packet Identifier, then each filter with its two-byte length. A check that fails returns invalidData, and a
	// length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return CheckAndMeasureBody();
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the
	// buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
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

		for (std::string_view filter : filters) {
			status = writer.WriteString(filter);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the body of an UNSUBSCRIBE. The flags must be 0010 (MQTT 3.10.1, MQTT-3.10.1-1), and the Packet Identifier must not be 0 (MQTT 2.3.1,
	// MQTT-2.3.1-1). Each filter is a UTF-8 string (MQTT 3.10.3, MQTT-3.10.3-1) and a valid Topic Filter (MQTT 4.7.1 and 4.7.3). A body with
	// no filter returns protocolError (MQTT 3.10.3, MQTT-3.10.3-2). A body that ends inside an entry, or is shorter than its Packet Identifier,
	// returns invalidData. The list is a view over the body.
	static Result<UnsubscribePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != UnsubscribeFlags) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		std::span<const uint8> entries = body.subspan(PacketIdentifierLength);
		std::size_t count = 0U;
		while (reader.GetRemaining() > 0U) {
			Result<std::string_view> filter = reader.ReadString();
			if (filter.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT 4.7.1 and 4.7.3: a Topic Filter is at least one character, and its wildcards are placed as the spec gives.
			if (!Topic::IsValidFilter(filter.Value())) {
				return ResultStatus::protocolError;
			}

			count++;
		}

		// MQTT 3.10.3, MQTT-3.10.3-2: the payload has at least one Topic Filter.
		if (count == 0U) {
			return ResultStatus::protocolError;
		}

		return UnsubscribePacket{ identifier.Value(), TopicFilterList(entries, count) };
	}


private:
	// The Remaining Length of the body, after the checks of the fields.
	Result<uint32> CheckAndMeasureBody() const {
		// MQTT 2.3.1, MQTT-2.3.1-1: the Packet Identifier of an UNSUBSCRIBE is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.10.3, MQTT-3.10.3-2: the payload has at least one Topic Filter.
		if (filters.GetCount() == 0U) {
			return ResultStatus::invalidData;
		}

		std::size_t length = PacketIdentifierLength;
		for (std::string_view filter : filters) {
			// MQTT 4.7.1 and 4.7.3: a Topic Filter is valid.
			if (!Topic::IsValidFilter(filter)) {
				return ResultStatus::invalidData;
			}

			// The two-byte length and the filter.
			length += 2U + filter.size();
			if (length > MaxVariableByteInteger) {
				return ResultStatus::outOfRange;
			}
		}

		return static_cast<uint32>(length);
	}
};


// The UNSUBACK packet, the server's answer to an UNSUBSCRIBE (MQTT 3.1.1 section 3.11). It has only the Packet Identifier, so its Remaining
// Length is always 2.
struct UnsubscribeAcknowledgePacket {
	uint16 packetIdentifier = 0U;


	// The Remaining Length, which is always 2 (MQTT 3.1.1 section 3.11.1). A Packet Identifier of 0 returns invalidData.
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		return PacketIdentifierLength;
	}


	// Writes the fixed header and the Packet Identifier, or nothing when they do not fit in the rest of the buffer.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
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

		return writer.WriteTwoByteInteger(packetIdentifier);
	}


	// Reads the body of an UNSUBACK. The flags must be 0000 (MQTT 2.2.2, Table 2.2). The body must be exactly two bytes, the Packet Identifier
	// (MQTT 3.1.1 section 3.11.1), so any other length returns invalidData. The Packet Identifier must not be 0 (MQTT 2.3.1, MQTT-2.3.1-7).
	static Result<UnsubscribeAcknowledgePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (body.size() != PacketIdentifierLength) {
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

		return UnsubscribeAcknowledgePacket{ identifier.Value() };
	}


private:
	// The Packet Identifier must not be 0 (MQTT 2.3.1, MQTT-2.3.1-7).
	ResultStatus CheckFields() const {
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}
};


}
