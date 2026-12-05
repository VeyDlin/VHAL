#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// The script of section 4, its head and rows hand-computed from the format: the camera table is 41 bytes, the packed rows are
// exact, and the typed builder writes the same bytes as the raw builder.


constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
constexpr auto Measured = RegisterDescriptor<uint16>(0x68, 0x3B).ReadWrite();
constexpr auto IntStatus = RegisterDescriptor<uint8>(0x68, 0x1D).ReadWrite().ReadClears();


// The camera table of section 4: ten pairs in two write lists of five, with a delay between them. Size: head 4, two rows of
// 2 + 3 x 5 = 17, one delay of 3: 4 + 17 + 3 + 17 = 41.
constexpr RegisterScript<41> Camera = RawScript<0x3C, 16, 8>()
	.Pairs({
		{ 0x0103, 0x01 },
		{ 0x0100, 0x00 },
		{ 0x3008, 0x82 },
		{ 0x3103, 0x11 },
		{ 0x3017, 0xFF }
	})
	.Delay(10)
	.Pairs({
		{ 0x3018, 0xFF },
		{ 0x3034, 0x1A },
		{ 0x3035, 0x21 },
		{ 0x3036, 0x69 },
		{ 0x3037, 0x13 }
	})
	.Build();


static_assert(Camera.size == 41);
static_assert(Camera.bytes[0] == 0x3C);
static_assert(Camera.bytes[1] == 0x00);
static_assert(Camera.bytes[2] == 37 && Camera.bytes[3] == 0);
static_assert(Camera.bytes[4] == 0x91);
static_assert(Camera.bytes[5] == 5);
static_assert(Camera.bytes[6] == 0x01 && Camera.bytes[7] == 0x03 && Camera.bytes[8] == 0x01);
static_assert(Camera.bytes[18] == 0x30 && Camera.bytes[19] == 0x17 && Camera.bytes[20] == 0xFF);
static_assert(Camera.bytes[21] == 0x40);
static_assert(Camera.bytes[22] == 0x00 && Camera.bytes[23] == 0x0A);
static_assert(Camera.bytes[24] == 0x91 && Camera.bytes[25] == 5);
static_assert(Camera.bytes[40] == 0x13);


static_assert(OpsOf(Camera) == ((1u << 9) | (1u << 4)));
static_assert(!UsesImageOf(Camera));


// A row that ends before its count byte is malformed: OpsOf returns 0 rather than reading past the stream.
constexpr std::array<uint8, 6> truncatedBurst{ 0x68, 0x00, 0x02, 0x00, 0x70, 0x00 };
static_assert(OpsOf(std::span<const uint8>(truncatedBurst.data(), truncatedBurst.size())) == 0);
constexpr std::array<uint8, 5> truncatedList{ 0x68, 0x00, 0x01, 0x00, 0x90 };
static_assert(OpsOf(std::span<const uint8>(truncatedList.data(), truncatedList.size())) == 0);


// A typed row and the same raw row are the same bytes. Both have a four-byte head and a three-byte write row.
constexpr RegisterScript<7> TypedWrite = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Config>(0x03)
	.Build();
constexpr RegisterScript<7> RawWrite = RawScript<0x68, 8, 8>()
	.Write(0x1A, 0x03)
	.Build();
static_assert(TypedWrite.bytes == RawWrite.bytes);
static_assert(TypedWrite.bytes[4] == 0x00 && TypedWrite.bytes[5] == 0x1A && TypedWrite.bytes[6] == 0x03);


// A little-endian 16-bit descriptor writes its value low byte first; the raw builder writes big-endian.
constexpr auto Little = RegisterDescriptor<uint16>(0x68, 0x10).Order(ByteOrder::little).ReadWrite();
constexpr RegisterScript<8> TypedLittle = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<Little>(0x1234)
	.Build();
constexpr RegisterScript<8> RawBig = RawScript<0x68, 8, 16>()
	.Write(0x10, 0x1234)
	.Build();
static_assert(TypedLittle.bytes[6] == 0x34 && TypedLittle.bytes[7] == 0x12);
static_assert(RawBig.bytes[6] == 0x12 && RawBig.bytes[7] == 0x34);
static_assert(OpsOf(TypedLittle) == (1u << 0));


// A slot row sets the image bit and carries the one-byte slot; the script uses the image.
constexpr RegisterScript<7> SlotWrite = ScriptBuilder<0x68, RegisterTable::Holding>()
	.WriteFromSlot<Config>(3)
	.Build();
