#include <Protocols/Network/TcpIp/DnsMessage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The DNS codec of stage 1c (RFC 1035): the query and the response bytes are written out by hand, and the name rules, the compression and its
// defences are checked on those bytes. No expected value comes from an encoder, except that a name for a query is encoded where the test is about
// the query's own bytes, as the query test does.
using TcpIp::DnsDecodedName;
using TcpIp::DnsHeader;
using TcpIp::DnsName;
using TcpIp::DnsQuery;
using TcpIp::DnsQuestion;
using TcpIp::DnsResourceRecord;


namespace {


// True when the bytes of actual are the bytes of expected, and the lengths are the same.
template <std::size_t N>
bool SameBytes(std::span<const uint8> actual, const std::array<uint8, N>& expected) {
	return actual.size() == N && std::equal(actual.begin(), actual.end(), expected.begin());
}


// Fills text with a name of labels of the given lengths, each label made of 'a', separated by dots. Returns the name as a view of text.
std::string_view LabelledName(std::array<char, 300>& text, std::span<const std::size_t> lengths) {
	std::size_t written = 0U;
	for (std::size_t index = 0U; index < lengths.size(); index++) {
		if (index > 0U) {
			text[written] = '.';
			written++;
		}

		for (std::size_t position = 0U; position < lengths[index]; position++) {
			text[written] = 'a';
			written++;
		}
	}

	return std::string_view(text.data(), written);
}


// The wire bytes of a name, encoded by the codec, in a buffer of 255 bytes. Returns the length, or zero when the name is refused.
std::size_t EncodedLength(std::string_view hostname, std::array<uint8, 255>& wire) {
	Result<std::size_t> encoded = DnsName::Encode(hostname, wire);
	if (encoded.IsErr()) {
		return 0U;
	}

	return encoded.Value();
}


// The query for example.com with id 0x1234, byte for byte: the header with RD set and one question (RFC 1035 4.1.1 and 4.1.2). The name is
// seven and three bytes of label, each preceded by its length, and the root byte. QTYPE and QCLASS are 1 and 1.
void QueryIsByteExactForExampleCom() {
	std::array<uint8, 255> wire{};
	std::size_t wireLength = EncodedLength("example.com", wire);
	VHAL_CHECK_EQ(wireLength, 13U);

	const std::array<uint8, 29> expected = {
		0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x07, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 0x03, 0x63, 0x6F, 0x6D, 0x00,
		0x00, 0x01, 0x00, 0x01
	};
	std::array<uint8, 64> buffer{};
	Result<std::size_t> length = DnsQuery::Encode(0x1234U, std::span<const uint8>(wire.data(), wireLength), buffer);
	VHAL_CHECK(length.IsOk());
	VHAL_CHECK_EQ(length.Value(), 29U);
	VHAL_CHECK(SameBytes(std::span<const uint8>(buffer.data(), length.Value()), expected));

	std::array<uint8, 28> tooShort{};
	VHAL_CHECK_EQ(DnsQuery::Encode(0x1234U, std::span<const uint8>(wire.data(), wireLength), tooShort).Error(), ResultStatus::bufferOverflow);
}


// The name rules of RFC 1035 2.3.1 and 2.3.4: a label of 63 bytes is the longest, a name of 255 bytes on the wire is the longest, an empty label is
// refused except the root, and only letters, digits and hyphens are allowed. A trailing dot is accepted and changes nothing.
void NameRulesAreEnforced() {
	std::array<uint8, 255> wire{};
	std::array<char, 300> text{};

	// A label of 63 bytes is fine, one of 64 is not.
	const std::array<std::size_t, 1> label63 = { 63U };
	const std::array<std::size_t, 1> label64 = { 64U };
	VHAL_CHECK_EQ(EncodedLength(LabelledName(text, label63), wire), 65U);
	VHAL_CHECK(DnsName::Encode(LabelledName(text, label64), wire).IsErr());

	// Three labels of 63 and one of 61 make 255 bytes with the root, which is the most. One more byte of label is refused.
	const std::array<std::size_t, 4> fit = { 63U, 63U, 63U, 61U };
	const std::array<std::size_t, 4> tooLong = { 63U, 63U, 63U, 62U };
	VHAL_CHECK_EQ(EncodedLength(LabelledName(text, fit), wire), 255U);
	VHAL_CHECK(DnsName::Encode(LabelledName(text, tooLong), wire).IsErr());

	// Empty labels: a leading dot and two dots together are refused. A trailing dot is accepted; the root is ".".
	VHAL_CHECK(DnsName::Encode("a..b", wire).IsErr());
	VHAL_CHECK(DnsName::Encode(".example", wire).IsErr());
	VHAL_CHECK(DnsName::Encode("..", wire).IsErr());
	VHAL_CHECK(DnsName::Encode("", wire).IsErr());
	VHAL_CHECK_EQ(EncodedLength("example.com.", wire), 13U);
	VHAL_CHECK_EQ(EncodedLength(".", wire), 1U);
	VHAL_CHECK_EQ(wire[0], 0U);

	// Characters other than letters, digits and hyphens are refused; a hyphen inside a label is fine.
	VHAL_CHECK(DnsName::Encode("a_b.example", wire).IsErr());
	VHAL_CHECK(DnsName::Encode("a b.example", wire).IsErr());
	VHAL_CHECK(DnsName::Encode("a:b.example", wire).IsErr());
	VHAL_CHECK_EQ(EncodedLength("my-host.example", wire), 17U);

	// A buffer too short for the name writes nothing usable and returns bufferOverflow.
	std::array<uint8, 4> small{};
	Result<std::size_t> refused = DnsName::Encode("example.com", small);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::bufferOverflow);
}


