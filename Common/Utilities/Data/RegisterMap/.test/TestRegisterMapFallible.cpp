#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>


// The fallible sources: a read that can fail, and gives its status through a Result. The expectations are written by hand from the rules
// of the reads, the merge and the write passes, not from the code under test.


bool busDown = false;
int sensorReads = 0;
int pairReads = 0;
int setCalls = 0;
int computedSetCalls = 0;
std::array<uint16, 2> pair{ 1, 2 };


Result<uint16> ReadSensor() {
	sensorReads++;
	if (busDown) {
		return ResultStatus::busError;
	}
	return uint16{ 0x0102 };
}


uint16 ReadPlain() {
	return 0x0304;
}


Result<std::array<uint16, 2>> ReadPair() {
	pairReads++;
	if (busDown) {
		return ResultStatus::busError;
	}
	return pair;
}


// The second read of the pair fails: the check pass reads it once, and the write pass reads it again.
Result<std::array<uint16, 2>> ReadPairSecondFails() {
	pairReads++;
	if (pairReads > 1) {
		return ResultStatus::busError;
	}
	return pair;
}


ResultStatus SetPair(std::array<uint16, 2> value) {
	setCalls++;
	pair = value;
	return ResultStatus::ok;
}


ResultStatus RefuseSensor(uint16) {
	return ResultStatus::busError;
}


ResultStatus RefuseComputed(uint16) {
	computedSetCalls++;
	return ResultStatus::busError;
}


enum class Value : uint16 {
	sensor = 1,
	plain = 2,
	pair = 3,
	refused = 4,
	refusedComputed = 5
};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor>(Fallible(&ReadSensor))
		.Entry<Value::plain>(Computed(&ReadPlain))
		.Entry<Value::pair>(Fallible(&ReadPair, &SetPair))
		.Entry<Value::refused>(Fallible(&ReadSensor, &RefuseSensor))
		.Entry<Value::refusedComputed>(Computed(&ReadPlain, &RefuseComputed));
}>;


using StorePassMap = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::pair>(Fallible(&ReadPairSecondFails, &SetPair));
}>;


void ResetState() {
	busDown = false;
	sensorReads = 0;
	pairReads = 0;
	setCalls = 0;
	computedSetCalls = 0;
	pair = std::array<uint16, 2>{ 1, 2 };
}


// Check 1: a fallible source whose read succeeds reads like a computed one, and its access is the source's.
void TestSucceedingReadReadsLikeComputed() {
	ResetState();
	Result<uint16> sensor = Map::TryGet<Value::sensor>();
	SimCheck(sensor.IsOk());
	SimCheck(sensor.Value() == 0x0102);
	SimCheck(Map::Get<Value::plain>() == 0x0304);

	std::array<uint8, 2> bytes{};
	SimCheck(Map::ReadBytes<ByteOrder::big>(static_cast<uint16>(Value::sensor), 0, bytes) == ResultStatus::ok);
	SimCheck((bytes == std::array<uint8, 2>{ 0x01, 0x02 }));
	SimCheck(sensorReads == 2);

	static_assert(!decltype(Fallible(&ReadSensor))::kWritable);
	static_assert(decltype(Fallible(&ReadPair, &SetPair))::kWritable);
	static_assert(decltype(Fallible(&ReadPair, &SetPair))::kReadCanFail);
	static_assert(!RegisterMapReadCanFail<VariableSource<uint16>>());
	static_assert(!RegisterMapReadCanFail<ComputedSource<uint16, false>>());
}


// Check 2: a failing getter gives its status to the neutral read API. The other entries of the map read as before.
void TestFailingReadReportsItsStatus() {
	ResetState();
	busDown = true;
	Result<uint16> sensor = Map::TryGet<Value::sensor>();
	SimCheck(sensor.IsErr());
	SimCheck(sensor.Error() == ResultStatus::busError);
	SimCheck(Map::TryGet<Value::plain>().IsOk());

	std::array<uint8, 2> bytes{};
	SimCheck(Map::ReadBytes<ByteOrder::big>(static_cast<uint16>(Value::sensor), 0, bytes) == ResultStatus::busError);
	SimCheck(Map::ReadBytes<ByteOrder::big>(static_cast<uint16>(Value::plain), 0, bytes) == ResultStatus::ok);
}


// Check 3: a partial write of a fallible array whose current-value read fails returns the error, and calls no set.
void TestPartialWriteWithFailingReadCallsNoSet() {
	ResetState();
	busDown = true;
	std::array<uint8, 2> part{ 0x00, 0x09 };
	ResultStatus status = Map::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::pair), 2, part);
	SimCheck(status == ResultStatus::busError);
	SimCheck(setCalls == 0);
	SimCheck((pair == std::array<uint16, 2>{ 1, 2 }));
}


// Check 4: a fallible settable source: a partial write calls set once with the merged value, and a failing set reports as it does for a
// Computed source, the same status.
void TestSettableWriteCallsSetAndFailingSetReportsAsComputed() {
	ResetState();
	std::array<uint8, 2> part{ 0x00, 0x09 };
	ResultStatus written = Map::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::pair), 2, part);
	SimCheck(written == ResultStatus::ok);
	SimCheck(setCalls == 1);
	SimCheck((pair == std::array<uint16, 2>{ 1, 9 }));

	std::array<uint8, 2> whole{ 0x00, 0x05 };
	ResultStatus fallibleSet = Map::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::refused), 0, whole);
	ResultStatus computedSet = Map::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::refusedComputed), 0, whole);
	SimCheck(fallibleSet == ResultStatus::error);
	SimCheck(fallibleSet == computedSet);
	SimCheck(computedSetCalls == 1);
}


// Check 4b: a failed live read in the write pass (after a good check pass) fails that pass as a failing set does: error, and no set.
void TestStorePassReadFailureFailsThePassAsASetDoes() {
	ResetState();
	std::array<uint8, 2> part{ 0x00, 0x09 };
	ResultStatus status = StorePassMap::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::pair), 2, part);
	SimCheck(pairReads == 2);
	SimCheck(status == ResultStatus::error);
	SimCheck(setCalls == 0);
	SimCheck((pair == std::array<uint16, 2>{ 1, 2 }));
}


int main() {
	TestSucceedingReadReadsLikeComputed();
	TestFailingReadReportsItsStatus();
	TestPartialWriteWithFailingReadCallsNoSet();
	TestSettableWriteCallsSetAndFailingSetReportsAsComputed();
	TestStorePassReadFailureFailsThePassAsASetDoes();
	return simFailures;
}
