#include <VhalSystem.h>
#include <Protocols/I2cRegister/I2cRegisterView.h>
#include "FakeI2cSlave.h"
#include <VhalCheck.h>
#include <array>
#include <vector>


// The I2C register view. The expectations are written by hand from the wire format and the rules of the write and the read, not from the
// code under test.


uint8 flagValue = 0;
uint16 levelValue = 0;
int32 offsetValue = 0;
uint32 offsetGets = 0;
std::array<uint8, 4> blockValue{};
uint16 wideFirst = 0;
uint16 wideSecond = 0;
uint8 partialFirst = 0;
uint16 partialHidden = 0;
uint8 partialLast = 0;

enum class Wide : uint16 {
	first = 1,
	second = 2
};
uint32 committedCalls = 0;
std::vector<uint16> committedIds;


int32 ReadOffset() {
	offsetGets++;
	return offsetValue;
}


ResultStatus WriteOffset(int32 value) {
	offsetValue = value;
	return ResultStatus::ok;
}


void RecordCommitted(std::span<const uint16> ids) {
	committedCalls++;
	committedIds.assign(ids.begin(), ids.end());
}


enum class Register : uint16 {
	flag = 1,
	level = 2,
	offset = 3,
	block = 4
};


// The values sit at 0x00 (a uint8), 0x01 (a uint16), 0x03 (an int32 with a range), and 0x10 (a 4-byte array).
using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::flag>(Variable(&flagValue)).I2c(0x00)
		.Entry<Register::level>(Variable(&levelValue)).I2c(0x01)
		.Entry<Register::offset>(Computed(&ReadOffset, &WriteOffset)).Range(-1000, 1000).I2c(0x03)
		.Entry<Register::block>(Variable(&blockValue)).I2c(0x10);
}>;


using View = I2cRegisterView<Registers, FakeI2cSlave>;
using LittleView = I2cRegisterView<Registers, FakeI2cSlave, ByteOrder::little>;
using InterruptView = I2cRegisterView<Registers, FakeI2cSlave, ByteOrder::big, 1, 32, true>;
using SmallView = I2cRegisterView<Registers, FakeI2cSlave, ByteOrder::big, 1, 4>;


void ResetRegisters() {
	flagValue = 0x11;
	levelValue = 0x2233;
	offsetValue = 0;
	offsetGets = 0;
	blockValue = { 0xA0, 0xA1, 0xA2, 0xA3 };
	committedCalls = 0;
	committedIds.clear();
}


void TestWriteThenReadEachSize() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x5A });
	view.Process();
	VHAL_CHECK(flagValue == 0x5A);
	VHAL_CHECK(slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x00 }, 1) == std::vector<uint8>{ 0x5A });

	slave.MasterWrite(std::array<uint8, 3>{ 0x01, 0x12, 0x34 });
	view.Process();
	VHAL_CHECK(levelValue == 0x1234);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x01 }, 2) == std::vector<uint8>{ 0x12, 0x34 }));

	slave.MasterWrite(std::array<uint8, 5>{ 0x03, 0xFFU, 0xFFU, 0xFCU, 0x18U });
	view.Process();
	VHAL_CHECK(offsetValue == -1000);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x03 }, 4) == std::vector<uint8>{ 0xFFU, 0xFFU, 0xFCU, 0x18U }));

	slave.MasterWrite(std::array<uint8, 5>{ 0x10, 0x01, 0x02, 0x03, 0x04 });
	view.Process();
	VHAL_CHECK(blockValue[0] == 0x01 && blockValue[3] == 0x04);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x10 }, 4) == std::vector<uint8>{ 0x01, 0x02, 0x03, 0x04 }));

	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
	VHAL_CHECK(slave.HoldCount() == 0);
}


void TestLittleEndianOrder() {
	ResetRegisters();
	FakeI2cSlave slave;
	LittleView view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 3>{ 0x01, 0x34, 0x12 });
	view.Process();
	VHAL_CHECK(levelValue == 0x1234);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x01 }, 2) == std::vector<uint8>{ 0x34, 0x12 }));
}