// The response of RFC 1035 4.1: the id 0x1234, QR and RD and RA set, one question for example.com and one A answer that points back to the
// question's name with 0xC00C (section 4.1.4), with TTL 300 and the address 93.184.216.34. The bytes are written out here.
void ResponseWithAnARecordIsRead() {
	const std::array<uint8, 45> message = {
		0x12, 0x34, 0x81, 0x80, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
		0x07, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 0x03, 0x63, 0x6F, 0x6D, 0x00,
		0x00, 0x01, 0x00, 0x01,
		0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x01, 0x2C, 0x00, 0x04, 0x5D, 0xB8, 0xD8, 0x22
	};

	Result<DnsHeader> header = DnsHeader::Decode(message);
	VHAL_CHECK(header.IsOk());
	VHAL_CHECK_EQ(header.Value().id, 0x1234U);
	VHAL_CHECK(header.Value().isResponse);
	VHAL_CHECK(header.Value().recursionDesired);
	VHAL_CHECK(header.Value().recursionAvailable);
	VHAL_CHECK_EQ(header.Value().responseCode, 0U);
	VHAL_CHECK_EQ(header.Value().questionCount, 1U);
	VHAL_CHECK_EQ(header.Value().answerCount, 1U);

	std::array<uint8, 255> questionName{};
	Result<DnsQuestion> question = DnsQuestion::Decode(message, DnsHeader::size, questionName);
	VHAL_CHECK(question.IsOk());
	VHAL_CHECK_EQ(question.Value().nameLength, 13U);
	VHAL_CHECK_EQ(question.Value().type, 1U);
	VHAL_CHECK_EQ(question.Value().recordClass, 1U);
	VHAL_CHECK_EQ(question.Value().nextOffset, 29U);

	std::array<uint8, 255> ownerName{};
	Result<DnsResourceRecord> record = DnsResourceRecord::Decode(message, question.Value().nextOffset, ownerName);
	VHAL_CHECK(record.IsOk());
	VHAL_CHECK_EQ(record.Value().ownerLength, 13U);
	VHAL_CHECK(DnsName::Same(std::span<const uint8>(ownerName.data(), 13U), std::span<const uint8>(questionName.data(), 13U)));
	VHAL_CHECK_EQ(record.Value().type, 1U);
	VHAL_CHECK_EQ(record.Value().recordClass, 1U);
	VHAL_CHECK_EQ(record.Value().timeToLive, 300U);
	VHAL_CHECK_EQ(record.Value().dataOffset, 41U);
	VHAL_CHECK_EQ(record.Value().dataLength, 4U);
	VHAL_CHECK_EQ(record.Value().nextOffset, 45U);

	const std::array<uint8, 4> address = { 0x5D, 0xB8, 0xD8, 0x22 };
	VHAL_CHECK(SameBytes(record.Value().Data(message), address));
}


