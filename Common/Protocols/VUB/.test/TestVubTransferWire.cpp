#include "SimCheck.h"
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

// The transfer packets of the requests layer, checked byte for byte. Each expected packet is written by hand from the layout of the wire
// (kind byte first, then number(2) and tag(1), then the fields of the kind), never from the encoder's own output.


namespace RequestWire = VUB::RequestWire;
using RequestWire::PartRange;


template<std::size_t Size>
bool SameBytes(std::span<const uint8> got, const std::array<uint8, Size>& want) {
	if (got.size() != Size) {
		return false;
	}

	for (std::size_t index = 0; index < Size; index++) {
		if (got[index] != want[index]) {
			return false;
		}
	}

	return true;
}


// The kinds are distinct from the request kinds, and each transfer kind is the value of its row in the design's wire table.
static_assert(RequestWire::KindStart == 0x06);
static_assert(RequestWire::KindAsk == 0x07);
static_assert(RequestWire::KindPart == 0x08);
static_assert(RequestWire::KindEnd == 0x09);
static_assert(RequestWire::KindCancel + 1 == RequestWire::KindStart);
static_assert(RequestWire::CodeDataChanged == 7);
static_assert(RequestWire::StatusCancelRefused == 0xF8);


// A data change is a final code of its own, and a version 1 reader sees it as invalidData, the result of every code it does not name.
void TestDataChangedReadsAsInvalidData() {
	SIM_EXPECT(RequestWire::ResultOfCode(RequestWire::CodeDataChanged) == ResultStatus::invalidData);
	SIM_EXPECT(RequestWire::ResultOfCode(8) == ResultStatus::invalidData);
}


// START without a CRC: 06, number 0x0102 (02 01), tag 03, size 0x01020304 (04 03 02 01), partBytes 50 (32 00), width 3, dataTag 0x0A0B0C0D
// (0D 0C 0B 0A). That is 15 bytes.
void TestStartWithoutCrcBytes() {
	RequestWire::StartFields start;
	start.number = 0x0102;
	start.tag = 0x03;
	start.size = 0x01020304;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = 0x0A0B0C0D;

	std::array<uint8, 32> out{};
	std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(out));
	const std::array<uint8, 15> want = {0x06, 0x02, 0x01, 0x03, 0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A};
	SIM_EXPECT(length == 15);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::StartFields back;
	SIM_EXPECT(RequestWire::DecodeStart(std::span<const uint8>(want.data(), want.size()), back));
	SIM_EXPECT(back.number == 0x0102 && back.tag == 0x03 && back.size == 0x01020304);
	SIM_EXPECT(back.partBytes == 50 && back.width == 3 && back.dataTag == 0x0A0B0C0D);
	SIM_EXPECT(!back.hasCrc);
}


// START with a CRC: the 15-byte form, then the CRC-32 0xDEADBEEF (EF BE AD DE). That is 19 bytes, and the decoder takes the longer form.
void TestStartWithCrcBytes() {
	RequestWire::StartFields start;
	start.number = 0x0102;
	start.tag = 0x03;
	start.size = 0x01020304;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = 0x0A0B0C0D;
	start.hasCrc = true;
	start.crc = 0xDEADBEEF;

	std::array<uint8, 32> out{};
	std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(out));
	const std::array<uint8, 19> want = {
		0x06, 0x02, 0x01, 0x03, 0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A, 0xEF, 0xBE, 0xAD, 0xDE};
	SIM_EXPECT(length == 19);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::StartFields back;
	SIM_EXPECT(RequestWire::DecodeStart(std::span<const uint8>(want.data(), want.size()), back));
	SIM_EXPECT(back.hasCrc && back.crc == 0xDEADBEEF);
}


