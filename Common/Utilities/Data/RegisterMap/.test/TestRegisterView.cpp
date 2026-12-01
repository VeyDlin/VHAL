#include <Utilities/Data/RegisterMap/RegisterView.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <span>


// Expected values are hand-computed from the entries below. The view owns nothing: each user variable is a global here.


uint16 setpoint = 0;
uint32 counter = 0x00010002;
std::array<uint16, 3> block{ 0, 0, 0 };
uint16 gateA = 0;
uint16 gateB = 0;
uint16 lastValue = 0;
uint32 top = 0x00000009;
uint16 readOnlyValue = 42;
bool relay = false;
std::array<bool, 3> leds{ false, false, false };


bool CheckSetpoint(uint16 value) {
	return value <= 100;
}


bool CheckGate(uint16 value) {
	return value != 0x0BAD;
}


uint16 ReadTemperature() {
	return 215;
}


uint16 ReadLast() {
	return lastValue;
}


uint16 ReadReadOnly() {
	return readOnlyValue;
}


// Fails on 7, and records every other value.
ResultStatus SetLast(uint16 value) {
	if (value == 7) {
		return ResultStatus::hardwareFailure;
	}
	lastValue = value;
	return ResultStatus::ok;
}


bool ReadButton() {
	return true;
}


using Table = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&setpoint, &CheckSetpoint))
		.HoldingRegisters(0x0010, Variable(&counter))
		.HoldingRegisters(0x0020, Variable(&block))
		.HoldingRegisters(0x0050, Variable(&gateA))
		.HoldingRegisters(0x0051, Variable(&gateB, &CheckGate))
		.HoldingRegisters(0x0052, Computed(&ReadLast, &SetLast))
		.HoldingRegisters(0x0060, Computed(&ReadReadOnly))
		.HoldingRegisters(0xFFFE, Variable(&top))
		.InputRegisters(0x0020, Computed(&ReadTemperature))
		.Coils(0x0000, Variable(&relay))
		.Coils(0x0010, Variable(&leds))
		.DiscreteInputs(0x0000, Computed(&ReadButton));
}>;


// A read of a two-register counter, most significant word first: 0x00010002 gives 1 then 2.
void TestReadTwoWordValue() {
	std::array<uint16, 2> out{ 0xEEEE, 0xEEEE };
	SimCheck(Table::ReadWords(RegisterTable::Holding, 0x0010, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x0001);
	SimCheck(out[1] == 0x0002);
}


// A read of the low word alone: address 0x0011 gives 2.
void TestReadPartOfEntry() {
	std::array<uint16, 1> out{ 0 };
	SimCheck(Table::ReadWords(RegisterTable::Holding, 0x0011, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x0002);
}


// Entries 0x0050, 0x0051 and 0x0052 are next to each other: one read gives all three values.
void TestReadAcrossEntries() {
	gateA = 11;
	gateB = 12;
	lastValue = 13;

	std::array<uint16, 3> out{ 0, 0, 0 };
	SimCheck(Table::ReadWords(RegisterTable::Holding, 0x0050, out) == ResultStatus::ok);
	SimCheck(out[0] == 11);
	SimCheck(out[1] == 12);
	SimCheck(out[2] == 13);
}


// Address 0x0001 has no entry. A read that reaches it fails and leaves the output alone.
void TestReadUnknownAddress() {
	std::array<uint16, 2> out{ 0xEEEE, 0xEEEE };
	SimCheck(Table::ReadWords(RegisterTable::Holding, 0x0000, out) == ResultStatus::badAddress);
	SimCheck(out[0] == 0xEEEE);
	SimCheck(out[1] == 0xEEEE);
}


// The input register at 0x0020 is a function: it returns 215.
void TestReadInputRegister() {
	std::array<uint16, 1> out{ 0 };
	SimCheck(Table::ReadWords(RegisterTable::Input, 0x0020, out) == ResultStatus::ok);
	SimCheck(out[0] == 215);
}


// An array of 16-bit integers is one register per element.
void TestWriteArrayBlock() {
	std::array<uint16, 3> values{ 7, 8, 9 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0020, values) == ResultStatus::ok);
	SimCheck(block[0] == 7);
	SimCheck(block[1] == 8);
	SimCheck(block[2] == 9);

	std::array<uint16, 3> readBack{ 0, 0, 0 };
	SimCheck(Table::ReadWords(RegisterTable::Holding, 0x0020, readBack) == ResultStatus::ok);
	SimCheck(readBack[2] == 9);
}


// A write that the check accepts is stored.
void TestWriteAccepted() {
	std::array<uint16, 1> values{ 50 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0000, values) == ResultStatus::ok);
	SimCheck(setpoint == 50);
}


// A value the check rejects returns invalidData and changes nothing.
void TestWriteRejected() {
	std::array<uint16, 1> values{ 200 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0000, values) == ResultStatus::invalidData);
	SimCheck(setpoint == 50);
}


// Both words of the counter: 0x0005 and 0x0006 make 0x00050006.
void TestWriteTwoWordValue() {
	std::array<uint16, 2> values{ 0x0005, 0x0006 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0010, values) == ResultStatus::ok);
	SimCheck(counter == 0x00050006);
}


// A write that starts inside a two-word entry does not cover it whole: badAddress, nothing written.
void TestWritePartialEntry() {
	std::array<uint16, 1> values{ 9 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0011, values) == ResultStatus::badAddress);
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0010, values) == ResultStatus::badAddress);
	SimCheck(counter == 0x00050006);
}