// A CNAME chain of two links and then an A record, with compression inside the data (RFC 1035 4.1.4). The question is www.example.com.
// www.example.com is a CNAME of cdn.example.net, which is a CNAME of origin.example.net, which has the A record 93.184.216.34. The first CNAME's
// data is written out in full. The second CNAME owner is a pointer into that data (to 45, "cdn.example.net"), and its data is "origin" followed by a
// pointer to 49, "example.net". The A record owner is "origin" followed by the same pointer. The offsets are in the comments of the bytes.
void CnameChainWithCompressionIsRead() {
	const std::array<uint8, 106> message = {
		// 0: id 0x1234, QR, RD and RA, three answers and one question.
		0x12, 0x34, 0x81, 0x80, 0x00, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00,
		// 12: the question name www.example.com, 17 bytes, then QTYPE 1 and QCLASS 1 at 29.
		0x03, 0x77, 0x77, 0x77, 0x07, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 0x03, 0x63, 0x6F, 0x6D, 0x00, 0x00, 0x01, 0x00, 0x01,
		// 33: the first CNAME. Owner is a pointer to 12; TYPE 5; CLASS 1; TTL 3600; RDLENGTH 17.
		0xC0, 0x0C, 0x00, 0x05, 0x00, 0x01, 0x00, 0x00, 0x0E, 0x10, 0x00, 0x11,
		// 45: its data, cdn.example.net, 17 bytes, uncompressed.
		0x03, 0x63, 0x64, 0x6E, 0x07, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 0x03, 0x6E, 0x65, 0x74, 0x00,
		// 62: the second CNAME. Owner is a pointer to 45; TYPE 5; CLASS 1; TTL 300; RDLENGTH 9.
		0xC0, 0x2D, 0x00, 0x05, 0x00, 0x01, 0x00, 0x00, 0x01, 0x2C, 0x00, 0x09,
		// 74: its data, origin, then a pointer to 49, which is example.net. Nine bytes.
		0x06, 0x6F, 0x72, 0x69, 0x67, 0x69, 0x6E, 0xC0, 0x31,
		// 83: the A record. Owner is origin, then the pointer to 49; TYPE 1; CLASS 1; TTL 300; RDLENGTH 4.
		0x06, 0x6F, 0x72, 0x69, 0x67, 0x69, 0x6E, 0xC0, 0x31, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x01, 0x2C, 0x00, 0x04,
		// 102: the address 93.184.216.34.
		0x5D, 0xB8, 0xD8, 0x22
	};

	Result<DnsHeader> header = DnsHeader::Decode(message);
	VHAL_CHECK(header.IsOk());
	VHAL_CHECK_EQ(header.Value().answerCount, 3U);

	std::array<uint8, 255> questionName{};
	Result<DnsQuestion> question = DnsQuestion::Decode(message, DnsHeader::size, questionName);
	VHAL_CHECK(question.IsOk());
	VHAL_CHECK_EQ(question.Value().nameLength, 17U);
	VHAL_CHECK_EQ(question.Value().nextOffset, 33U);

	std::array<uint8, 255> owner{};
	Result<DnsResourceRecord> first = DnsResourceRecord::Decode(message, 33U, owner);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value().ownerLength, 17U);
	VHAL_CHECK_EQ(first.Value().type, 5U);
	VHAL_CHECK_EQ(first.Value().dataOffset, 45U);
	VHAL_CHECK_EQ(first.Value().dataLength, 17U);
	VHAL_CHECK_EQ(first.Value().nextOffset, 62U);

	Result<DnsDecodedName> firstTarget = DnsName::Decode(message, 45U, owner);
	VHAL_CHECK(firstTarget.IsOk());
	VHAL_CHECK_EQ(firstTarget.Value().wireLength, 17U);
	VHAL_CHECK_EQ(firstTarget.Value().nextOffset, 62U);

	Result<DnsResourceRecord> second = DnsResourceRecord::Decode(message, 62U, owner);
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK_EQ(second.Value().ownerLength, 17U);
	VHAL_CHECK_EQ(second.Value().dataOffset, 74U);
	VHAL_CHECK_EQ(second.Value().nextOffset, 83U);
	VHAL_CHECK_EQ(second.Value().dataLength, 9U);

	Result<DnsDecodedName> secondTarget = DnsName::Decode(message, 74U, owner);
	VHAL_CHECK(secondTarget.IsOk());
	VHAL_CHECK_EQ(secondTarget.Value().wireLength, 20U);
	VHAL_CHECK_EQ(secondTarget.Value().nextOffset, 83U);

	Result<DnsResourceRecord> address = DnsResourceRecord::Decode(message, 83U, owner);
	VHAL_CHECK(address.IsOk());
	VHAL_CHECK_EQ(address.Value().ownerLength, 20U);
	VHAL_CHECK_EQ(address.Value().type, 1U);
	VHAL_CHECK_EQ(address.Value().timeToLive, 300U);
	VHAL_CHECK_EQ(address.Value().dataLength, 4U);
	const std::array<uint8, 4> expected = { 0x5D, 0xB8, 0xD8, 0x22 };
	VHAL_CHECK(SameBytes(address.Value().Data(message), expected));
}