// A START the encoder refuses: a width of 0 or 5, a part size of 0, and an output that is too short. Nothing is written for them.
void TestStartRefused() {
	RequestWire::StartFields start;
	start.number = 1;
	start.partBytes = 50;
	std::array<uint8, 32> out{};
	start.width = 0;
	SIM_EXPECT(RequestWire::EncodeStart(start, std::span<uint8>(out)) == 0);
	start.width = 5;
	SIM_EXPECT(RequestWire::EncodeStart(start, std::span<uint8>(out)) == 0);
	start.width = 1;
	start.partBytes = 0;
	SIM_EXPECT(RequestWire::EncodeStart(start, std::span<uint8>(out)) == 0);
	start.partBytes = 50;
	SIM_EXPECT(RequestWire::EncodeStart(start, std::span<uint8>(out.data(), 14)) == 0);
}


// A START the decoder refuses: another kind, a length that is neither form, a width of 0, and a part size of 0.
void TestStartDecodeRejects() {
	const std::array<uint8, 15> good = {0x06, 0x02, 0x01, 0x03, 0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A};
	RequestWire::StartFields back;
	std::array<uint8, 15> packet = good;
	packet[0] = 0x07;
	SIM_EXPECT(!RequestWire::DecodeStart(std::span<const uint8>(packet.data(), packet.size()), back));
	SIM_EXPECT(!RequestWire::DecodeStart(std::span<const uint8>(good.data(), 14), back));
	packet = good;
	packet[10] = 0;
	SIM_EXPECT(!RequestWire::DecodeStart(std::span<const uint8>(packet.data(), packet.size()), back));
	packet = good;
	packet[8] = 0;
	packet[9] = 0;
	SIM_EXPECT(!RequestWire::DecodeStart(std::span<const uint8>(packet.data(), packet.size()), back));
}


// ASK with width 3: 07, number 0x0001 (01 00), tag 07, flags done and resume (03), dataTag 0x11223344 (44 33 22 11), count 2, then the
// ranges: first 0x000100 (00 01 00) and length 16 (10 00), then first 5 (05 00 00) and length 1 (01 00). That is 20 bytes.
void TestAskBytesWidthThree() {
	RequestWire::AskFields ask;
	ask.number = 0x0001;
	ask.tag = 0x07;
	ask.flags = RequestWire::AskDoneFlag | RequestWire::AskResumeFlag;
	ask.dataTag = 0x11223344;
	const std::array<PartRange, 2> ranges = {PartRange{0x000100, 16}, PartRange{5, 1}};

	std::array<uint8, 32> out{};
	std::size_t length = RequestWire::EncodeAsk(ask, std::span<const PartRange>(ranges), 3, std::span<uint8>(out));
	const std::array<uint8, 20> want = {
		0x07, 0x01, 0x00, 0x07, 0x03, 0x44, 0x33, 0x22, 0x11, 0x02, 0x00, 0x01, 0x00, 0x10, 0x00, 0x05, 0x00, 0x00, 0x01, 0x00};
	SIM_EXPECT(length == 20);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::AskFields back;
	std::array<PartRange, 4> got{};
	SIM_EXPECT(RequestWire::DecodeAsk(std::span<const uint8>(want.data(), want.size()), 3, back, std::span<PartRange>(got)));
	SIM_EXPECT(back.number == 1 && back.tag == 7 && back.flags == 3 && back.dataTag == 0x11223344 && back.count == 2);
	SIM_EXPECT(got[0].first == 0x000100 && got[0].length == 16);
	SIM_EXPECT(got[1].first == 5 && got[1].length == 1);
}


// ASK with no ranges and the done flag only: 07, number 0x0001, tag 07, flags 01, dataTag, count 0. That is 10 bytes.
void TestAskDoneWithoutRanges() {
	RequestWire::AskFields ask;
	ask.number = 0x0001;
	ask.tag = 0x07;
	ask.flags = RequestWire::AskDoneFlag;
	ask.dataTag = 0x11223344;
	std::array<uint8, 16> out{};
	std::size_t length = RequestWire::EncodeAsk(ask, std::span<const PartRange>(), 1, std::span<uint8>(out));
	const std::array<uint8, 10> want = {0x07, 0x01, 0x00, 0x07, 0x01, 0x44, 0x33, 0x22, 0x11, 0x00};
	SIM_EXPECT(length == 10);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::AskFields back;
	std::array<PartRange, 1> got{};
	SIM_EXPECT(RequestWire::DecodeAsk(std::span<const uint8>(want.data(), want.size()), 1, back, std::span<PartRange>(got)));
	SIM_EXPECT(back.count == 0 && (back.flags & RequestWire::AskDoneFlag) != 0);
}


