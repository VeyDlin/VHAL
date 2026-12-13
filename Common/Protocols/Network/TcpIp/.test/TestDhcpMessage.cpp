#include "DhcpTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The DHCP message codec: the decode of a server's reply, the encode of a DISCOVER byte for byte against the frame of the vectors, the
// refusals of the decode, and the refusals of the option writer. The option codes and the message types are those of RFC 2132.
using namespace DhcpTest;
using namespace InterfaceTest;


namespace Codec = TcpIp;


// The DHCP message of a frame: the bytes after the 42 bytes of Ethernet, IPv4 and UDP headers.
static std::span<const uint8> MessageOf(std::span<const uint8> frame) {
	return frame.subspan(42U);
}


// Test 1: the DHCPOFFER of the vectors decodes to its fields: a reply (op 2) with the transaction identifier, the offered address in yiaddr,
// the server in siaddr and option 54, the broadcast flag, the lease and the netmask, and the DNS servers of option 6.
static void OfferDecodesToItsFields() {
	Result<Codec::DhcpMessage> decoded = Codec::DhcpMessage::Decode(MessageOf(Vectors::offerFrame));
	VHAL_CHECK(decoded.IsOk());
	const Codec::DhcpMessage& reply = decoded.Value();
	VHAL_CHECK_EQ(reply.operation, Codec::DhcpMessage::operationReply);
	VHAL_CHECK_EQ(reply.transactionId, 0x12345678U);
	VHAL_CHECK(reply.broadcast);
	VHAL_CHECK(reply.yourAddress == Ipv4Address(192, 168, 1, 10));
	VHAL_CHECK(reply.serverAddress == Ipv4Address(192, 168, 1, 1));
	VHAL_CHECK(reply.clientHardwareAddress == macA);

	std::span<const uint8> value;
	VHAL_CHECK(reply.options.Find(Codec::DhcpOptionCode::messageType, value));
	VHAL_CHECK_EQ(value.size(), 1U);
	VHAL_CHECK_EQ(value[0], Codec::DhcpMessageType::offer);
	VHAL_CHECK(reply.options.Find(Codec::DhcpOptionCode::serverIdentifier, value));
	VHAL_CHECK_EQ(value.size(), 4U);
	VHAL_CHECK(reply.options.Find(Codec::DhcpOptionCode::leaseTime, value));
	VHAL_CHECK_EQ(value.size(), 4U);
	VHAL_CHECK_EQ(value[0], 0x00U);
	VHAL_CHECK_EQ(value[1], 0x01U);
	VHAL_CHECK_EQ(value[2], 0x51U);
	VHAL_CHECK_EQ(value[3], 0x80U);
	VHAL_CHECK(reply.options.Find(Codec::DhcpOptionCode::domainNameServer, value));
	VHAL_CHECK_EQ(value.size(), 8U);
	VHAL_CHECK(!reply.options.Find(Codec::DhcpOptionCode::overload, value));
}


// Test 2: the DHCPDISCOVER written by the encoder is the DHCP part of discoverFrame, byte for byte: the fixed header with the broadcast flag and
// chaddr, then options 53, 61 and 55 in that order, then End. The header is 240 bytes and the options end at 261.
static void DiscoverEncodesByteExact() {
	Codec::DhcpMessage message;
	message.operation = Codec::DhcpMessage::operationRequest;
	message.transactionId = 0x12345678U;
	message.broadcast = true;
	message.clientHardwareAddress = macA;

	std::array<uint8, 300> buffer{};
	Result<std::size_t> headerLength = message.EncodeHeader(buffer);
	VHAL_CHECK(headerLength.IsOk());
	VHAL_CHECK_EQ(headerLength.Value(), 240U);

	Codec::DhcpOptionWriter writer(buffer, Codec::DhcpMessage::optionsOffset);
	writer.AddByte(Codec::DhcpOptionCode::messageType, Codec::DhcpMessageType::discover);
	std::array<uint8, 7> clientIdentifier{ 0x01U, 0x02U, 0x00U, 0x00U, 0x00U, 0x00U, 0x0AU };
	writer.Add(Codec::DhcpOptionCode::clientIdentifier, clientIdentifier);
	std::array<uint8, 6> parameters{ 1U, 3U, 6U, 51U, 58U, 59U };
	writer.Add(Codec::DhcpOptionCode::parameterRequestList, parameters);
	Result<std::size_t> length = writer.Finish();
	VHAL_CHECK(length.IsOk());
	VHAL_CHECK_EQ(length.Value(), 261U);

	std::span<const uint8> encoded(buffer.data(), length.Value());
	std::span<const uint8> expected = MessageOf(Vectors::discoverFrame);
	VHAL_CHECK_EQ(encoded.size(), expected.size());
	VHAL_CHECK(std::equal(encoded.begin(), encoded.end(), expected.begin()));
}