// A write that runs over 0xFFFF is badAddress. A write of the two words of the top entry is ok.
void TestWriteWrap() {
	std::array<uint16, 4> wrapping{ 1, 2, 3, 4 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0xFFFE, wrapping) == ResultStatus::badAddress);
	SimCheck(top == 0x00000009);

	std::array<uint16, 2> values{ 0x0001, 0x0002 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0xFFFE, values) == ResultStatus::ok);
	SimCheck(top == 0x00010002);
}


// A batch with a rejected value in the middle writes nothing: gateA keeps its value.
void TestWriteBatchRejectedInMiddle() {
	gateA = 1;
	gateB = 2;

	std::array<uint16, 2> values{ 5, 0x0BAD };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0050, values) == ResultStatus::invalidData);
	SimCheck(gateA == 1);
	SimCheck(gateB == 2);
}


// A batch with every value accepted writes all entries.
void TestWriteBatchAccepted() {
	std::array<uint16, 2> values{ 5, 6 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0050, values) == ResultStatus::ok);
	SimCheck(gateA == 5);
	SimCheck(gateB == 6);
}


// A set function that fails in the middle of a batch returns error. The entry before it stays written.
void TestWriteSetFailsMidBatch() {
	std::array<uint16, 3> values{ 1, 2, 7 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0050, values) == ResultStatus::error);
	SimCheck(gateA == 1);
	SimCheck(gateB == 2);
	SimCheck(lastValue == 13);
}


// A read-only entry in holding refuses a write: accessError, nothing written.
void TestWriteReadOnlyEntry() {
	std::array<uint16, 1> values{ 1 };
	SimCheck(Table::WriteWords(RegisterTable::Holding, 0x0060, values) == ResultStatus::accessError);
	SimCheck(readOnlyValue == 42);
}


// The input table is read only: a write returns accessError and the variable is not touched.
void TestWriteInputTable() {
	std::array<uint16, 1> values{ 1 };
	SimCheck(Table::WriteWords(RegisterTable::Input, 0x0020, values) == ResultStatus::accessError);
}


// Coils: a single coil, and three coils from 0x0010 set and read back.
void TestCoils() {
	std::array<bool, 1> one{ true };
	SimCheck(Table::WriteBits(RegisterTable::Coil, 0x0000, one) == ResultStatus::ok);
	SimCheck(relay);

	std::array<bool, 3> three{ true, false, true };
	SimCheck(Table::WriteBits(RegisterTable::Coil, 0x0010, three) == ResultStatus::ok);
	SimCheck(leds[0] && !leds[1] && leds[2]);

	std::array<bool, 3> readBack{ false, false, false };
	SimCheck(Table::ReadBits(RegisterTable::Coil, 0x0010, readBack) == ResultStatus::ok);
	SimCheck(readBack[0] && !readBack[1] && readBack[2]);
}


// A coil range that is not covered by an entry is badAddress.
void TestCoilUnknownAddress() {
	std::array<bool, 1> out{ true };
	SimCheck(Table::ReadBits(RegisterTable::Coil, 0x0003, out) == ResultStatus::badAddress);
}


// A discrete input is read only: a read gives its function's value, a write is accessError.
void TestDiscreteInput() {
	std::array<bool, 1> out{ false };
	SimCheck(Table::ReadBits(RegisterTable::Discrete, 0x0000, out) == ResultStatus::ok);
	SimCheck(out[0]);

	std::array<bool, 1> values{ false };
	SimCheck(Table::WriteBits(RegisterTable::Discrete, 0x0000, values) == ResultStatus::accessError);
}


bool packedRelay = true;
std::array<bool, 12> packedLeds{ true, false, true, true, false, false, false, true, true, false, true, false };


using PackedTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0000, Variable(&packedRelay))
		.Coils(0x0001, Variable(&packedLeds));
}>;