// ASK refusals: a range of length 0, a first part that the width does not hold, a width of 0, and a packet whose count byte disagrees with
// its bytes, or which holds more ranges than the span.
void TestAskRejects() {
	RequestWire::AskFields ask;
	ask.number = 1;
	ask.tag = 1;
	std::array<uint8, 32> out{};
	const std::array<PartRange, 1> zeroLength = {PartRange{5, 0}};
	SIM_EXPECT(RequestWire::EncodeAsk(ask, std::span<const PartRange>(zeroLength), 1, std::span<uint8>(out)) == 0);
	const std::array<PartRange, 1> tooWide = {PartRange{256, 1}};
	SIM_EXPECT(RequestWire::EncodeAsk(ask, std::span<const PartRange>(tooWide), 1, std::span<uint8>(out)) == 0);
	const std::array<PartRange, 1> fits = {PartRange{256, 1}};
	SIM_EXPECT(RequestWire::EncodeAsk(ask, std::span<const PartRange>(fits), 2, std::span<uint8>(out)) == 14);
	SIM_EXPECT(RequestWire::EncodeAsk(ask, std::span<const PartRange>(fits), 0, std::span<uint8>(out)) == 0);

	const std::array<uint8, 13> counted = {0x07, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00};
	std::array<PartRange, 4> got{};
	SIM_EXPECT(RequestWire::DecodeAsk(std::span<const uint8>(counted.data(), counted.size()), 1, ask, std::span<PartRange>(got)));
	std::array<uint8, 13> badCount = counted;
	badCount[9] = 2;
	SIM_EXPECT(!RequestWire::DecodeAsk(std::span<const uint8>(badCount.data(), badCount.size()), 1, ask, std::span<PartRange>(got)));
	std::array<uint8, 13> zeroRange = counted;
	zeroRange[11] = 0;
	zeroRange[12] = 0;
	SIM_EXPECT(!RequestWire::DecodeAsk(std::span<const uint8>(zeroRange.data(), zeroRange.size()), 1, ask, std::span<PartRange>(got)));
	std::array<PartRange, 0> none{};
	SIM_EXPECT(!RequestWire::DecodeAsk(std::span<const uint8>(counted.data(), counted.size()), 1, ask, std::span<PartRange>(none)));
}


// PART with a 3-byte index: 08, number 0x0001 (01 00), tag 07, index 0x000102 (02 01 00), then the data AA BB. That is 9 bytes.
void TestPartBytesThreeByteIndex() {
	RequestWire::PartFields part;
	part.number = 0x0001;
	part.tag = 0x07;
	part.index = 0x000102;
	const std::array<uint8, 2> data = {0xAA, 0xBB};

	std::array<uint8, 16> out{};
	std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data), 3, std::span<uint8>(out));
	const std::array<uint8, 9> want = {0x08, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00, 0xAA, 0xBB};
	SIM_EXPECT(length == 9);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::PartFields back;
	std::span<const uint8> bytes;
	SIM_EXPECT(RequestWire::DecodePart(std::span<const uint8>(want.data(), want.size()), 3, back, bytes));
	SIM_EXPECT(back.number == 1 && back.tag == 7 && back.index == 0x000102);
	SIM_EXPECT(bytes.size() == 2 && bytes[0] == 0xAA && bytes[1] == 0xBB);
}


