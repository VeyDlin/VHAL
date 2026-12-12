// The fixed header of MQTT 3.1.1 section 2.2 and MQTT 5.0 section 2.1: the first byte of every type with its flags (the flags table of
// MQTT 3.1.1 section 2.2.2), the Remaining Length at its boundaries, the reserved types, the version refusal, and the Encode rules,
// which write nothing when the header does not fit. The expected bytes are written out by hand from the spec, not produced by the
// code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


using Mqtt::FixedHeader;
using Mqtt::PacketType;
using Mqtt::ProtocolVersion;
using Mqtt::Writer;


// One row of the first byte of a packet: the type, the flags it takes, and the byte that the table gives for it.
struct FirstByteCase {
	PacketType type;
	uint8 flags;
	uint8 firstByte;
};


// One row of the Remaining Length table of MQTT 3.1.1 section 2.2.3: a value, its encoding, and its length.
struct RemainingLengthCase {
	uint32 value;
	std::size_t length;
	std::array<uint8, 4> encoded;
};


static constexpr uint8 ConnectFirstByte = 0x10U;
static constexpr uint8 Sentinel = 0xEEU;


// The type and flags of every packet, with the first byte of the flags table of MQTT 3.1.1 section 2.2.2. PUBLISH is given with
// flags 0; its other flag values are checked in the decode test below.
static constexpr std::array<FirstByteCase, 15> FirstByteCases = {
	FirstByteCase{ PacketType::Connect, 0x00U, 0x10U },
	FirstByteCase{ PacketType::ConnectAcknowledge, 0x00U, 0x20U },
	FirstByteCase{ PacketType::Publish, 0x00U, 0x30U },
	FirstByteCase{ PacketType::PublishAcknowledge, 0x00U, 0x40U },
	FirstByteCase{ PacketType::PublishReceived, 0x00U, 0x50U },
	FirstByteCase{ PacketType::PublishRelease, 0x02U, 0x62U },
	FirstByteCase{ PacketType::PublishComplete, 0x00U, 0x70U },
	FirstByteCase{ PacketType::Subscribe, 0x02U, 0x82U },
	FirstByteCase{ PacketType::SubscribeAcknowledge, 0x00U, 0x90U },
	FirstByteCase{ PacketType::Unsubscribe, 0x02U, 0xA2U },
	FirstByteCase{ PacketType::UnsubscribeAcknowledge, 0x00U, 0xB0U },
	FirstByteCase{ PacketType::PingRequest, 0x00U, 0xC0U },
	FirstByteCase{ PacketType::PingResponse, 0x00U, 0xD0U },
	FirstByteCase{ PacketType::Disconnect, 0x00U, 0xE0U },
	FirstByteCase{ PacketType::Authenticate, 0x00U, 0xF0U }
};


// The Remaining Length table, with the boundaries of each length (MQTT 3.1.1 section 2.2.3, MQTT 5.0 section 1.5.5).
static constexpr std::array<RemainingLengthCase, 8> RemainingLengthCases = {
	RemainingLengthCase{ 0U, 1, { 0x00, 0x00, 0x00, 0x00 } },
	RemainingLengthCase{ 127U, 1, { 0x7F, 0x00, 0x00, 0x00 } },
	RemainingLengthCase{ 128U, 2, { 0x80, 0x01, 0x00, 0x00 } },
	RemainingLengthCase{ 16383U, 2, { 0xFF, 0x7F, 0x00, 0x00 } },
	RemainingLengthCase{ 16384U, 3, { 0x80, 0x80, 0x01, 0x00 } },
	RemainingLengthCase{ 2097151U, 3, { 0xFF, 0xFF, 0x7F, 0x00 } },
	RemainingLengthCase{ 2097152U, 4, { 0x80, 0x80, 0x80, 0x01 } },
	RemainingLengthCase{ 268435455U, 4, { 0xFF, 0xFF, 0xFF, 0x7F } }
};


// True when every byte of the span is the value.
static bool IsFilledWith(std::span<const uint8> bytes, uint8 value) {
	for (uint8 byte : bytes) {
		if (byte != value) {
			return false;
		}
	}

	return true;
}


// ---------------------------------------------------------------------------------------------------------------------
// Encode: the first byte of every type, and the Remaining Length

static void EncodesTheFirstByteOfEveryType() {
	for (const FirstByteCase& row : FirstByteCases) {
		std::array<uint8, 2> buffer{};
		Writer writer{ std::span<uint8>(buffer) };
		FixedHeader header{ row.type, row.flags, 0U };
		VHAL_CHECK_EQ(header.Encode(writer), ResultStatus::ok);
		VHAL_CHECK_EQ(writer.GetSize(), 2);
		VHAL_CHECK_EQ(buffer[0], row.firstByte);
		VHAL_CHECK_EQ(buffer[1], 0x00);
	}
}