// Packed coil reads: the bits are packed least significant first, into bytes that are cleared first. Coil 0 is packedRelay (true) and
// coils 1 to 12 are packedLeds, so the twelve-coil entry crosses the eight-bit mark. Coils 0 to 12 give bytes 0x1B and 0x0B. Ten
// coils from 1 are packedLeds[0] to packedLeds[9], which give 0x8D (elements 0 to 7) and 0x01 (elements 8 and 9).
void TestPackedBitsAcrossEntries() {
	std::array<uint8, 2> out{ 0xFF, 0xFF };
	SimCheck(PackedTable::ReadPackedBits(RegisterTable::Coil, 0x0000, 13, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x1B && out[1] == 0x0B);

	SimCheck(PackedTable::ReadPackedBits(RegisterTable::Coil, 0x0001, 10, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x8D && out[1] == 0x01);
}


// The output must hold the bytes of the range, and the range must be covered by coil entries.
void TestPackedBitsRefused() {
	std::array<uint8, 1> small{};
	SimCheck(PackedTable::ReadPackedBits(RegisterTable::Coil, 0x0000, 13, small) == ResultStatus::invalidParameter);

	std::array<uint8, 2> wide{};
	SimCheck(PackedTable::ReadPackedBits(RegisterTable::Coil, 0x000D, 4, wide) == ResultStatus::badAddress);
}


std::array<bool, 8> coilBlock{};
std::array<uint16, 3> firstBlock{ 1, 2, 3 };
std::array<uint16, 2> secondBlock{ 4, 5 };
std::array<uint16, 3> computedBlock{ 10, 11, 12 };
std::array<uint16, 3> computedSeen{};
int computedGets = 0;
std::array<bool, 3> coilComputed{ true, false, true };
int coilComputedGets = 0;
uint32 wideValue = 0;
std::array<uint16, 2> checkedBlock{ 1, 2 };
int checkedSets = 0;


std::array<bool, 3> ReadCoilComputed() {
	coilComputedGets++;
	return coilComputed;
}


ResultStatus SetCoilComputed(std::array<bool, 3> value) {
	coilComputed = value;
	return ResultStatus::ok;
}


int coilComputedChecks = 0;

bool CheckCoilComputed(std::array<bool, 3>) {
	coilComputedChecks++;
	return true;
}


std::array<uint16, 2> ReadCheckedBlock() {
	return checkedBlock;
}


ResultStatus SetCheckedBlock(std::array<uint16, 2> value) {
	checkedSets++;
	checkedBlock = value;
	return ResultStatus::ok;
}


bool CheckCheckedBlock(std::array<uint16, 2> value) {
	return value[1] != 0x0BAD;
}


bool CheckFirstBlock(std::array<uint16, 3> value) {
	return value[1] != 0x0BAD;
}


bool CheckSecondBlock(std::array<uint16, 2> value) {
	return value[0] != 0x0BAD;
}


std::array<uint16, 2> ReadFixedBlock() {
	return std::array<uint16, 2>{ 3, 4 };
}


std::array<uint16, 3> ReadComputedBlock() {
	computedGets++;
	return computedBlock;
}


ResultStatus SetComputedBlock(std::array<uint16, 3> value) {
	computedSeen = value;
	computedBlock = value;
	return ResultStatus::ok;
}


int computedChecks = 0;

bool CheckComputedBlock(std::array<uint16, 3>) {
	computedChecks++;
	return true;
}


using PartialTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0100, Variable(&coilBlock))
		.HoldingRegisters(0x0200, Variable(&firstBlock, &CheckFirstBlock))
		.HoldingRegisters(0x0203, Variable(&secondBlock, &CheckSecondBlock))
		.HoldingRegisters(0x0210, Computed(&ReadFixedBlock))
		.HoldingRegisters(0x0220, Computed(&ReadComputedBlock, &SetComputedBlock))
		.HoldingRegisters(0x0223, Variable(&wideValue))
		.HoldingRegisters(0x0240, Computed(&ReadCheckedBlock, &SetCheckedBlock, &CheckCheckedBlock))
		.Coils(0x0300, Computed(&ReadCoilComputed, &SetCoilComputed));
}>;


// One coil in the middle of an eight-coil block: only coil 3 changes.
void TestWritePartialCoilBlock() {
	coilBlock = {};
	std::array<bool, 1> one{ true };
	SimCheck(PartialTable::WriteBits(RegisterTable::Coil, 0x0103, one) == ResultStatus::ok);
	for (std::size_t index = 0; index < coilBlock.size(); index++) {
		SimCheck(coilBlock[index] == (index == 3));
	}
}


// One register in the middle of a three-register block: only element 1 changes.
void TestWritePartialHoldingBlock() {
	firstBlock = { 1, 2, 3 };
	std::array<uint16, 1> one{ 0x1234 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0201, one) == ResultStatus::ok);
	SimCheck(firstBlock[0] == 1);
	SimCheck(firstBlock[1] == 0x1234);
	SimCheck(firstBlock[2] == 3);
}


// Three words from 0x0201: the last two of the first block and the first of the second. Each block changes in the covered part only.
void TestWritePartialAcrossArrays() {
	firstBlock = { 1, 2, 3 };
	secondBlock = { 4, 5 };
	std::array<uint16, 3> values{ 0x00A1, 0x00B2, 0x00C3 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0201, values) == ResultStatus::ok);
	SimCheck(firstBlock[0] == 1);
	SimCheck(firstBlock[1] == 0x00A1);
	SimCheck(firstBlock[2] == 0x00B2);
	SimCheck(secondBlock[0] == 0x00C3);
	SimCheck(secondBlock[1] == 5);
}


// The merged value of the second block is rejected: invalidData, and the first block, which would be accepted, keeps its values.
void TestWritePartialRejectedInThisEntry() {
	firstBlock = { 1, 2, 3 };
	secondBlock = { 4, 5 };
	std::array<uint16, 2> values{ 1, 0x0BAD };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0202, values) == ResultStatus::invalidData);
	SimCheck(firstBlock[2] == 3);
	SimCheck(secondBlock[0] == 4);
}


// The merged value of the first block is rejected while the second block would be accepted: invalidData, nothing changes.
void TestWritePartialRejectedInEarlierEntry() {
	firstBlock = { 1, 2, 3 };
	secondBlock = { 4, 5 };
	std::array<uint16, 3> values{ 0x0BAD, 7, 8 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0201, values) == ResultStatus::invalidData);
	SimCheck(firstBlock[0] == 1);
	SimCheck(firstBlock[1] == 2);
	SimCheck(firstBlock[2] == 3);
	SimCheck(secondBlock[0] == 4);
	SimCheck(secondBlock[1] == 5);
}