// The sender reads the part into the packet at the place the part takes, then encodes it there. The same PART as above, with the data
// already at offset 5 of out, must encode to the same bytes as when the data comes from another buffer.
void TestPartEncodedInPlace() {
	RequestWire::PartFields part;
	part.number = 0x0001;
	part.tag = 0x07;
	part.index = 0x000102;
	const std::array<uint8, 9> want = {0x08, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00, 0xAA, 0xBB};

	std::array<uint8, 16> out{};
	out[7] = 0xAA;
	out[8] = 0xBB;
	std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(out.data() + 7, 2), 3, std::span<uint8>(out));
	SIM_EXPECT(length == 9);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));
}


// PART refusals: an index that the width does not hold, an empty part, a width of 0, an output that is too short, and a packet with no data
// after its index.
void TestPartRefusedAndMalformed() {
	RequestWire::PartFields part;
	part.index = 0x1000000;
	const std::array<uint8, 1> data = {0x55};
	std::array<uint8, 16> out{};
	SIM_EXPECT(RequestWire::EncodePart(part, std::span<const uint8>(data), 3, std::span<uint8>(out)) == 0);
	part.index = 0xFFFFFF;
	SIM_EXPECT(RequestWire::EncodePart(part, std::span<const uint8>(data), 3, std::span<uint8>(out)) == 8);
	SIM_EXPECT(RequestWire::EncodePart(part, std::span<const uint8>(), 3, std::span<uint8>(out)) == 0);
	SIM_EXPECT(RequestWire::EncodePart(part, std::span<const uint8>(data), 0, std::span<uint8>(out)) == 0);
	SIM_EXPECT(RequestWire::EncodePart(part, std::span<const uint8>(data), 3, std::span<uint8>(out.data(), 7)) == 0);

	const std::array<uint8, 7> noData = {0x08, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00};
	RequestWire::PartFields back;
	std::span<const uint8> bytes;
	SIM_EXPECT(!RequestWire::DecodePart(std::span<const uint8>(noData.data(), noData.size()), 3, back, bytes));
}


// The part number's width: 1 byte up to 255, 2 up to 65535, 3 up to 0xFFFFFF, and 4 for every larger index. A 16 MiB transfer in 50-byte
// parts has indices up to 335543, which need 3 bytes.
void TestPartWidthFor() {
	SIM_EXPECT(RequestWire::PartWidthFor(0) == 1);
	SIM_EXPECT(RequestWire::PartWidthFor(255) == 1);
	SIM_EXPECT(RequestWire::PartWidthFor(256) == 2);
	SIM_EXPECT(RequestWire::PartWidthFor(65535) == 2);
	SIM_EXPECT(RequestWire::PartWidthFor(65536) == 3);
	SIM_EXPECT(RequestWire::PartWidthFor(335543) == 3);
	SIM_EXPECT(RequestWire::PartWidthFor(0xFFFFFF) == 3);
	SIM_EXPECT(RequestWire::PartWidthFor(0x1000000) == 4);
	SIM_EXPECT(RequestWire::PartWidthFor(0xFFFFFFFFu) == 4);
}


// END without a CRC: 09, number 0x0001, tag 07, code 0 (done). That is 5 bytes.
void TestEndWithoutCrcBytes() {
	RequestWire::EndFields end;
	end.number = 0x0001;
	end.tag = 0x07;
	end.code = RequestWire::CodeOk;
	std::array<uint8, 16> out{};
	std::size_t length = RequestWire::EncodeEnd(end, std::span<uint8>(out));
	const std::array<uint8, 5> want = {0x09, 0x01, 0x00, 0x07, 0x00};
	SIM_EXPECT(length == 5);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::EndFields back;
	SIM_EXPECT(RequestWire::DecodeEnd(std::span<const uint8>(want.data(), want.size()), back));
	SIM_EXPECT(back.code == 0 && !back.hasCrc);
}


