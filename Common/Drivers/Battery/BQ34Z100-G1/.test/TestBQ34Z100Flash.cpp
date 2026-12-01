#include <VHAL.h>
#include <Drivers/Battery/BQ34Z100-G1/BQ34Z100.h>
#include <VhalCheck.h>
#include <cstddef>


// Host tests of the data flash word and dword accessors of the BQ34Z100 driver. The data flash values are big-endian in the 32-byte
// block: the high byte sits at the lower offset (BQ34Z100-G1 technical reference, data flash format). The accessors take the offset
// modulo 32, so an offset of 33 addresses the byte at 1. A field that does not fit in the block is not written and reads as 0.


namespace {


// A word is stored high byte first, and the neighbouring bytes stay as they were.
void CheckWordLayout() {
	BQ34Z100 gauge;
	gauge.SetFlashWord(11, 0x1234);
	const uint8* block = gauge.GetFlashBlockData();
	VHAL_CHECK_EQ(block[10], 0x00);
	VHAL_CHECK_EQ(block[11], 0x12);
	VHAL_CHECK_EQ(block[12], 0x34);
	VHAL_CHECK_EQ(block[13], 0x00);
	VHAL_CHECK_EQ(gauge.GetFlashWord(11), 0x1234);
}


// A dword is stored high byte first at offsets 0 to 3, and reads back as the same value.
void CheckDwordLayout() {
	BQ34Z100 gauge;
	gauge.SetFlashDword(0, 0x89ABCDEF);
	const uint8* block = gauge.GetFlashBlockData();
	VHAL_CHECK_EQ(block[0], 0x89);
	VHAL_CHECK_EQ(block[1], 0xAB);
	VHAL_CHECK_EQ(block[2], 0xCD);
	VHAL_CHECK_EQ(block[3], 0xEF);
	VHAL_CHECK_EQ(block[4], 0x00);
	VHAL_CHECK(gauge.GetFlashDword(0) == 0x89ABCDEFu);

	gauge.SetFlashDword(4, 0x00010203);
	VHAL_CHECK_EQ(block[4], 0x00);
	VHAL_CHECK_EQ(block[5], 0x01);
	VHAL_CHECK_EQ(block[6], 0x02);
	VHAL_CHECK_EQ(block[7], 0x03);
	VHAL_CHECK(gauge.GetFlashDword(4) == 0x00010203u);
	VHAL_CHECK(gauge.GetFlashDword(0) == 0x89ABCDEFu);
}


// The reads take the bytes of the block as they are, so a block read from the gauge decodes with the layout the writes use.
void CheckReadsDecodeBlockBytes() {
	BQ34Z100 gauge;
	uint8* block = gauge.GetFlashBlockData();
	block[20] = 0xFF;
	block[21] = 0x00;
	VHAL_CHECK_EQ(gauge.GetFlashWord(20), 0xFF00);
	block[24] = 0x80;
	block[25] = 0x00;
	block[26] = 0x00;
	block[27] = 0x01;
	VHAL_CHECK(gauge.GetFlashDword(24) == 0x80000001u);
}


// The offset is taken modulo 32: the word at 33 is the word at 1.
void CheckOffsetWrapsAt32() {
	BQ34Z100 gauge;
	gauge.SetFlashWord(33, 0xBEEF);
	const uint8* block = gauge.GetFlashBlockData();
	VHAL_CHECK_EQ(block[1], 0xBE);
	VHAL_CHECK_EQ(block[2], 0xEF);
	VHAL_CHECK_EQ(gauge.GetFlashWord(1), 0xBEEF);
}


// The gauge is the first member and the block its last, so guard[0] is the byte after the block. The gauge has no tail padding.
struct GuardedGauge {
	BQ34Z100 gauge;
	uint8 guard[8];
};


// A field that does not fit in the block is not written: the call returns outOfRange, and the block and the guard after it keep
// their values.
void CheckMisfitWritesLeaveBlock() {
	GuardedGauge holder{};
	uint8* block = holder.gauge.GetFlashBlockData();
	for (uint8 index = 0; index < 32; index++) {
		block[index] = 0x55;
	}
	for (uint8 index = 0; index < 8; index++) {
		holder.guard[index] = 0xA5;
	}

	VHAL_CHECK_EQ(holder.gauge.SetFlashWord(31, 0x1234), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(holder.gauge.SetFlashDword(29, 0x89ABCDEF), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(holder.gauge.SetFlashDword(30, 0x89ABCDEF), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(holder.gauge.SetFlashDword(31, 0x89ABCDEF), ResultStatus::outOfRange);

	for (uint8 index = 0; index < 32; index++) {
		VHAL_CHECK_EQ(block[index], 0x55);
	}
	for (uint8 index = 0; index < 8; index++) {
		VHAL_CHECK_EQ(holder.guard[index], 0xA5);
	}
}


// A field that does not fit in the block reads as 0, whatever the bytes at its offset hold.
void CheckMisfitReadsReturnZero() {
	BQ34Z100 gauge;
	uint8* block = gauge.GetFlashBlockData();
	for (uint8 index = 0; index < 32; index++) {
		block[index] = 0xFF;
	}

	VHAL_CHECK_EQ(gauge.GetFlashWord(31), 0);
	VHAL_CHECK(gauge.GetFlashDword(29) == 0u);
	VHAL_CHECK(gauge.GetFlashDword(30) == 0u);
	VHAL_CHECK(gauge.GetFlashDword(31) == 0u);
}


// A field that fits is written and read at its offset, and the call returns ok.
void CheckFittingFieldsReturnOk() {
	BQ34Z100 gauge;
	const uint8* block = gauge.GetFlashBlockData();

	VHAL_CHECK_EQ(gauge.SetFlashWord(30, 0xBEEF), ResultStatus::ok);
	VHAL_CHECK_EQ(block[30], 0xBE);
	VHAL_CHECK_EQ(block[31], 0xEF);
	VHAL_CHECK_EQ(gauge.GetFlashWord(30), 0xBEEF);

	VHAL_CHECK_EQ(gauge.SetFlashDword(28, 0x01020304), ResultStatus::ok);
	VHAL_CHECK_EQ(block[28], 0x01);
	VHAL_CHECK_EQ(block[31], 0x04);
	VHAL_CHECK(gauge.GetFlashDword(28) == 0x01020304u);
}


}


int main() {
	CheckWordLayout();
	CheckDwordLayout();
	CheckReadsDecodeBlockBytes();
	CheckOffsetWrapsAt32();
	CheckMisfitWritesLeaveBlock();
	CheckMisfitReadsReturnZero();
	CheckFittingFieldsReturnOk();
	return VhalCheck::Finish("TestBQ34Z100Flash");
}