void TestBatchWithBadValueWritesNothing() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	// The uint16 is fine; the int32 holds 5000, which is out of its range of -1000 to 1000. The batch is refused as a whole.
	slave.MasterWrite(std::array<uint8, 7>{ 0x01, 0x12, 0x34, 0x00, 0x00, 0x13, 0x88 });
	view.Process();
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(view.RejectedBatches() == 1);
	VHAL_CHECK(view.LastStatus() == ResultStatus::invalidData);
	VHAL_CHECK(view.DroppedWrites() == 0);
}


void TestShortWriteIsDropped() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	// Two bytes of the int32 at 0x03: the value is not covered whole.
	slave.MasterWrite(std::array<uint8, 3>{ 0x03, 0x00, 0x05 });
	view.Process();
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


void TestWriteIntoAValueIsDropped() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	// The pointer 0x04 is inside the int32 at 0x03.
	slave.MasterWrite(std::array<uint8, 5>{ 0x04, 0x00, 0x00, 0x00, 0x07 });
	view.Process();
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(view.DroppedWrites() == 1);
}


void TestWriteToUnmappedAddressIsDropped() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x08, 0x01 });
	view.Process();
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(blockValue[0] == 0xA0);
	VHAL_CHECK(view.DroppedWrites() == 1);
}


// Two overflows, each dropped whole. The first is the pointer 0x00 and MaxTransaction + 1 data bytes, past the buffer of the default view;
// those bytes reach unmapped addresses too, so it is one drop either way. The second is the pointer 0x01 and six data bytes that cover the
// uint16 and the int32, all mapped, on a view with MaxTransaction of four: only the overflow stops it, since the same bytes on the default
// view would commit.
void TestOverflowIsDropped() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	std::array<uint8, 34> frame{};
	frame.fill(0x55);
	frame[0] = 0x00;
	slave.MasterWrite(frame);
	view.Process();
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(view.DroppedWrites() == 1);

	ResetRegisters();
	FakeI2cSlave smallSlave;
	SmallView smallView(smallSlave);
	VHAL_CHECK(smallView.Start() == ResultStatus::ok);

	smallSlave.MasterWrite(std::array<uint8, 7>{ 0x01, 0x12, 0x34, 0x00, 0x00, 0x00, 0x05 });
	smallView.Process();
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(smallView.DroppedWrites() == 1);
	VHAL_CHECK(smallView.RejectedBatches() == 0);
}


// A map with values above 0xFF, a two-byte pointer high byte first. The pointer 0x0100 holds a uint16, and 0x0102 holds the next one.
using WideRegisters = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Wide::first>(Variable(&wideFirst)).I2c(0x0100)
		.Entry<Wide::second>(Variable(&wideSecond)).I2c(0x0102);
}>;


using WideView = I2cRegisterView<WideRegisters, FakeI2cSlave, ByteOrder::big, 2>;


void TestTwoBytePointer() {
	wideFirst = 0x0000;
	wideSecond = 0x0000;
	FakeI2cSlave slave;
	WideView view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	// The pointer 0x0100, high byte first, then the data of the first value.
	slave.MasterWrite(std::array<uint8, 4>{ 0x01, 0x00, 0x12, 0x34 });
	view.Process();
	VHAL_CHECK(wideFirst == 0x1234);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 2>{ 0x01, 0x00 }, 2) == std::vector<uint8>{ 0x12, 0x34 }));

	// The pointer 0x0102 reaches the second value.
	slave.MasterWrite(std::array<uint8, 4>{ 0x01, 0x02, 0x56, 0x78 });
	view.Process();
	VHAL_CHECK(wideSecond == 0x5678);
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 2>{ 0x01, 0x02 }, 2) == std::vector<uint8>{ 0x56, 0x78 }));

	// One pointer byte alone is a partial pointer: the write is dropped and the pointer stays at 0x0102.
	slave.MasterWrite(std::array<uint8, 1>{ 0x01 });
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK((slave.MasterRead(2) == std::vector<uint8>{ 0x56, 0x78 }));
	VHAL_CHECK(wideFirst == 0x1234);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// A map where the value between two placed values has no I2C placement. Its bytes are not reachable: a write into the gap is dropped, a