static_assert(SlotWrite.bytes[4] == 0x08);
static_assert(SlotWrite.bytes[5] == 0x1A && SlotWrite.bytes[6] == 3);
static_assert(UsesImageOf(SlotWrite));


// Each op writes its own kind and its own fields. The size of each script is worked out from the row table.
constexpr RegisterScript<8> TypedVerified = ScriptBuilder<0x68, RegisterTable::Holding>().WriteVerified<Config>(0x03).Build();
constexpr RegisterScript<8> TypedExpect = ScriptBuilder<0x68, RegisterTable::Holding>().Expect<Config>(0x03).Build();
constexpr RegisterScript<8> TypedModify = ScriptBuilder<0x68, RegisterTable::Holding>().Modify<Config>(0x07, 0x03).Build();
constexpr RegisterScript<10> TypedPoll = ScriptBuilder<0x68, RegisterTable::Holding>().Poll<Config>(0x01, 0x01, 100).Build();
constexpr RegisterScript<12> TypedPollEvery = ScriptBuilder<0x68, RegisterTable::Holding>().PollEvery<Config>(0x01, 0x01, 100, 10).Build();
constexpr RegisterScript<7> TypedDelay = ScriptBuilder<0x68, RegisterTable::Holding>().Delay(10).Build();
constexpr RegisterScript<7> TypedBank = ScriptBuilder<0x68, RegisterTable::Holding>().Bank<Config>(0x01).Build();
constexpr std::array<uint8, 3> burstData{ 0x01, 0x02, 0x03 };
constexpr RegisterScript<10> TypedBurstWrite = ScriptBuilder<0x68, RegisterTable::Holding>().BurstWrite<Measured>(burstData).Build();
constexpr RegisterScript<7> TypedBurstRead = ScriptBuilder<0x68, RegisterTable::Holding>().BurstRead<Measured>(4).Build();

static_assert(TypedVerified.bytes[4] == 0x10);
static_assert(TypedExpect.bytes[4] == 0x20 && TypedExpect.bytes[7] == 0xFF);
static_assert(TypedModify.bytes[4] == 0x30 && TypedModify.bytes[6] == 0x07 && TypedModify.bytes[7] == 0x03);
static_assert(TypedPoll.bytes[4] == 0x50);
static_assert(TypedPoll.bytes[8] == 0x00 && TypedPoll.bytes[9] == 100);
static_assert(TypedPollEvery.bytes[4] == 0x54);
static_assert(TypedPollEvery.bytes[10] == 0x00 && TypedPollEvery.bytes[11] == 10);
static_assert(TypedDelay.bytes[4] == 0x40 && TypedDelay.bytes[5] == 0x00 && TypedDelay.bytes[6] == 10);
static_assert(TypedBank.bytes[4] == 0x80);
static_assert(TypedBurstWrite.bytes[4] == 0x72 && TypedBurstWrite.bytes[6] == 3);
static_assert(TypedBurstRead.bytes[4] == 0x62 && TypedBurstRead.bytes[6] == 4);
static_assert(OpsOf(TypedVerified) == (1u << 1));
static_assert(OpsOf(TypedExpect) == (1u << 2));
static_assert(OpsOf(TypedModify) == (1u << 3));
static_assert(OpsOf(TypedPoll) == (1u << 5));
static_assert(OpsOf(TypedPollEvery) == (1u << 5));
static_assert(OpsOf(TypedDelay) == (1u << 4));
static_assert(OpsOf(TypedBank) == (1u << 8));
static_assert(OpsOf(TypedBurstWrite) == (1u << 7));
static_assert(OpsOf(TypedBurstRead) == (1u << 6));


// A read-to-clear register is allowed as a plain write or a bank, but not as a read-compare step. The compile-fail snippets
// cover the refusal itself; this checks that the builder does not refuse a plain write.
constexpr RegisterScript<7> ClearWrite = ScriptBuilder<0x68, RegisterTable::Holding>()
	.Write<IntStatus>(0x01)
	.Build();


int main() {
	SimCheck(Camera.size == 41);
	SimCheck(OpsOf(Camera) == 0x210);
	SimCheck(!UsesImageOf(Camera));
	SimCheck(UsesImageOf(SlotWrite));
	SimCheck(OpsOf(SlotWrite) == 0x001);
	SimCheck(ClearWrite.bytes[5] == 0x1D);

	if (simFailures != 0) {
		std::printf("TestRegisterScript: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestRegisterScript: every check holds\n");
	return 0;
}