// The request covers the last element of the second block and address 0x0205, which has no entry: badAddress, nothing changes.
void TestWritePartialWithUnmappedAddress() {
	secondBlock = { 4, 5 };
	std::array<uint16, 2> values{ 9, 9 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0204, values) == ResultStatus::badAddress);
	SimCheck(secondBlock[0] == 4);
	SimCheck(secondBlock[1] == 5);
}


// A partial write of a read-only array is accessError. The block keeps its read value.
void TestWritePartialReadOnlyArray() {
	std::array<uint16, 1> one{ 9 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0211, one) == ResultStatus::accessError);

	std::array<uint16, 2> readBack{ 0, 0 };
	SimCheck(PartialTable::ReadWords(RegisterTable::Holding, 0x0210, readBack) == ResultStatus::ok);
	SimCheck(readBack[0] == 3);
	SimCheck(readBack[1] == 4);
}


// A partial write of a computed array: get runs twice, in the check pass (the snapshot) and in the write pass (the live read), and set
// gets the live value with the request's element merged in.
void TestWritePartialComputedArray() {
	computedBlock = { 10, 11, 12 };
	computedGets = 0;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0221, one) == ResultStatus::ok);
	SimCheck(computedGets == 2);
	SimCheck(computedSeen[0] == 10);
	SimCheck(computedSeen[1] == 0x0077);
	SimCheck(computedSeen[2] == 12);
}


// A write that covers the whole computed array does not call get.
void TestWriteWholeComputedArrayNoGet() {
	computedGets = 0;
	std::array<uint16, 3> whole{ 1, 2, 3 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0220, whole) == ResultStatus::ok);
	SimCheck(computedGets == 0);
	SimCheck(computedSeen[0] == 1);
	SimCheck(computedSeen[2] == 3);
}


// A partial write of a computed coil array: get runs twice (the snapshot in the check pass, the live read in the write pass).
void TestWritePartialComputedCoilsGets() {
	coilComputed = { true, false, true };
	coilComputedGets = 0;
	std::array<bool, 1> one{ true };
	SimCheck(PartialTable::WriteBits(RegisterTable::Coil, 0x0301, one) == ResultStatus::ok);
	SimCheck(coilComputedGets == 2);
	SimCheck(coilComputed[0]);
	SimCheck(coilComputed[1]);
	SimCheck(coilComputed[2]);
}


// The checks of the computed entries have a table of their own, so the fixture of the tests above keeps its entries as they were.
using CheckedPartialTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0220, Computed(&ReadComputedBlock, &SetComputedBlock, &CheckComputedBlock))
		.Coils(0x0300, Computed(&ReadCoilComputed, &SetCoilComputed, &CheckCoilComputed));
}>;


// A partial write of a computed array runs its check once, in the check pass.
void TestWritePartialComputedArrayChecksOnce() {
	computedBlock = { 10, 11, 12 };
	computedChecks = 0;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(CheckedPartialTable::WriteWords(RegisterTable::Holding, 0x0221, one) == ResultStatus::ok);
	SimCheck(computedChecks == 1);
}


// A partial write of a computed coil array runs its check once, in the check pass.
void TestWritePartialComputedCoilChecksOnce() {
	coilComputed = { true, false, true };
	coilComputedChecks = 0;
	std::array<bool, 1> one{ true };
	SimCheck(CheckedPartialTable::WriteBits(RegisterTable::Coil, 0x0301, one) == ResultStatus::ok);
	SimCheck(coilComputedChecks == 1);
}


// A write that covers the whole computed coil array does not call get.
void TestWriteWholeComputedCoilsNoGet() {
	coilComputed = { true, true, true };
	coilComputedGets = 0;
	std::array<bool, 3> whole{ false, true, false };
	SimCheck(PartialTable::WriteBits(RegisterTable::Coil, 0x0300, whole) == ResultStatus::ok);
	SimCheck(coilComputedGets == 0);
	SimCheck(!coilComputed[0]);
	SimCheck(coilComputed[1]);
	SimCheck(!coilComputed[2]);
}


// One request: element 2 of a computed array (partial) and a 32-bit number (whole). Both are stored.
void TestWritePartialWithWholeNumberInOneRequest() {
	computedBlock = { 10, 11, 12 };
	computedGets = 0;
	wideValue = 0;
	std::array<uint16, 3> values{ 0x0077, 0x1111, 0x2222 };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0222, values) == ResultStatus::ok);
	SimCheck(computedGets == 2);
	SimCheck(computedBlock[0] == 10);
	SimCheck(computedBlock[1] == 11);
	SimCheck(computedBlock[2] == 0x0077);

	std::array<uint16, 2> wideBack{ 0, 0 };
	SimCheck(PartialTable::ReadWords(RegisterTable::Holding, 0x0223, wideBack) == ResultStatus::ok);
	SimCheck(wideBack[0] == 0x1111);
	SimCheck(wideBack[1] == 0x2222);
}


// The merged value of a computed array is rejected by its check: invalidData, and set is not called.
void TestWritePartialRejectedByComputedCheck() {
	checkedBlock = { 1, 2 };
	checkedSets = 0;
	std::array<uint16, 1> bad{ 0x0BAD };
	SimCheck(PartialTable::WriteWords(RegisterTable::Holding, 0x0241, bad) == ResultStatus::invalidData);
	SimCheck(checkedSets == 0);
	SimCheck(checkedBlock[1] == 2);
}