// read there gives 0xFF, and the value itself is not changed.
enum class Partial : uint16 {
	first = 1,
	hidden = 2,
	last = 3
};


using PartialRegisters = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Partial::first>(Variable(&partialFirst)).I2c(0x00)
		.Entry<Partial::hidden>(Variable(&partialHidden))
		.Entry<Partial::last>(Variable(&partialLast)).I2c(0x03);
}>;


using PartialView = I2cRegisterView<PartialRegisters, FakeI2cSlave>;


void TestEntryWithoutPlacementIsUnmapped() {
	partialFirst = 0x11;
	partialHidden = 0xABCD;
	partialLast = 0x22;
	FakeI2cSlave slave;
	PartialView view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	// The hidden uint16 sits at 0x01 and 0x02, which no placement reaches. A write there is dropped.
	slave.MasterWrite(std::array<uint8, 3>{ 0x01, 0x12, 0x34 });
	view.Process();
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(partialHidden == 0xABCD);
	VHAL_CHECK(partialFirst == 0x11);

	// A read of the gap gives 0xFF, and the placed value after it reads as usual.
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x01 }, 2) == std::vector<uint8>{ 0xFFU, 0xFFU }));
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x03 }, 1) == std::vector<uint8>{ 0x22 }));
	VHAL_CHECK(partialHidden == 0xABCD);
}


// The hold is refused while a write waits. A read is served from the map as it stands; the waiting write still commits at Process.
void TestRefusedHoldServesReadFromMap() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x66 });
	slave.SetHoldRefused(true);
	VHAL_CHECK(slave.MasterRead(1) == std::vector<uint8>{ 0x11 });
	VHAL_CHECK(view.LastStatus() == ResultStatus::busy);
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(slave.HoldCount() == 0);

	view.Process();
	VHAL_CHECK(flagValue == 0x66);
	VHAL_CHECK(view.DroppedWrites() == 0);
}


// The hold is refused for a second write while the first waits. The second write's bytes are not stored and it is dropped at its STOP;
// the first still commits at Process, unchanged by the second.
void TestRefusedHoldDropsSecondWrite() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x66 });
	slave.SetHoldRefused(true);
	slave.MasterWrite(std::array<uint8, 4>{ 0x00, 0x77, 0x88, 0x99 });
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(view.LastStatus() == ResultStatus::busy);
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(slave.HoldCount() == 0);

	view.Process();
	VHAL_CHECK(flagValue == 0x66);
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// A write of the pointer alone sets the pointer. The read after it, with a repeated START, starts there, and no hold is needed.
void TestPointerOnlyWriteThenRead() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	view.SetOnCommitted(&RecordCommitted);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x01 }, 2) == std::vector<uint8>{ 0x22, 0x33 }));
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(committedCalls == 0);
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
	VHAL_CHECK(slave.HoldCount() == 0);
}


// Two writes with no Process between them. The second match is held until the first is committed. After the first Process the second is
// served and is ready, and after the second Process both values hold its data where they overlap.
void TestSecondWriteWaitsForCommit() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x66 });
	VHAL_CHECK(flagValue == 0x11);

	slave.MasterWrite(std::array<uint8, 4>{ 0x00, 0x77, 0x88, 0x99 });
	VHAL_CHECK(slave.HoldCount() == 1);
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(levelValue == 0x2233);

	view.Process();
	VHAL_CHECK(flagValue == 0x66);
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(slave.HoldCount() == 1);

	view.Process();
	VHAL_CHECK(flagValue == 0x77);
	VHAL_CHECK(levelValue == 0x8899);
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// The source of the int32 counts its gets. A read from 0x05 is inside the int32 at 0x03, so the value is read once and its last two bytes
// are returned.
void TestReadFromInsideAValue() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);
	offsetValue = 0x12345678;

	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x05 }, 2) == std::vector<uint8>{ 0x56, 0x78 }));
	VHAL_CHECK(offsetGets == 1);
}