// A pointer must point before its own position, so a forward pointer and a pointer to itself are refused.
void ForwardAndSelfPointersAreRefused() {
	std::array<uint8, 24> forward{};
	forward[12] = 0xC0;
	forward[13] = 0x14;
	std::array<uint8, 255> wire{};
	VHAL_CHECK_EQ(DnsName::Decode(forward, 12U, wire).Error(), ResultStatus::invalidData);

	std::array<uint8, 24> self{};
	self[12] = 0xC0;
	self[13] = 0x0C;
	VHAL_CHECK(DnsName::Decode(self, 12U, wire).IsErr());
}


// A loop that passes the backward rule: a label at 12 and a pointer at 14 back to 12. Each pass goes backward once, and the pointer count stops it.
// Read from 14, and from 12, the name is refused.
void LoopingPointersAreRefused() {
	std::array<uint8, 16> cycle{};
	cycle[12] = 0x01;
	cycle[13] = 0x61;
	cycle[14] = 0xC0;
	cycle[15] = 0x0C;
	std::array<uint8, 255> wire{};
	VHAL_CHECK(DnsName::Decode(cycle, 14U, wire).IsErr());
	VHAL_CHECK(DnsName::Decode(cycle, 12U, wire).IsErr());
}


// A chain of pointers that each point back to the one before, ended by a root at 12: sixteen jumps are the most. A chain of seventeen is refused.
void PointerJumpsAreLimitedToSixteen() {
	std::array<uint8, 64> chain{};
	chain[12] = 0x00;
	std::array<uint8, 255> wire{};
	for (std::size_t pointer = 1U; pointer <= 17U; pointer++) {
		std::size_t position = 13U + 2U * (pointer - 1U);
		std::size_t target = pointer == 1U ? 12U : 13U + 2U * (pointer - 2U);
		chain[position] = static_cast<uint8>(0xC0U | ((target >> 8U) & 0x3FU));
		chain[position + 1U] = static_cast<uint8>(target & 0xFFU);
	}

	std::span<const uint8> message(chain.data(), 47U);
	Result<DnsDecodedName> sixteen = DnsName::Decode(message, 13U + 2U * 15U, wire);
	VHAL_CHECK(sixteen.IsOk());
	VHAL_CHECK_EQ(sixteen.Value().wireLength, 1U);
	VHAL_CHECK(DnsName::Decode(message, 13U + 2U * 16U, wire).IsErr());
}