// Test 3: the decode refuses what RFC 2131 section 2 does not allow: a message shorter than the 240-byte fixed part, a wrong magic cookie, and an
// option whose length runs past the end of the message. The refusals are invalidData.
static void DecodeRefusesShortAndBadMessages() {
	std::array<uint8, 239> shortMessage{};
	VHAL_CHECK(Codec::DhcpMessage::Decode(shortMessage).IsErr());
	VHAL_CHECK_EQ(Codec::DhcpMessage::Decode(shortMessage).Error(), ResultStatus::invalidData);

	std::array<uint8, 290> badCookie{};
	std::copy(MessageOf(Vectors::offerFrame).begin(), MessageOf(Vectors::offerFrame).end(), badCookie.begin());
	badCookie[236] = 0U;
	VHAL_CHECK_EQ(Codec::DhcpMessage::Decode(badCookie).Error(), ResultStatus::invalidData);

	// The option 1 claims 10 bytes, and only 2 follow it.
	std::array<uint8, 243> overrun{};
	overrun[236] = 99U;
	overrun[237] = 130U;
	overrun[238] = 83U;
	overrun[239] = 99U;
	overrun[240] = 1U;
	overrun[241] = 10U;
	VHAL_CHECK_EQ(Codec::DhcpMessage::Decode(overrun).Error(), ResultStatus::invalidData);
}


// Test 4: the options are read as RFC 2132 section 3 gives them. Pad bytes are skipped, and a message whose End is missing is accepted, since
// the options still parse up to the end of the message. Option 52 (overload) is not parsed, so the file fields are not read.
static void OptionsSkipPadAndAcceptMissingEnd() {
	std::array<uint8, 248> message{};
	message[236] = 99U;
	message[237] = 130U;
	message[238] = 83U;
	message[239] = 99U;
	message[240] = 0U;
	message[241] = 0U;
	message[242] = 53U;
	message[243] = 1U;
	message[244] = 2U;
	message[245] = 0U;
	message[246] = 0U;
	message[247] = 0U;

	Result<Codec::DhcpMessage> decoded = Codec::DhcpMessage::Decode(message);
	VHAL_CHECK(decoded.IsOk());
	std::span<const uint8> value;
	VHAL_CHECK(decoded.Value().options.Find(Codec::DhcpOptionCode::messageType, value));
	VHAL_CHECK_EQ(value[0], Codec::DhcpMessageType::offer);
}


// Test 5: the option writer refuses what does not fit. A value longer than 255 bytes is outOfRange. An option that with its End does not fit
// in the buffer is bufferOverflow, and the failure stays with the writer, so Finish reports it. A header that does not fit is bufferOverflow.
static void WriterRefusesWhatDoesNotFit() {
	std::array<uint8, 300> buffer{};
	std::array<uint8, 256> tooLong{};
	Codec::DhcpOptionWriter longWriter(buffer, Codec::DhcpMessage::optionsOffset);
	longWriter.Add(Codec::DhcpOptionCode::parameterRequestList, tooLong);
	VHAL_CHECK_EQ(longWriter.Finish().Error(), ResultStatus::outOfRange);

	std::array<uint8, 243> small{};
	Codec::DhcpOptionWriter fullWriter(small, Codec::DhcpMessage::optionsOffset);
	fullWriter.AddByte(Codec::DhcpOptionCode::messageType, Codec::DhcpMessageType::discover);
	fullWriter.AddByte(Codec::DhcpOptionCode::messageType, Codec::DhcpMessageType::discover);
	VHAL_CHECK_EQ(fullWriter.Finish().Error(), ResultStatus::bufferOverflow);

	std::array<uint8, 239> tooSmallHeader{};
	Codec::DhcpMessage message;
	VHAL_CHECK_EQ(message.EncodeHeader(tooSmallHeader).Error(), ResultStatus::bufferOverflow);
}


int main() {
	OfferDecodesToItsFields();
	DiscoverEncodesByteExact();
	DecodeRefusesShortAndBadMessages();
	OptionsSkipPadAndAcceptMissingEnd();
	WriterRefusesWhatDoesNotFit();
	return VhalCheck::Finish("TestDhcpMessage");
}