// Past the map the bytes are 0xFF: the gap after the int32, the bytes after the array, and the bytes past the send buffer of MaxTransaction.
void TestReadPastTheMapGivesFill() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x14 }, 3) == std::vector<uint8>{ 0xFFU, 0xFFU, 0xFFU }));
	VHAL_CHECK((slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x12 }, 4) == std::vector<uint8>{ 0xA2, 0xA3, 0xFFU, 0xFFU }));

	std::vector<uint8> expected(34, 0xFFU);
	expected[0] = 0x11;
	expected[1] = 0x22;
	expected[2] = 0x33;
	// The int32 at 0x03 holds 0, so its four bytes are zero, not the fill.
	expected[3] = 0x00;
	expected[4] = 0x00;
	expected[5] = 0x00;
	expected[6] = 0x00;
	expected[16] = 0xA0;
	expected[17] = 0xA1;
	expected[18] = 0xA2;
	expected[19] = 0xA3;
	VHAL_CHECK(slave.MasterWriteThenRead(std::array<uint8, 1>{ 0x00 }, 34) == expected);
}


// A probe is an address match with no data. It commits nothing and counts nothing.
void TestProbeCommitsNothing() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	view.SetOnCommitted(&RecordCommitted);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.Probe();
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(committedCalls == 0);
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
	VHAL_CHECK(slave.HoldCount() == 0);
}


// A write of the uint16 and the int32 calls the committed hook once, with the ids of those two values.
void TestCommittedHookGetsIds() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	view.SetOnCommitted(&RecordCommitted);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 7>{ 0x01, 0x12, 0x34, 0x00, 0x00, 0x00, 0x05 });
	view.Process();
	VHAL_CHECK(committedCalls == 1);
	VHAL_CHECK(committedIds == (std::vector<uint16>{ static_cast<uint16>(Register::level), static_cast<uint16>(Register::offset) }));
	VHAL_CHECK(levelValue == 0x1234);
	VHAL_CHECK(offsetValue == 5);
}


// In interrupt mode the write is committed at the STOP, so the values change with no Process.
void TestInterruptModeCommitsAtStop() {
	ResetRegisters();
	FakeI2cSlave slave;
	InterruptView view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x7F });
	VHAL_CHECK(flagValue == 0x7F);
	VHAL_CHECK(slave.HoldCount() == 0);

	view.Process();
	VHAL_CHECK(flagValue == 0x7F);
	VHAL_CHECK(view.DroppedWrites() == 0);
}


// Thread mode needs an adapter that can hold the bus. One that cannot gets notSupported, and the interrupt mode starts on it.
void TestThreadModeNeedsHold() {
	ResetRegisters();
	FakeI2cSlave noHold(false);
	View threadView(noHold);
	VHAL_CHECK(threadView.Start() == ResultStatus::notSupported);

	InterruptView interruptView(noHold);
	VHAL_CHECK(interruptView.Start() == ResultStatus::ok);
}


// An adapter error ends the write that is being received, and no stop follows it (ruling 35). The write's whole uint16 is in its bytes,
// so only the drop keeps it from committing. The next address match is a probe, which must not finish the aborted write.
void TestAdapterErrorDropsOpenWrite() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWriteThenError(std::array<uint8, 3>{ 0x01, 0x12, 0x34 });
	view.Process();
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(view.DroppedWrites() == 1);

	slave.Probe();
	view.Process();
	VHAL_CHECK(levelValue == 0x2233);
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// The error callback of the view: the user's hook gets the error after the view has dropped the write it ended.
uint32 adapterErrorCalls = 0;
FakeI2cSlave::Error lastAdapterError = FakeI2cSlave::Error::None;