// The write passes of a partial write, with hooks that change the other elements of the array between the check and the write.
std::array<uint16, 3> keptBlock{ 1, 2, 3 };
int keptChecks = 0;

bool CheckKeptBlock(std::array<uint16, 3>) {
	keptChecks++;
	keptBlock[0] = 99;
	return true;
}


std::array<uint16, 3> changedBlock{ 1, 2, 3 };
int changedGets = 0;
int changedChecks = 0;

std::array<uint16, 3> ReadChangedBlock() {
	changedGets++;
	return changedBlock;
}


ResultStatus SetChangedBlock(std::array<uint16, 3> value) {
	changedBlock = value;
	return ResultStatus::ok;
}


bool CheckChangedBlock(std::array<uint16, 3>) {
	changedChecks++;
	changedBlock[0] = 99;
	return true;
}


using HookTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0500, Variable(&keptBlock, &CheckKeptBlock))
		.HoldingRegisters(0x0503, Computed(&ReadChangedBlock, &SetChangedBlock, &CheckChangedBlock));
}>;


// The atomic table: every entry is Atomic(), so each write holds one critical section across its read, merge, check and write.
std::array<uint16, 3> atomicVar{ 1, 2, 3 };
std::array<uint16, 3> atomicComputed{ 1, 2, 3 };
int atomicGets = 0;
int atomicChecks = 0;
bool atomicOutside = false;


// Records a hook that runs outside the one section of an atomic write.
void NoteAtomic() {
	if (simCriticalDepth != 1) {
		atomicOutside = true;
	}
}


bool CheckAtomicVar(std::array<uint16, 3>) {
	NoteAtomic();
	return true;
}


std::array<uint16, 3> ReadAtomicComputed() {
	NoteAtomic();
	atomicGets++;
	return atomicComputed;
}


ResultStatus SetAtomicComputed(std::array<uint16, 3> value) {
	NoteAtomic();
	atomicComputed = value;
	return ResultStatus::ok;
}


bool CheckAtomicComputed(std::array<uint16, 3>) {
	NoteAtomic();
	atomicChecks++;
	return true;
}


// Atomic() applies to the last entry of a chain, so each kind has its own table, with its one entry last.
using AtomicVarTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0400, Variable(&atomicVar, &CheckAtomicVar))
		.Atomic();
}>;


using AtomicTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0403, Computed(&ReadAtomicComputed, &SetAtomicComputed, &CheckAtomicComputed))
		.Atomic();
}>;


// A Variable array changed by its check keeps the change: the write pass merges the request with the live array. One section, one check.
void TestWriteVariableKeepsOtherElements() {
	keptBlock = { 1, 2, 3 };
	keptChecks = 0;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(HookTable::WriteWords(RegisterTable::Holding, 0x0501, one) == ResultStatus::ok);
	SimCheck(keptChecks == 1);
	SimCheck(keptBlock[0] == 99);
	SimCheck(keptBlock[1] == 0x0077);
	SimCheck(keptBlock[2] == 3);
	SimCheck(simCriticalEnters - enters == 1);
}


// The same for a computed array: two gets (the snapshot and the live read), one check, and no section, since it is not Atomic().
void TestWriteComputedKeepsOtherElements() {
	changedBlock = { 1, 2, 3 };
	changedGets = 0;
	changedChecks = 0;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(HookTable::WriteWords(RegisterTable::Holding, 0x0504, one) == ResultStatus::ok);
	SimCheck(changedGets == 2);
	SimCheck(changedChecks == 1);
	SimCheck(changedBlock[0] == 99);
	SimCheck(changedBlock[1] == 0x0077);
	SimCheck(changedBlock[2] == 3);
	SimCheck(simCriticalEnters - enters == 0);
}


// An Atomic() Variable array: one section, entered once, and every hook of the write runs inside it.
void TestWriteAtomicVariableOneSection() {
	atomicVar = { 1, 2, 3 };
	atomicOutside = false;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(AtomicVarTable::WriteWords(RegisterTable::Holding, 0x0401, one) == ResultStatus::ok);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(!atomicOutside);
	SimCheck(simCriticalDepth == 0);
	SimCheck(atomicVar[0] == 1);
	SimCheck(atomicVar[1] == 0x0077);
	SimCheck(atomicVar[2] == 3);
}


// An Atomic() computed array: one section across the snapshot, the check, the live read and the set.
void TestWriteAtomicComputedOneSection() {
	atomicComputed = { 1, 2, 3 };
	atomicGets = 0;
	atomicChecks = 0;
	atomicOutside = false;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 1> one{ 0x0077 };
	SimCheck(AtomicTable::WriteWords(RegisterTable::Holding, 0x0404, one) == ResultStatus::ok);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(!atomicOutside);
	SimCheck(atomicGets == 2);
	SimCheck(atomicChecks == 1);
	SimCheck(simCriticalDepth == 0);
	SimCheck(atomicComputed[0] == 1);
	SimCheck(atomicComputed[1] == 0x0077);
	SimCheck(atomicComputed[2] == 3);
}


// An Atomic() entry holds its section for its own read, check and write only. The Computed entry after it runs its hooks outside it.
// Atomic() applies to the last declared entry, so the Computed entry is declared first and sits after the atomic one by address.
std::array<uint16, 2> mixedVar{ 1, 2 };
uint16 plainValue = 4;
int plainCheckDepth = -1;
int plainSetDepth = -1;


bool CheckMixedVar(std::array<uint16, 2>) {
	return true;
}


