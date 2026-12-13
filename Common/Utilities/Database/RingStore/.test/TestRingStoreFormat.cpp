#include <Utilities/Database/RingStore/Format.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <array>
#include <cstdio>
#include <span>


// The on-flash format, checked against bytes written out by hand: the 32-byte sector header of sequence 7 in format version 2, and in
// version 1 with the time 0x0102030405060708 that version 2 no longer writes; the refusals; the slot arithmetic; the CRC against the
// check value of "123456789"; and the concept that admits only the storable records.


namespace {


using namespace RingStoreTest;


// Two records that the concept must refuse: a copy constructor makes one not trivially copyable, and a virtual function makes one
// not standard layout.
struct CopyingRecord {
	CopyingRecord() = default;
	CopyingRecord(const CopyingRecord&) {}
	int value = 0;
};


struct VirtualRecord {
	virtual void Name() {}
	int value = 0;
};


static_assert(RingStore::StorableRecord<Sample>, "the test record is storable");
static_assert(!RingStore::StorableRecord<CopyingRecord>, "a copying record is refused");
static_assert(!RingStore::StorableRecord<VirtualRecord>, "a virtual record is refused");
static_assert(sizeof(Sample) + RingStore::slotChecksumBytes == 36U, "a slot of the test record is 36 bytes");
static_assert((4096U - RingStore::sectorHeaderBytes) / (sizeof(Sample) + RingStore::slotChecksumBytes) == 112U,
	"a 4 KB sector holds 112 slots of the test record");


// The header of sequence 7, written out byte by byte, in format version 1 or 2. Version 1 keeps the first record's time
// 0x0102030405060708 in bytes 12 to 19; version 2 has zeros there. The CRC is the reference CRC of the first 20 bytes, so the
// expectation shares nothing with the encoder.
std::array<uint8, 32> HandWrittenHeader(uint8 version) {
	std::array<uint8, 32> bytes {};
	bytes[0] = 0x52;
	bytes[1] = 0x52;
	bytes[2] = 0x4C;
	bytes[3] = 0x47;
	bytes[4] = version;
	bytes[5] = 0x00;
	bytes[6] = 0x20;
	bytes[7] = 0x00;
	bytes[8] = 0x07;
	bytes[9] = 0x00;
	bytes[10] = 0x00;
	bytes[11] = 0x00;
	if (version == 1) {
		bytes[12] = 0x08;
		bytes[13] = 0x07;
		bytes[14] = 0x06;
		bytes[15] = 0x05;
		bytes[16] = 0x04;
		bytes[17] = 0x03;
		bytes[18] = 0x02;
		bytes[19] = 0x01;
	}

	uint32 checksum = ReferenceCrc32(std::span<const uint8>(bytes.data(), 20));
	bytes[20] = static_cast<uint8>(checksum & 0xFFU);
	bytes[21] = static_cast<uint8>((checksum >> 8U) & 0xFFU);
	bytes[22] = static_cast<uint8>((checksum >> 16U) & 0xFFU);
	bytes[23] = static_cast<uint8>((checksum >> 24U) & 0xFFU);
	return bytes;
}


void TestChecksumCheckValue() {
	std::array<uint8, 9> text = { 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39 };
	RING_STORE_EQ(RingStore::ComputeChecksum(text), 0xCBF43926U);
	RING_STORE_EQ(ReferenceCrc32(text), 0xCBF43926U);
}


void TestChecksumMatchesReference() {
	std::array<uint8, 33> pattern {};
	for (uint32 index = 0; index < pattern.size(); index++) {
		pattern[index] = static_cast<uint8>(index * 37U + 11U);
	}

	RING_STORE_EQ(RingStore::ComputeChecksum(pattern), ReferenceCrc32(pattern));
	RING_STORE_EQ(RingStore::ComputeChecksum(std::span<const uint8>(pattern.data(), 1)), ReferenceCrc32(std::span<const uint8>(pattern.data(), 1)));
}


void TestEncodedHeaderBytes() {
	std::array<uint8, 32> expected = HandWrittenHeader(2);
	std::array<uint8, 32> encoded = RingStore::EncodeSectorHeader(32, 7);
	for (uint32 index = 0; index < expected.size(); index++) {
		RING_STORE_EQ(encoded[index], expected[index]);
	}
}


// A version 2 header and a version 1 header both decode: the version 1 header's time is ignored, and the sequence is read from both.
void TestHeaderDecodes() {
	std::array<uint8, 32> version2 = HandWrittenHeader(2);
	RingStore::SectorHeader header;
	RING_STORE_TRUE(RingStore::DecodeSectorHeader(version2, 32, header));
	RING_STORE_EQ(header.sequence, 7U);

	std::array<uint8, 32> version1 = HandWrittenHeader(1);
	header.sequence = 0;
	RING_STORE_TRUE(RingStore::DecodeSectorHeader(version1, 32, header));
	RING_STORE_EQ(header.sequence, 7U);
}


// A version 3 header is refused: the reader knows versions 1 and 2 only. Its CRC is recomputed, so only the version is wrong.
void TestUnknownVersionRefused() {
	std::array<uint8, 32> bytes = HandWrittenHeader(2);
	bytes[4] = 3;
	uint32 checksum = ReferenceCrc32(std::span<const uint8>(bytes.data(), 20));
	bytes[20] = static_cast<uint8>(checksum & 0xFFU);
	bytes[21] = static_cast<uint8>((checksum >> 8U) & 0xFFU);
	bytes[22] = static_cast<uint8>((checksum >> 16U) & 0xFFU);
	bytes[23] = static_cast<uint8>((checksum >> 24U) & 0xFFU);
	RingStore::SectorHeader header;
	RING_STORE_TRUE(!RingStore::DecodeSectorHeader(bytes, 32, header));
}


// Each single-byte change of a field is refused: the magic, the version, the record size, the sequence, the time, the CRC, and a
// record size that is not the reader's.
void TestHeaderRefusals() {
	const uint32 offsets[] = { 0, 4, 6, 8, 12, 20 };
	for (uint32 offset : offsets) {
		std::array<uint8, 32> bytes = HandWrittenHeader(1);
		bytes[offset] = static_cast<uint8>(bytes[offset] ^ 0x01U);
		RingStore::SectorHeader header;
		RING_STORE_TRUE(!RingStore::DecodeSectorHeader(bytes, 32, header));
	}

	std::array<uint8, 32> good = HandWrittenHeader(2);
	RingStore::SectorHeader header;
	RING_STORE_TRUE(!RingStore::DecodeSectorHeader(good, 36, header));
	RING_STORE_TRUE(!RingStore::DecodeSectorHeader(std::span<const uint8>(good.data(), 31), 32, header));
}


// Sequence 0 is refused: the store numbers its sectors from 1, so a header of sequence 0 is damaged.
void TestSequenceZeroRefused() {
	std::array<uint8, 32> bytes = RingStore::EncodeSectorHeader(32, 0);
	RingStore::SectorHeader header;
	RING_STORE_TRUE(!RingStore::DecodeSectorHeader(bytes, 32, header));
}


void TestErasedBlankRule() {
	std::array<uint8, 8> erased {};
	erased.fill(0xFF);
	RING_STORE_TRUE(RingStore::IsErased(erased));
	erased[5] = 0xFE;
	RING_STORE_TRUE(!RingStore::IsErased(erased));
}


}


int main() {
	TestChecksumCheckValue();
	TestChecksumMatchesReference();
	TestEncodedHeaderBytes();
	TestHeaderDecodes();
	TestUnknownVersionRefused();
	TestHeaderRefusals();
	TestSequenceZeroRefused();
	TestErasedBlankRule();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreFormat: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreFormat: all checks passed\n");
	return 0;
}