// END with a CRC and the data-changed code: 09, number 0x0001, tag 07, code 07, then the CRC-32 0x12345678 (78 56 34 12). That is 9 bytes.
void TestEndWithCrcBytes() {
	RequestWire::EndFields end;
	end.number = 0x0001;
	end.tag = 0x07;
	end.code = RequestWire::CodeDataChanged;
	end.hasCrc = true;
	end.crc = 0x12345678;
	std::array<uint8, 16> out{};
	std::size_t length = RequestWire::EncodeEnd(end, std::span<uint8>(out));
	const std::array<uint8, 9> want = {0x09, 0x01, 0x00, 0x07, 0x07, 0x78, 0x56, 0x34, 0x12};
	SIM_EXPECT(length == 9);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::EndFields back;
	SIM_EXPECT(RequestWire::DecodeEnd(std::span<const uint8>(want.data(), want.size()), back));
	SIM_EXPECT(back.code == RequestWire::CodeDataChanged && back.hasCrc && back.crc == 0x12345678);
	const std::array<uint8, 6> badLength = {0x09, 0x01, 0x00, 0x07, 0x07, 0x78};
	SIM_EXPECT(!RequestWire::DecodeEnd(std::span<const uint8>(badLength.data(), badLength.size()), back));
	SIM_EXPECT(RequestWire::EncodeEnd(end, std::span<uint8>(out.data(), 8)) == 0);
}


// The upload kinds follow the download kinds, one value each, and each one is the twin of its download kind.
static_assert(RequestWire::KindEnd + 1 == RequestWire::KindUploadAsk);
static_assert(RequestWire::KindUploadAsk == 0x0A);
static_assert(RequestWire::KindUploadPart == 0x0B);


// UPLOAD ASK with width 3: the same bytes as an ASK, with kind 0A.
void TestUploadAskBytesWidthThree() {
	RequestWire::AskFields ask;
	ask.number = 0x0001;
	ask.tag = 0x07;
	ask.flags = RequestWire::AskDoneFlag | RequestWire::AskResumeFlag;
	ask.dataTag = 0x11223344;
	const std::array<PartRange, 2> ranges = {PartRange{0x000100, 16}, PartRange{5, 1}};

	std::array<uint8, 32> out{};
	std::size_t length = RequestWire::EncodeUploadAsk(ask, std::span<const PartRange>(ranges), 3, std::span<uint8>(out));
	const std::array<uint8, 20> want = {
		0x0A, 0x01, 0x00, 0x07, 0x03, 0x44, 0x33, 0x22, 0x11, 0x02, 0x00, 0x01, 0x00, 0x10, 0x00, 0x05, 0x00, 0x00, 0x01, 0x00};
	SIM_EXPECT(length == 20);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::AskFields back;
	std::array<PartRange, 4> got{};
	SIM_EXPECT(RequestWire::DecodeUploadAsk(std::span<const uint8>(want.data(), want.size()), 3, back, std::span<PartRange>(got)));
	SIM_EXPECT(back.number == 1 && back.tag == 7 && back.flags == 3 && back.dataTag == 0x11223344 && back.count == 2);
	SIM_EXPECT(got[0].first == 0x000100 && got[0].length == 16);
	SIM_EXPECT(got[1].first == 5 && got[1].length == 1);
}


// UPLOAD PART with a 3-byte index: 0B, number 0x0001, tag 07, index 0x000102 (02 01 00), then the data AA BB. That is 9 bytes.
void TestUploadPartBytesThreeByteIndex() {
	RequestWire::PartFields part;
	part.number = 0x0001;
	part.tag = 0x07;
	part.index = 0x000102;
	const std::array<uint8, 2> data = {0xAA, 0xBB};

	std::array<uint8, 16> out{};
	std::size_t length = RequestWire::EncodeUploadPart(part, std::span<const uint8>(data), 3, std::span<uint8>(out));
	const std::array<uint8, 9> want = {0x0B, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00, 0xAA, 0xBB};
	SIM_EXPECT(length == 9);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::PartFields back;
	std::span<const uint8> bytes;
	SIM_EXPECT(RequestWire::DecodeUploadPart(std::span<const uint8>(want.data(), want.size()), 3, back, bytes));
	SIM_EXPECT(back.number == 1 && back.tag == 7 && back.index == 0x000102);
	SIM_EXPECT(bytes.size() == 2 && bytes[0] == 0xAA && bytes[1] == 0xBB);
	SIM_EXPECT(RequestWire::EncodeUploadPart(part, std::span<const uint8>(), 3, std::span<uint8>(out)) == 0);
}