static void EncodesTheSubscribeFamilyWithItsFlags() {
	std::array<uint8, 2> buffer{};
	Writer writer{ std::span<uint8>(buffer) };
	FixedHeader release{ PacketType::PublishRelease, 0x02U, 0U };
	VHAL_CHECK_EQ(release.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(buffer[0], 0x62);

	FixedHeader subscribe{ PacketType::Subscribe, 0x02U, 0U };
	Writer subscribeWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(subscribe.Encode(subscribeWriter), ResultStatus::ok);
	VHAL_CHECK_EQ(buffer[0], 0x82);
}


static void EncodesPublishWithItsDupQosAndRetainFlags() {
	for (uint8 flags = 0U; flags <= 0x0FU; flags++) {
		std::array<uint8, 2> buffer{};
		Writer writer{ std::span<uint8>(buffer) };
		FixedHeader header{ PacketType::Publish, flags, 0U };
		VHAL_CHECK_EQ(header.Encode(writer), ResultStatus::ok);
		VHAL_CHECK_EQ(buffer[0], static_cast<uint8>(0x30U | flags));
	}
}


static void EncodesEveryRemainingLengthBoundary() {
	for (const RemainingLengthCase& row : RemainingLengthCases) {
		std::array<uint8, 5> buffer{};
		Writer writer{ std::span<uint8>(buffer) };
		FixedHeader header{ PacketType::Connect, 0x00U, row.value };
		VHAL_CHECK_EQ(header.Encode(writer), ResultStatus::ok);
		VHAL_CHECK_EQ(writer.GetSize(), 1 + row.length);
		VHAL_CHECK_EQ(buffer[0], ConnectFirstByte);
		for (std::size_t index = 0; index < row.length; index++) {
			VHAL_CHECK_EQ(buffer[1 + index], row.encoded[index]);
		}
	}
}


static void GetEncodedSizeMatchesTheEncodedHeader() {
	for (const RemainingLengthCase& row : RemainingLengthCases) {
		VHAL_CHECK_EQ(FixedHeader::GetEncodedSize(row.value), 1 + row.length);
	}

	VHAL_CHECK_EQ(FixedHeader::GetEncodedSize(Mqtt::MaxVariableByteInteger), 5);
}


// ---------------------------------------------------------------------------------------------------------------------
// Decode: the first byte of every type, the flags, and the reserved values

static void DecodesTheFirstByteOfEveryType() {
	for (const FirstByteCase& row : FirstByteCases) {
		if (row.type == PacketType::Authenticate) {
			continue;
		}

		Result<FixedHeader> header = FixedHeader::Decode(ProtocolVersion::Version311, row.firstByte, 7U);
		VHAL_CHECK(header.IsOk());
		VHAL_CHECK_EQ(header.Value().type, row.type);
		VHAL_CHECK_EQ(header.Value().flags, row.flags);
		VHAL_CHECK_EQ(header.Value().remainingLength, 7U);
	}
}


static void DecodesEveryPublishFlagValue() {
	for (uint8 flags = 0U; flags <= 0x0FU; flags++) {
		Result<FixedHeader> header = FixedHeader::Decode(ProtocolVersion::Version311, static_cast<uint8>(0x30U | flags), 0U);
		VHAL_CHECK(header.IsOk());
		VHAL_CHECK_EQ(header.Value().type, PacketType::Publish);
		VHAL_CHECK_EQ(header.Value().flags, flags);
	}
}


static void RejectsFlagsThatDifferFromTheTable() {
	// MQTT 3.1.1 section 2.2.2 (MQTT-2.2.2-1, MQTT-2.2.2-2): the receiver MUST close the connection on invalid flags.
	// CONNECT, PUBACK, PUBREC, PUBCOMP, SUBACK, UNSUBACK, PINGREQ, PINGRESP and DISCONNECT take 0000. PUBREL, SUBSCRIBE and
	// UNSUBSCRIBE take 0010.
	static constexpr std::array<uint8, 9> WrongFlagBytes = {
		0x11U,
		0x60U,
		0x63U,
		0x80U,
		0x81U,
		0xA0U,
		0xC1U,
		0xD8U,
		0xE1U
	};

	for (uint8 firstByte : WrongFlagBytes) {
		Result<FixedHeader> header = FixedHeader::Decode(ProtocolVersion::Version311, firstByte, 0U);
		VHAL_CHECK(header.IsErr());
		VHAL_CHECK_EQ(header.Error(), ResultStatus::protocolError);
	}
}


static void RejectsTheReservedTypes() {
	// MQTT 3.1.1 section 2.2.1, Table 2.1: type 0 is reserved, and type 15 is not in MQTT 3.1.1.
	Result<FixedHeader> zero = FixedHeader::Decode(ProtocolVersion::Version311, 0x00U, 0U);
	VHAL_CHECK(zero.IsErr());
	VHAL_CHECK_EQ(zero.Error(), ResultStatus::protocolError);

	Result<FixedHeader> zeroWithFlags = FixedHeader::Decode(ProtocolVersion::Version311, 0x0FU, 0U);
	VHAL_CHECK(zeroWithFlags.IsErr());
	VHAL_CHECK_EQ(zeroWithFlags.Error(), ResultStatus::protocolError);

	Result<FixedHeader> fifteen = FixedHeader::Decode(ProtocolVersion::Version311, 0xF0U, 0U);
	VHAL_CHECK(fifteen.IsErr());
	VHAL_CHECK_EQ(fifteen.Error(), ResultStatus::protocolError);
}


static void DecodeReturnsNotSupportedForVersion5() {
	Result<FixedHeader> connect = FixedHeader::Decode(ProtocolVersion::Version5, 0x10U, 0U);
	VHAL_CHECK(connect.IsErr());
	VHAL_CHECK_EQ(connect.Error(), ResultStatus::notSupported);

	Result<FixedHeader> authenticate = FixedHeader::Decode(ProtocolVersion::Version5, 0xF0U, 0U);
	VHAL_CHECK(authenticate.IsErr());
	VHAL_CHECK_EQ(authenticate.Error(), ResultStatus::notSupported);
}


static void DecodeRefusesARemainingLengthAboveTheLimit() {
	Result<FixedHeader> tooLong = FixedHeader::Decode(ProtocolVersion::Version311, 0x10U, Mqtt::MaxVariableByteInteger + 1U);
	VHAL_CHECK(tooLong.IsErr());
	VHAL_CHECK_EQ(tooLong.Error(), ResultStatus::outOfRange);

	Result<FixedHeader> largest = FixedHeader::Decode(ProtocolVersion::Version311, 0x10U, Mqtt::MaxVariableByteInteger);
	VHAL_CHECK(largest.IsOk());
	VHAL_CHECK_EQ(largest.Value().remainingLength, Mqtt::MaxVariableByteInteger);
}


// Every first byte, checked against the table of MQTT 3.1.1 section 2.2.2: the required flags per type (PUBLISH takes any), with 0 and
// 15 reserved.
static void DecodesEveryFirstByteByTheFlagsTable() {
	static constexpr std::array<uint8, 16> RequiredFlags = {
		0x00U, // reserved
		0x00U, // CONNECT
		0x00U, // CONNACK
		0xFFU, // PUBLISH: any flags
		0x00U, // PUBACK
		0x00U, // PUBREC
		0x02U, // PUBREL
		0x00U, // PUBCOMP
		0x02U, // SUBSCRIBE
		0x00U, // SUBACK
		0x02U, // UNSUBSCRIBE
		0x00U, // UNSUBACK
		0x00U, // PINGREQ
		0x00U, // PINGRESP
		0x00U, // DISCONNECT
		0x00U  // reserved in 3.1.1
	};

	for (uint16 firstByte = 0U; firstByte <= 0xFFU; firstByte++) {
		uint8 type = static_cast<uint8>(firstByte >> 4U);
		uint8 flags = static_cast<uint8>(firstByte & 0x0FU);
		bool flagsMatch = RequiredFlags[type] == 0xFFU || RequiredFlags[type] == flags;
		bool accepted = type != 0U && type != 15U && flagsMatch;
		Result<FixedHeader> header = FixedHeader::Decode(ProtocolVersion::Version311, static_cast<uint8>(firstByte), 0U);
		VHAL_CHECK_EQ(header.IsOk(), accepted);
	}
}


static void DecodesTheRemainingLengthBoundaries() {
	for (const RemainingLengthCase& row : RemainingLengthCases) {
		Result<FixedHeader> header = FixedHeader::Decode(ProtocolVersion::Version311, ConnectFirstByte, row.value);
		VHAL_CHECK(header.IsOk());
		VHAL_CHECK_EQ(header.Value().remainingLength, row.value);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Encode refusals: nothing is written

static void EncodeRefusesInvalidHeadersWithoutWriting() {
	std::array<uint8, 8> buffer{};

	buffer.fill(Sentinel);
	Writer zeroWriter{ std::span<uint8>(buffer) };
	FixedHeader zeroType{ static_cast<PacketType>(0U), 0x00U, 0U };
	VHAL_CHECK_EQ(zeroType.Encode(zeroWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(zeroWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	buffer.fill(Sentinel);
	Writer flagsWriter{ std::span<uint8>(buffer) };
	FixedHeader wideFlags{ PacketType::Publish, 0x10U, 0U };
	VHAL_CHECK_EQ(wideFlags.Encode(flagsWriter), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(flagsWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	buffer.fill(Sentinel);
	Writer connectWriter{ std::span<uint8>(buffer) };
	FixedHeader connectFlags{ PacketType::Connect, 0x01U, 0U };
	VHAL_CHECK_EQ(connectFlags.Encode(connectWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(connectWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	buffer.fill(Sentinel);
	Writer releaseWriter{ std::span<uint8>(buffer) };
	FixedHeader releaseFlags{ PacketType::PublishRelease, 0x00U, 0U };
	VHAL_CHECK_EQ(releaseFlags.Encode(releaseWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(releaseWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	buffer.fill(Sentinel);
	Writer lengthWriter{ std::span<uint8>(buffer) };
	FixedHeader tooLong{ PacketType::Connect, 0x00U, Mqtt::MaxVariableByteInteger + 1U };
	VHAL_CHECK_EQ(tooLong.Encode(lengthWriter), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(lengthWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


static void EncodeWritesNothingWhenTheHeaderDoesNotFit() {
	// The Remaining Length 128 takes two bytes, so the header takes three bytes in all.
	for (std::size_t bufferSize = 0; bufferSize < 3; bufferSize++) {
		std::array<uint8, 3> buffer{};
		buffer.fill(Sentinel);
		Writer writer{ std::span<uint8>(buffer).first(bufferSize) };
		FixedHeader header{ PacketType::Connect, 0x00U, 128U };
		VHAL_CHECK_EQ(header.Encode(writer), ResultStatus::bufferOverflow);
		VHAL_CHECK_EQ(writer.GetSize(), 0);
		VHAL_CHECK(IsFilledWith(buffer, Sentinel));
	}

	std::array<uint8, 3> exact{};
	Writer exactWriter{ std::span<uint8>(exact) };
	FixedHeader header{ PacketType::Connect, 0x00U, 128U };
	VHAL_CHECK_EQ(header.Encode(exactWriter), ResultStatus::ok);
	VHAL_CHECK_EQ(exactWriter.GetSize(), 3);
}


// ---------------------------------------------------------------------------------------------------------------------
// Round trip: every type and every Remaining Length boundary

static void RoundTripsEveryTypeAndLengthBoundary() {
	for (const FirstByteCase& row : FirstByteCases) {
		if (row.type == PacketType::Authenticate) {
			continue;
		}

		for (const RemainingLengthCase& length : RemainingLengthCases) {
			std::array<uint8, 5> buffer{};
			Writer writer{ std::span<uint8>(buffer) };
			FixedHeader header{ row.type, row.flags, length.value };
			VHAL_CHECK_EQ(header.Encode(writer), ResultStatus::ok);
			VHAL_CHECK_EQ(writer.GetSize(), 1 + length.length);

			Result<FixedHeader> decoded = FixedHeader::Decode(ProtocolVersion::Version311, buffer[0], length.value);
			VHAL_CHECK(decoded.IsOk());
			VHAL_CHECK_EQ(decoded.Value().type, row.type);
			VHAL_CHECK_EQ(decoded.Value().flags, row.flags);
			VHAL_CHECK_EQ(decoded.Value().remainingLength, length.value);
		}
	}
}


int main() {
	EncodesTheFirstByteOfEveryType();
	EncodesTheSubscribeFamilyWithItsFlags();
	EncodesPublishWithItsDupQosAndRetainFlags();
	EncodesEveryRemainingLengthBoundary();
	GetEncodedSizeMatchesTheEncodedHeader();
	DecodesTheFirstByteOfEveryType();
	DecodesEveryPublishFlagValue();
	RejectsFlagsThatDifferFromTheTable();
	RejectsTheReservedTypes();
	DecodeReturnsNotSupportedForVersion5();
	DecodeRefusesARemainingLengthAboveTheLimit();
	DecodesEveryFirstByteByTheFlagsTable();
	DecodesTheRemainingLengthBoundaries();
	EncodeRefusesInvalidHeadersWithoutWriting();
	EncodeWritesNothingWhenTheHeaderDoesNotFit();
	RoundTripsEveryTypeAndLengthBoundary();
	return VhalCheck::Finish("TestPacket");
}
