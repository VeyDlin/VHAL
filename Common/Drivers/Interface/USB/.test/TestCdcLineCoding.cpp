#include <VHAL.h>
#include "SimAssert.h"
#include <Drivers/Interface/USB/Class/CDC/USBCdcProtocol.h>
#include <array>
#include <cstddef>
#include <span>


// The 7-byte line coding block of SET_LINE_CODING and GET_LINE_CODING against the bytes the PSTN devices specification 1.2 gives for
// its line coding data structure (section 6.3.11): dwDTERate as a 32-bit little-endian rate in bit/s, then bCharFormat (0 one stop bit,
// 1 one and a half, 2 two), bParityType (0 none, 1 odd, 2 even, 3 mark, 4 space) and bDataBits, one byte each. The bytes below are
// written by hand from that layout.


namespace {


template<std::size_t Size>
void ExpectBytes(const std::array<uint8, Size>& actual, const std::array<uint8, Size>& expected) {
	for (std::size_t index = 0; index < Size; index++) {
		SIM_EXPECT_EQ(actual[index], expected[index]);
	}
}


// The default line coding: 115200 bit/s is 0x0001C200, one stop bit, no parity, 8 data bits.
void TestDefaultLineCoding() {
	USBCdcLineCoding coding;
	constexpr std::array<uint8, USBCdcLineCodingSize> expected = { 0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08 };
	ExpectBytes(USBCdcEncodeLineCoding(coding), expected);
}


// 9600 bit/s is 0x00002580; two stop bits, even parity, 7 data bits.
void TestEncodeLowRate() {
	USBCdcLineCoding coding;
	coding.dteRate = 9600;
	coding.stopBits = 2;
	coding.parity = 2;
	coding.dataBits = 7;
	constexpr std::array<uint8, USBCdcLineCodingSize> expected = { 0x80, 0x25, 0x00, 0x00, 0x02, 0x02, 0x07 };
	ExpectBytes(USBCdcEncodeLineCoding(coding), expected);
}


// Every byte of the rate is distinct, so a swapped or shifted field fails.
void TestEncodeHighRate() {
	USBCdcLineCoding coding;
	coding.dteRate = 0x12345678;
	coding.stopBits = 1;
	coding.parity = 4;
	coding.dataBits = 16;
	constexpr std::array<uint8, USBCdcLineCodingSize> expected = { 0x78, 0x56, 0x34, 0x12, 0x01, 0x04, 0x10 };
	ExpectBytes(USBCdcEncodeLineCoding(coding), expected);
}


// The block a host sends decodes to the fields it encodes, and encoding the decoded fields gives the same bytes back.
void TestDecodeLineCoding() {
	constexpr std::array<uint8, USBCdcLineCodingSize> wire = { 0x80, 0x25, 0x00, 0x00, 0x02, 0x02, 0x07 };
	USBCdcLineCoding coding = USBCdcDecodeLineCoding(std::span<const uint8>(wire));
	SIM_EXPECT_EQ(coding.dteRate, 9600u);
	SIM_EXPECT_EQ(coding.stopBits, 2);
	SIM_EXPECT_EQ(coding.parity, 2);
	SIM_EXPECT_EQ(coding.dataBits, 7);
	ExpectBytes(USBCdcEncodeLineCoding(coding), wire);
}


// A rate with the top bit set is not sign-extended on decode.
void TestDecodeTopBit() {
	constexpr std::array<uint8, USBCdcLineCodingSize> wire = { 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x08 };
	USBCdcLineCoding coding = USBCdcDecodeLineCoding(std::span<const uint8>(wire));
	SIM_EXPECT_EQ(coding.dteRate, 0x80000000u);
}


}


int main() {
	TestDefaultLineCoding();
	TestEncodeLowRate();
	TestEncodeHighRate();
	TestDecodeLineCoding();
	TestDecodeTopBit();
	return SimTest::Finish("TestCdcLineCoding");
}