// Each upload kind refuses the packets of the download kind it twins, and the download kinds refuse the upload kinds: a layer that carries
// both cannot take one packet for the other.
void TestWrongKindsRefused() {
	const std::array<uint8, 10> askDone = {0x07, 0x01, 0x00, 0x07, 0x01, 0x44, 0x33, 0x22, 0x11, 0x00};
	const std::array<uint8, 10> uploadAskDone = {0x0A, 0x01, 0x00, 0x07, 0x01, 0x44, 0x33, 0x22, 0x11, 0x00};
	const std::array<uint8, 9> part = {0x08, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00, 0xAA, 0xBB};
	const std::array<uint8, 9> uploadPart = {0x0B, 0x01, 0x00, 0x07, 0x02, 0x01, 0x00, 0xAA, 0xBB};
	std::array<PartRange, 1> got{};
	RequestWire::AskFields ask{};
	RequestWire::PartFields partFields{};
	std::span<const uint8> bytes;

	SIM_EXPECT(RequestWire::DecodeUploadAsk(std::span<const uint8>(uploadAskDone.data(), uploadAskDone.size()), 1, ask, std::span<PartRange>(got)));
	SIM_EXPECT(!RequestWire::DecodeUploadAsk(std::span<const uint8>(askDone.data(), askDone.size()), 1, ask, std::span<PartRange>(got)));
	SIM_EXPECT(!RequestWire::DecodeAsk(std::span<const uint8>(uploadAskDone.data(), uploadAskDone.size()), 1, ask, std::span<PartRange>(got)));
	SIM_EXPECT(RequestWire::DecodeAsk(std::span<const uint8>(askDone.data(), askDone.size()), 1, ask, std::span<PartRange>(got)));

	SIM_EXPECT(RequestWire::DecodeUploadPart(std::span<const uint8>(uploadPart.data(), uploadPart.size()), 1, partFields, bytes));
	SIM_EXPECT(!RequestWire::DecodeUploadPart(std::span<const uint8>(part.data(), part.size()), 1, partFields, bytes));
	SIM_EXPECT(!RequestWire::DecodePart(std::span<const uint8>(uploadPart.data(), uploadPart.size()), 1, partFields, bytes));
	SIM_EXPECT(RequestWire::DecodePart(std::span<const uint8>(part.data(), part.size()), 1, partFields, bytes));
}


// The START tail of an upload request: size(4) partBytes(2) width(1) dataTag(4), 11 bytes, and crc(4) after it when the source knows the CRC
// (15 bytes). The number and tag are the request's own, so the tail carries none. Here the tail of 50-byte parts, width 3, size 0x01020304 and
// dataTag 0x0A0B0C0D is 04 03 02 01 32 00 03 0D 0C 0B 0A.
void TestUploadTailBytes() {
	RequestWire::StartFields start;
	start.size = 0x01020304;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = 0x0A0B0C0D;

	std::array<uint8, 32> out{};
	std::size_t length = RequestWire::EncodeUploadTail(start, std::span<uint8>(out));
	const std::array<uint8, 11> want = {0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A};
	SIM_EXPECT(length == 11);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), want));

	RequestWire::StartFields back;
	SIM_EXPECT(RequestWire::DecodeUploadTail(std::span<const uint8>(want.data(), want.size()), back));
	SIM_EXPECT(back.size == 0x01020304 && back.partBytes == 50 && back.width == 3 && back.dataTag == 0x0A0B0C0D && !back.hasCrc);

	start.hasCrc = true;
	start.crc = 0xDEADBEEF;
	length = RequestWire::EncodeUploadTail(start, std::span<uint8>(out));
	const std::array<uint8, 15> wantCrc = {0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A, 0xEF, 0xBE, 0xAD, 0xDE};
	SIM_EXPECT(length == 15);
	SIM_EXPECT(SameBytes(std::span<const uint8>(out.data(), length), wantCrc));
	SIM_EXPECT(RequestWire::DecodeUploadTail(std::span<const uint8>(wantCrc.data(), wantCrc.size()), back));
	SIM_EXPECT(back.hasCrc && back.crc == 0xDEADBEEF);
	SIM_EXPECT(RequestWire::EncodeUploadTail(start, std::span<uint8>(out.data(), 14)) == 0);
}