uint16 ReadPlain() {
	return plainValue;
}


ResultStatus SetPlain(uint16 value) {
	plainSetDepth = simCriticalDepth;
	plainValue = value;
	return ResultStatus::ok;
}


bool CheckPlain(uint16) {
	plainCheckDepth = simCriticalDepth;
	return true;
}


using MixedTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0442, Computed(&ReadPlain, &SetPlain, &CheckPlain))
		.HoldingRegisters(0x0440, Variable(&mixedVar, &CheckMixedVar))
		.Atomic();
}>;


// The request writes the atomic array and the computed value after it. The computed hooks run at depth 0.
void TestAtomicDoesNotCoverLaterEntry() {
	mixedVar = { 1, 2 };
	plainValue = 4;
	plainCheckDepth = -1;
	plainSetDepth = -1;
	std::array<uint16, 3> values{ 0x0011, 0x0022, 0x0033 };
	SimCheck(MixedTable::WriteWords(RegisterTable::Holding, 0x0440, values) == ResultStatus::ok);
	SimCheck(plainCheckDepth == 0);
	SimCheck(plainSetDepth == 0);
	SimCheck(mixedVar[0] == 0x0011);
	SimCheck(mixedVar[1] == 0x0022);
	SimCheck(plainValue == 0x0033);
	SimCheck(simCriticalDepth == 0);
}


// The passes of a request with an Atomic() entry between two computed entries. The plain hooks run outside every section, the Atomic
// entry's reads, checks and stores run inside one, and a simulated interrupt lands only where no section is open.
int passPlainInside = 0;
int passAtomicOutside = 0;
int passInterruptLanded = 0;
int passInterruptHeld = 0;
int passMiddleGets = 0;
int passMiddleChecks = 0;
int passMiddleSets = 0;
int passFirstSets = 0;
int passLastSets = 0;
uint16 passFirst = 0;
uint16 passLast = 0;
std::array<uint16, 2> passMiddle{ 1, 2 };
uint16 passCheckedFirst = 0;
uint16 passStoredFirst = 0;
bool passFailLast = false;
bool passFailMiddle = false;


// Counts a hook at the wrong depth: an Atomic() hook outside its section, or a plain hook inside one.
void NotePass(bool atomicHook) {
	if (atomicHook && simCriticalDepth == 0) {
		passAtomicOutside++;
	}
	if (!atomicHook && simCriticalDepth != 0) {
		passPlainInside++;
	}
}


// A simulated interrupt write to the first element of the Atomic() array. It lands only when no section is open.
void SimInterrupt(uint16 value) {
	if (simCriticalDepth != 0) {
		passInterruptHeld++;
		return;
	}
	passInterruptLanded++;
	passMiddle[0] = value;
}


uint16 ReadPassFirst() {
	NotePass(false);
	return passFirst;
}


ResultStatus SetPassFirst(uint16 value) {
	NotePass(false);
	passFirstSets++;
	passFirst = value;
	return ResultStatus::ok;
}


bool CheckPassFirst(uint16) {
	NotePass(false);
	SimInterrupt(0x0F0F);
	return true;
}


uint16 ReadPassLast() {
	NotePass(false);
	return passLast;
}


ResultStatus SetPassLast(uint16 value) {
	NotePass(false);
	SimInterrupt(0x0D0D);
	passLastSets++;
	passLast = value;
	return ResultStatus::ok;
}


bool CheckPassLast(uint16) {
	NotePass(false);
	SimInterrupt(0x0C0C);
	return !passFailLast;
}


std::array<uint16, 2> ReadPassMiddle() {
	NotePass(true);
	passMiddleGets++;
	return passMiddle;
}


ResultStatus SetPassMiddle(std::array<uint16, 2> value) {
	NotePass(true);
	passMiddleSets++;
	passStoredFirst = value[0];
	passMiddle = value;
	return ResultStatus::ok;
}


bool CheckPassMiddle(std::array<uint16, 2> value) {
	NotePass(true);
	passMiddleChecks++;
	passCheckedFirst = value[0];
	SimInterrupt(0x0E0E);
	return !passFailMiddle;
}


// Atomic() applies to the last declared entry and ends the chain, so the declared order differs from the address order: the Atomic()
// entry is declared last and sits in the middle by address.
using PassTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0463, Computed(&ReadPassLast, &SetPassLast, &CheckPassLast))
		.HoldingRegisters(0x0460, Computed(&ReadPassFirst, &SetPassFirst, &CheckPassFirst))
		.HoldingRegisters(0x0461, Computed(&ReadPassMiddle, &SetPassMiddle, &CheckPassMiddle))
		.Atomic();
}>;


void ResetPass() {
	passPlainInside = 0;
	passAtomicOutside = 0;
	passInterruptLanded = 0;
	passInterruptHeld = 0;
	passMiddleGets = 0;
	passMiddleChecks = 0;
	passMiddleSets = 0;
	passFirstSets = 0;
	passLastSets = 0;
	passFirst = 0;
	passLast = 0;
	passMiddle = { 1, 2 };
	passCheckedFirst = 0;
	passStoredFirst = 0;
	passFailLast = false;
	passFailMiddle = false;
}