void RecordAdapterError(FakeI2cSlave::Error errorType) {
	adapterErrorCalls++;
	lastAdapterError = errorType;
}


void TestUserErrorHookGetsTheError() {
	ResetRegisters();
	adapterErrorCalls = 0;
	lastAdapterError = FakeI2cSlave::Error::None;
	FakeI2cSlave slave;
	View view(slave);
	view.onError = &RecordAdapterError;
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWriteThenError(std::array<uint8, 2>{ 0x00, 0x66 });
	VHAL_CHECK(adapterErrorCalls == 1);
	VHAL_CHECK(lastAdapterError == FakeI2cSlave::Error::OverUnderRun);
	VHAL_CHECK(view.DroppedWrites() == 1);
	VHAL_CHECK(flagValue == 0x11);
}


// A write waits for its commit and a read comes for the same value. The read is held. Process commits the write, then releases the read,
// and the read returns the new value.
void TestHeldReadAfterPendingWrite() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 3>{ 0x01, 0x12, 0x34 });
	VHAL_CHECK(levelValue == 0x2233);

	VHAL_CHECK(slave.MasterRead(2).empty());
	VHAL_CHECK(slave.HoldCount() == 1);
	VHAL_CHECK(levelValue == 0x2233);

	view.Process();
	VHAL_CHECK(levelValue == 0x1234);
	VHAL_CHECK(slave.ReceivedBytes() == (std::vector<uint8>{ 0x12, 0x34 }));
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// The committed hook of the first write sends a second write. The second match is held while the first write still waits, so it is not
// served inside the commit. Process releases it after the commit, and the second write commits at the next Process.
FakeI2cSlave* hookSlave = nullptr;
bool hookSentWrite = false;
uint32 holdCountInHook = 0;


void SendWriteFromHook(std::span<const uint16> ids) {
	committedCalls++;
	committedIds.assign(ids.begin(), ids.end());
	if (!hookSentWrite) {
		hookSentWrite = true;
		hookSlave->MasterWrite(std::array<uint8, 2>{ 0x00, 0x77 });
		holdCountInHook = hookSlave->HoldCount();
	}
}


void TestWriteFromCommittedHookIsHeld() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	view.SetOnCommitted(&SendWriteFromHook);
	hookSlave = &slave;
	hookSentWrite = false;
	holdCountInHook = 0;
	VHAL_CHECK(view.Start() == ResultStatus::ok);

	slave.MasterWrite(std::array<uint8, 2>{ 0x00, 0x66 });
	view.Process();
	VHAL_CHECK(holdCountInHook == 1);
	VHAL_CHECK(flagValue == 0x66);
	VHAL_CHECK(committedCalls == 1);

	view.Process();
	VHAL_CHECK(flagValue == 0x77);
	VHAL_CHECK(committedCalls == 2);
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
	hookSlave = nullptr;
}


int main() {
	TestWriteThenReadEachSize();
	TestLittleEndianOrder();
	TestBatchWithBadValueWritesNothing();
	TestShortWriteIsDropped();
	TestWriteIntoAValueIsDropped();
	TestWriteToUnmappedAddressIsDropped();
	TestOverflowIsDropped();
	TestTwoBytePointer();
	TestEntryWithoutPlacementIsUnmapped();
	TestRefusedHoldServesReadFromMap();
	TestRefusedHoldDropsSecondWrite();
	TestPointerOnlyWriteThenRead();
	TestSecondWriteWaitsForCommit();
	TestReadFromInsideAValue();
	TestReadPastTheMapGivesFill();
	TestProbeCommitsNothing();
	TestCommittedHookGetsIds();
	TestInterruptModeCommitsAtStop();
	TestThreadModeNeedsHold();
	TestAdapterErrorDropsOpenWrite();
	TestUserErrorHookGetsTheError();
	TestHeldReadAfterPendingWrite();
	TestWriteFromCommittedHookIsHeld();
	return VhalCheck::Finish("I2cRegisterView");
}