// A pointer past the end of the message is refused, as is a reserved label type (0x40 or 0x80) and a label that runs past the message.
void OutOfRangeAndReservedLabelsAreRefused() {
	std::array<uint8, 255> wire{};

	std::array<uint8, 16> pastEnd{};
	pastEnd[12] = 0xC0;
	pastEnd[13] = 0xFF;
	VHAL_CHECK(DnsName::Decode(pastEnd, 12U, wire).IsErr());

	std::array<uint8, 16> reserved{};
	reserved[12] = 0x40;
	VHAL_CHECK(DnsName::Decode(reserved, 12U, wire).IsErr());

	std::array<uint8, 15> runsPast{};
	runsPast[12] = 0x05;
	runsPast[13] = 0x61;
	runsPast[14] = 0x62;
	VHAL_CHECK(DnsName::Decode(runsPast, 12U, wire).IsErr());
}


// A name that expands past 255 bytes is refused, while the 193-byte name it is built from is read. The long name is a 63-byte label, then the
// 193-byte name by a pointer: 257 bytes on the wire.
void ExpandedNameOver255BytesIsRefused() {
	std::array<uint8, 280> message{};
	std::size_t position = 12U;
	for (std::size_t label = 0U; label < 3U; label++) {
		message[position] = 0x3F;
		for (std::size_t index = 0U; index < 63U; index++) {
			message[position + 1U + index] = static_cast<uint8>('a' + label);
		}

		position += 64U;
	}

	message[204] = 0x00;
	std::array<uint8, 255> wire{};
	Result<DnsDecodedName> base = DnsName::Decode(message, 12U, wire);
	VHAL_CHECK(base.IsOk());
	VHAL_CHECK_EQ(base.Value().wireLength, 193U);

	message[205] = 0x3F;
	for (std::size_t index = 0U; index < 63U; index++) {
		message[206U + index] = 0x64;
	}

	message[269] = 0xC0;
	message[270] = 0x0C;
	std::span<const uint8> view(message.data(), 271U);
	VHAL_CHECK(DnsName::Decode(view, 205U, wire).IsErr());
}


// Names are compared without the case of their letters (RFC 1035 2.3.3), and the lengths must match.
void NamesCompareCaseInsensitively() {
	std::array<uint8, 255> upper{};
	std::array<uint8, 255> mixed{};
	std::array<uint8, 255> other{};
	std::array<uint8, 255> longer{};
	std::size_t upperLength = EncodedLength("EXAMPLE.COM", upper);
	std::size_t mixedLength = EncodedLength("example.Com", mixed);
	std::size_t otherLength = EncodedLength("example.org", other);
	std::size_t longerLength = EncodedLength("example.co.uk", longer);
	std::span<const uint8> upperName(upper.data(), upperLength);

	VHAL_CHECK(DnsName::Same(upperName, std::span<const uint8>(mixed.data(), mixedLength)));
	VHAL_CHECK(!DnsName::Same(upperName, std::span<const uint8>(other.data(), otherLength)));
	VHAL_CHECK(!DnsName::Same(upperName, std::span<const uint8>(longer.data(), longerLength)));
}


// A header that is shorter than its 12 bytes is refused, and so is a question whose type and class run past the message.
void ShortMessagesAreRefused() {
	const std::array<uint8, 11> shortHeader{};
	VHAL_CHECK(DnsHeader::Decode(shortHeader).IsErr());

	// The name a is at 12 and ends at 15; its QTYPE and QCLASS need 4 bytes, and only 2 are left.
	const std::array<uint8, 17> noFields = {
		0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x01, 0x61, 0x00, 0x00, 0x01
	};
	std::array<uint8, 255> wire{};
	VHAL_CHECK(DnsQuestion::Decode(noFields, DnsHeader::size, wire).IsErr());
}


}


int main() {
	QueryIsByteExactForExampleCom();
	NameRulesAreEnforced();
	ResponseWithAnARecordIsRead();
	CnameChainWithCompressionIsRead();
	ForwardAndSelfPointersAreRefused();
	LoopingPointersAreRefused();
	PointerJumpsAreLimitedToSixteen();
	OutOfRangeAndReservedLabelsAreRefused();
	ExpandedNameOver255BytesIsRefused();
	NamesCompareCaseInsensitively();
	ShortMessagesAreRefused();
	return VhalCheck::Finish("TestDnsMessage");
}