// A whole request: the plain entries are checked and set outside any section, the Atomic() entry is checked and stored in one section.
// The interrupt of the first entry's check lands before that section, the one of the last entry's set after it, and the one of the
// Atomic() entry's check is refused, since its section is open.
void TestPassOrderWholeAtomicBetween() {
	ResetPass();
	uint32 enters = simCriticalEnters;
	std::array<uint16, 4> values{ 0x0011, 0x0022, 0x0033, 0x0044 };
	SimCheck(PassTable::WriteWords(RegisterTable::Holding, 0x0460, values) == ResultStatus::ok);
	SimCheck(passPlainInside == 0);
	SimCheck(passAtomicOutside == 0);
	SimCheck(passMiddleChecks == 1);
	SimCheck(passMiddleSets == 1);
	SimCheck(passCheckedFirst == 0x0022);
	SimCheck(passStoredFirst == 0x0022);
	SimCheck(passInterruptLanded == 3);
	SimCheck(passInterruptHeld == 1);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
	SimCheck(passFirst == 0x0011);
	SimCheck(passLast == 0x0044);
	SimCheck(passMiddle[1] == 0x0033);
	SimCheck(passMiddle[0] == 0x0D0D);
}


// A part of the Atomic() entry, with the last plain entry in the same request: the request covers the second element of the middle entry
// and the last entry. The live value is read twice, for the snapshot of the check pass and the merge of the write pass, both inside the
// section. The interrupt of the last entry's check lands before the section, so the check and the store see the same first element.
void TestPassOrderPartAtomicBetween() {
	ResetPass();
	uint32 enters = simCriticalEnters;
	std::array<uint16, 2> two{ 0x0077, 0x0088 };
	SimCheck(PassTable::WriteWords(RegisterTable::Holding, 0x0462, two) == ResultStatus::ok);
	SimCheck(passPlainInside == 0);
	SimCheck(passAtomicOutside == 0);
	SimCheck(passMiddleGets == 2);
	SimCheck(passMiddleChecks == 1);
	SimCheck(passMiddleSets == 1);
	SimCheck(passCheckedFirst == 0x0C0C);
	SimCheck(passStoredFirst == 0x0C0C);
	SimCheck(passLast == 0x0088);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
	SimCheck(passMiddle[1] == 0x0077);
	SimCheck(passMiddle[0] == 0x0D0D);
}


// A failing check of a plain entry after the Atomic() one fails the first pass: nothing is written and no section opens.
void TestPassFailingLastCheckWritesNothing() {
	ResetPass();
	passFailLast = true;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 4> values{ 0x0011, 0x0022, 0x0033, 0x0044 };
	SimCheck(PassTable::WriteWords(RegisterTable::Holding, 0x0460, values) == ResultStatus::invalidData);
	SimCheck(passMiddleChecks == 0);
	SimCheck(passMiddleSets == 0);
	SimCheck(passFirstSets == 0);
	SimCheck(passLastSets == 0);
	SimCheck(passFirst == 0);
	SimCheck(passLast == 0);
	SimCheck(passMiddle[1] == 2);
	SimCheck(simCriticalEnters - enters == 0);
}


// A failing check of the Atomic() entry fails the second pass: nothing is stored, and the section is closed.
void TestPassFailingAtomicCheckWritesNothing() {
	ResetPass();
	passFailMiddle = true;
	uint32 enters = simCriticalEnters;
	std::array<uint16, 4> values{ 0x0011, 0x0022, 0x0033, 0x0044 };
	SimCheck(PassTable::WriteWords(RegisterTable::Holding, 0x0460, values) == ResultStatus::invalidData);
	SimCheck(passMiddleChecks == 1);
	SimCheck(passMiddleSets == 0);
	SimCheck(passFirstSets == 0);
	SimCheck(passLastSets == 0);
	SimCheck(passFirst == 0);
	SimCheck(passLast == 0);
	SimCheck(passMiddle[1] == 2);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
}


// The coil path, the same order: a plain coil, an Atomic() coil array, and a plain coil.
bool coilPassFirst = false;
bool coilPassLast = false;
std::array<bool, 2> coilPassMiddle{ false, false };
int coilPassGets = 0;
int coilPassFirstSets = 0;
int coilPassMiddleChecks = 0;
int coilPassMiddleSets = 0;
bool coilPassFail = false;


bool ReadCoilPassFirst() {
	NotePass(false);
	return coilPassFirst;
}


ResultStatus SetCoilPassFirst(bool value) {
	NotePass(false);
	coilPassFirstSets++;
	coilPassFirst = value;
	return ResultStatus::ok;
}


bool CheckCoilPassFirst(bool) {
	NotePass(false);
	return true;
}


bool ReadCoilPassLast() {
	NotePass(false);
	return coilPassLast;
}


ResultStatus SetCoilPassLast(bool value) {
	NotePass(false);
	coilPassLast = value;
	return ResultStatus::ok;
}


bool CheckCoilPassLast(bool) {
	NotePass(false);
	return !coilPassFail;
}


std::array<bool, 2> ReadCoilPassMiddle() {
	NotePass(true);
	coilPassGets++;
	return coilPassMiddle;
}


ResultStatus SetCoilPassMiddle(std::array<bool, 2> value) {
	NotePass(true);
	coilPassMiddleSets++;
	coilPassMiddle = value;
	return ResultStatus::ok;
}


bool CheckCoilPassMiddle(std::array<bool, 2>) {
	NotePass(true);
	coilPassMiddleChecks++;
	return true;
}