// A request with an upload: the header 01 number tag, the user body of two bytes, then the tail. The tail is the 11 bytes after the body, and
// it decodes to the START fields of the upload.
void TestUploadRequestCarriesTailAfterBody() {
	RequestWire::StartFields start;
	start.size = 0x01020304;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = 0x0A0B0C0D;
	std::array<uint8, 5 + 2 + 11> packet = {0x01, 0x05, 0x00, 0x09, 0x00, 0xAB, 0xCD, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	const std::size_t length = RequestWire::EncodeUploadTail(start, std::span<uint8>(packet.data() + 7, 11));
	SIM_EXPECT(length == 11);

	RequestWire::StartFields back;
	SIM_EXPECT(RequestWire::DecodeUploadTail(std::span<const uint8>(packet.data() + 7, 11), back));
	SIM_EXPECT(back.size == 0x01020304 && back.partBytes == 50 && back.width == 3 && back.dataTag == 0x0A0B0C0D);
	SIM_EXPECT(packet[5] == 0xAB && packet[6] == 0xCD);
}


// A tail the decoder refuses: a length that is neither form, a width of 0 or 5, and a part size of 0.
void TestUploadTailRejects() {
	const std::array<uint8, 11> good = {0x04, 0x03, 0x02, 0x01, 0x32, 0x00, 0x03, 0x0D, 0x0C, 0x0B, 0x0A};
	RequestWire::StartFields back;
	SIM_EXPECT(!RequestWire::DecodeUploadTail(std::span<const uint8>(good.data(), 10), back));
	SIM_EXPECT(!RequestWire::DecodeUploadTail(std::span<const uint8>(good.data(), 12), back));
	std::array<uint8, 11> packet = good;
	packet[6] = 0;
	SIM_EXPECT(!RequestWire::DecodeUploadTail(std::span<const uint8>(packet.data(), packet.size()), back));
	packet = good;
	packet[6] = 5;
	SIM_EXPECT(!RequestWire::DecodeUploadTail(std::span<const uint8>(packet.data(), packet.size()), back));
	packet = good;
	packet[4] = 0;
	packet[5] = 0;
	SIM_EXPECT(!RequestWire::DecodeUploadTail(std::span<const uint8>(packet.data(), packet.size()), back));
}


int main() {
	TestDataChangedReadsAsInvalidData();
	TestStartWithoutCrcBytes();
	TestStartWithCrcBytes();
	TestStartRefused();
	TestStartDecodeRejects();
	TestAskBytesWidthThree();
	TestAskDoneWithoutRanges();
	TestAskRejects();
	TestPartBytesThreeByteIndex();
	TestPartEncodedInPlace();
	TestPartRefusedAndMalformed();
	TestPartWidthFor();
	TestEndWithoutCrcBytes();
	TestEndWithCrcBytes();
	TestUploadAskBytesWidthThree();
	TestUploadPartBytesThreeByteIndex();
	TestWrongKindsRefused();
	TestUploadTailBytes();
	TestUploadRequestCarriesTailAfterBody();
	TestUploadTailRejects();
	return SimFinish("TestVubTransferWire");
}