using CoilPassTable = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0483, Computed(&ReadCoilPassLast, &SetCoilPassLast, &CheckCoilPassLast))
		.Coils(0x0480, Computed(&ReadCoilPassFirst, &SetCoilPassFirst, &CheckCoilPassFirst))
		.Coils(0x0481, Computed(&ReadCoilPassMiddle, &SetCoilPassMiddle, &CheckCoilPassMiddle))
		.Atomic();
}>;


void ResetCoilPass() {
	ResetPass();
	coilPassFirst = false;
	coilPassLast = false;
	coilPassMiddle = { false, false };
	coilPassGets = 0;
	coilPassFirstSets = 0;
	coilPassMiddleChecks = 0;
	coilPassMiddleSets = 0;
	coilPassFail = false;
}


// A whole coil request: the plain coils are set outside any section, the Atomic() coil array is checked and set in one section.
void TestCoilPassOrderWholeAtomicBetween() {
	ResetCoilPass();
	uint32 enters = simCriticalEnters;
	std::array<bool, 4> values{ true, false, true, true };
	SimCheck(CoilPassTable::WriteBits(RegisterTable::Coil, 0x0480, values) == ResultStatus::ok);
	SimCheck(passPlainInside == 0);
	SimCheck(passAtomicOutside == 0);
	SimCheck(coilPassGets == 0);
	SimCheck(coilPassMiddleChecks == 1);
	SimCheck(coilPassMiddleSets == 1);
	SimCheck(coilPassMiddle[0] == false);
	SimCheck(coilPassMiddle[1] == true);
	SimCheck(coilPassFirst);
	SimCheck(coilPassLast);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
}


// A part of the Atomic() coil array: the live value is read for the snapshot and for the merge, both inside the section.
void TestCoilPassOrderPartAtomicBetween() {
	ResetCoilPass();
	uint32 enters = simCriticalEnters;
	std::array<bool, 1> one{ true };
	SimCheck(CoilPassTable::WriteBits(RegisterTable::Coil, 0x0482, one) == ResultStatus::ok);
	SimCheck(passPlainInside == 0);
	SimCheck(passAtomicOutside == 0);
	SimCheck(coilPassGets == 2);
	SimCheck(coilPassMiddleChecks == 1);
	SimCheck(coilPassMiddleSets == 1);
	SimCheck(coilPassMiddle[0] == false);
	SimCheck(coilPassMiddle[1] == true);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
}


// A failing check of the last plain coil fails the first pass: nothing is written, and the Atomic() coil array is not checked.
void TestCoilPassFailingLastCheckWritesNothing() {
	ResetCoilPass();
	coilPassFail = true;
	uint32 enters = simCriticalEnters;
	std::array<bool, 4> values{ true, true, true, true };
	SimCheck(CoilPassTable::WriteBits(RegisterTable::Coil, 0x0480, values) == ResultStatus::invalidData);
	SimCheck(coilPassMiddleChecks == 0);
	SimCheck(coilPassMiddleSets == 0);
	SimCheck(coilPassFirstSets == 0);
	SimCheck(coilPassFirst == false);
	SimCheck(coilPassMiddle[0] == false);
	SimCheck(simCriticalEnters - enters == 0);
}


int main() {
	TestPassOrderWholeAtomicBetween();
	TestPassOrderPartAtomicBetween();
	TestPassFailingLastCheckWritesNothing();
	TestPassFailingAtomicCheckWritesNothing();
	TestCoilPassOrderWholeAtomicBetween();
	TestCoilPassOrderPartAtomicBetween();
	TestCoilPassFailingLastCheckWritesNothing();
	TestAtomicDoesNotCoverLaterEntry();
	TestWriteVariableKeepsOtherElements();
	TestWriteComputedKeepsOtherElements();
	TestWriteAtomicVariableOneSection();
	TestWriteAtomicComputedOneSection();
	TestWritePartialComputedCoilsGets();
	TestWritePartialComputedArrayChecksOnce();
	TestWritePartialComputedCoilChecksOnce();
	TestWriteWholeComputedCoilsNoGet();
	TestWritePartialWithWholeNumberInOneRequest();
	TestWritePartialRejectedByComputedCheck();
	TestWritePartialCoilBlock();
	TestWritePartialHoldingBlock();
	TestWritePartialAcrossArrays();
	TestWritePartialRejectedInThisEntry();
	TestWritePartialRejectedInEarlierEntry();
	TestWritePartialWithUnmappedAddress();
	TestWritePartialReadOnlyArray();
	TestWritePartialComputedArray();
	TestWriteWholeComputedArrayNoGet();
	TestPackedBitsAcrossEntries();
	TestPackedBitsRefused();
	TestReadTwoWordValue();
	TestReadPartOfEntry();
	TestReadAcrossEntries();
	TestReadUnknownAddress();
	TestReadInputRegister();
	TestWriteArrayBlock();
	TestWriteAccepted();
	TestWriteRejected();
	TestWriteTwoWordValue();
	TestWritePartialEntry();
	TestWriteWrap();
	TestWriteBatchRejectedInMiddle();
	TestWriteBatchAccepted();
	TestWriteSetFailsMidBatch();
	TestWriteReadOnlyEntry();
	TestWriteInputTable();
	TestCoils();
	TestCoilUnknownAddress();
	TestDiscreteInput();

	if (simFailures != 0) {
		std::printf("TestRegisterView: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestRegisterView: all checks passed\n");
	return 0;
}
