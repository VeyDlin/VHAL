#include <VhalSystem.h>
#include <Drivers/Bus/RegisterBus/I2cRegisterBus.h>
#include <Protocols/I2cRegister/I2cRegisterRemote.h>
#include <Protocols/I2cRegister/I2cRegisterView.h>
#include "FakeI2cMaster.h"
#include "FakeI2cSlave.h"
#include <VhalCheck.h>
#include <array>
#include <type_traits>


// The I2C remote over the fake master, the fake slave and the view. The expectations are written by hand from the register values and
// the rules of the view, not from the code under test.


uint8 flagValue = 0;
uint16 levelValue = 0;
int32 offsetValue = 0;
std::array<uint8, 4> blockValue{};
uint16 wideFirst = 0;
uint16 wideSecond = 0;


int32 ReadOffset() {
	return offsetValue;
}


ResultStatus WriteOffset(int32 value) {
	offsetValue = value;
	return ResultStatus::ok;
}


enum class Register : uint16 {
	flag = 1,
	level = 2,
	offset = 3,
	block = 4
};


// The values sit at 0x00 (a uint8), 0x01 (a uint16), 0x03 (an int32 with a range), and 0x10 (a 4-byte array), as in the view's tests.
using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::flag>(Variable(&flagValue)).I2c(0x00)
		.Entry<Register::level>(Variable(&levelValue)).I2c(0x01)
		.Entry<Register::offset>(Computed(&ReadOffset, &WriteOffset)).Range(-1000, 1000).I2c(0x03)
		.Entry<Register::block>(Variable(&blockValue)).I2c(0x10);
}>;


using View = I2cRegisterView<Registers, FakeI2cSlave>;
using Master = FakeI2cMaster<View>;
using Bus = I2cRegisterBus<Master>;
using Remote = I2cRegisterRemote<Registers, Bus>;


// The remote fits the concept the free Read and Write take, and its description is the map's.
static_assert(RegisterMapRemote<Remote>);
static_assert(std::is_same_v<Remote::Description, Registers::Description>);


// A map with values above 0xFF, a two-byte pointer high byte first. The pointer 0x0100 holds a uint16, and 0x0102 holds the next one.
enum class Wide : uint16 {
	first = 1,
	second = 2
};


using WideRegisters = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Wide::first>(Variable(&wideFirst)).I2c(0x0100)
		.Entry<Wide::second>(Variable(&wideSecond)).I2c(0x0102);
}>;


using WideView = I2cRegisterView<WideRegisters, FakeI2cSlave, ByteOrder::big, 2>;
using WideMaster = FakeI2cMaster<WideView>;
using WideBus = I2cRegisterBus<WideMaster>;
using WideRemote = I2cRegisterRemote<WideRegisters, WideBus, ByteOrder::big, 2>;


constexpr uint8 slaveDevice = 0x2A;


void ResetRegisters() {
	flagValue = 0x11;
	levelValue = 0x2233;
	offsetValue = 0;
	blockValue = { 0xA0, 0xA1, 0xA2, 0xA3 };
	wideFirst = 0x0000;
	wideSecond = 0x0000;
}


// A read and a write of each value type through the free functions, over the wire, and the view serves what the remote wrote.
void TestRemoteOverTheWire() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);
	Master master(slave, view, slaveDevice);
	Bus bus(master);
	Remote remote(bus, slaveDevice);

	Result<uint8> flag = Read<Register::flag>(remote);
	VHAL_CHECK(flag.IsOk() && flag.Value() == 0x11);

	VHAL_CHECK(Write<Register::flag>(remote, 0x5A) == ResultStatus::ok);
	VHAL_CHECK(flagValue == 0x5A);
	Result<uint8> flagBack = Read<Register::flag>(remote);
	VHAL_CHECK(flagBack.IsOk() && flagBack.Value() == 0x5A);

	VHAL_CHECK(Write<Register::level>(remote, 0x1234) == ResultStatus::ok);
	VHAL_CHECK(levelValue == 0x1234);
	Result<uint16> levelBack = Read<Register::level>(remote);
	VHAL_CHECK(levelBack.IsOk() && levelBack.Value() == 0x1234);

	VHAL_CHECK(Write<Register::offset>(remote, -5) == ResultStatus::ok);
	VHAL_CHECK(offsetValue == -5);
	Result<int32> offsetBack = Read<Register::offset>(remote);
	VHAL_CHECK(offsetBack.IsOk() && offsetBack.Value() == -5);

	VHAL_CHECK(Write<Register::block>(remote, std::array<uint8, 4>{ 1, 2, 3, 4 }) == ResultStatus::ok);
	VHAL_CHECK(blockValue[0] == 1 && blockValue[3] == 4);
	Result<std::array<uint8, 4>> blockBack = Read<Register::block>(remote);
	VHAL_CHECK(blockBack.IsOk() && blockBack.Value()[0] == 1 && blockBack.Value()[3] == 4);

	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// The write of an out-of-range value is ok at the bus level: the wire does not say whether the slave took it. The view refuses the
// batch, so the value does not change and the view counts one rejected batch. A master that needs the value reads it back.
void TestRefusedWriteLeavesValue() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);
	Master master(slave, view, slaveDevice);
	Bus bus(master);
	Remote remote(bus, slaveDevice);

	VHAL_CHECK(Write<Register::offset>(remote, 5000) == ResultStatus::ok);
	VHAL_CHECK(offsetValue == 0);
	VHAL_CHECK(view.RejectedBatches() == 1);

	Result<int32> offsetBack = Read<Register::offset>(remote);
	VHAL_CHECK(offsetBack.IsOk() && offsetBack.Value() == 0);
}


// With AddressWidth 2 on both sides, the remote's pointer is two bytes and the view reads them as 0x0100.
void TestTwoByteAddressWidth() {
	ResetRegisters();
	FakeI2cSlave slave;
	WideView view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);
	WideMaster master(slave, view, slaveDevice);
	WideBus bus(master);
	WideRemote remote(bus, slaveDevice);

	VHAL_CHECK(Write<Wide::first>(remote, 0x1234) == ResultStatus::ok);
	VHAL_CHECK(wideFirst == 0x1234);
	Result<uint16> firstBack = Read<Wide::first>(remote);
	VHAL_CHECK(firstBack.IsOk() && firstBack.Value() == 0x1234);

	VHAL_CHECK(Write<Wide::second>(remote, 0x5678) == ResultStatus::ok);
	VHAL_CHECK(wideSecond == 0x5678);
	VHAL_CHECK(wideFirst == 0x1234);
	Result<uint16> secondBack = Read<Wide::second>(remote);
	VHAL_CHECK(secondBack.IsOk() && secondBack.Value() == 0x5678);

	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


// A master that records the last write its bus sends: the device, the pointer and the bytes. The bytes are kept in an array, so the test
// needs no vector.
struct RecordingMaster {
	uint8 device = 0;
	uint16 pointer = 0;
	std::array<uint8, 4> bytes{};
	uint32 size = 0;


	ResultStatus WriteArray(uint8 deviceAddress, uint8 address, const uint8* buffer, uint32 count) {
		return Record(deviceAddress, address, buffer, count);
	}


	ResultStatus WriteArray(uint8 deviceAddress, uint16 address, const uint8* buffer, uint32 count) {
		return Record(deviceAddress, address, buffer, count);
	}


private:
	template<typename AddressType>
	ResultStatus Record(uint8 deviceAddress, AddressType address, const uint8* buffer, uint32 count) {
		device = deviceAddress;
		pointer = static_cast<uint16>(address);
		size = count;
		for (uint32 index = 0; index < count && index < bytes.size(); index++) {
			bytes[index] = buffer[index];
		}
		return ResultStatus::ok;
	}
};


using RecordingBus = I2cRegisterBus<RecordingMaster>;
using RecordingRemote = I2cRegisterRemote<Registers, RecordingBus>;
using WideRecordingRemote = I2cRegisterRemote<WideRegisters, RecordingBus, ByteOrder::big, 2>;


// A write sends the device, the pointer, and then the value's bytes, high byte first for a 16-bit value, in the map's order. These are the
// bytes the view reads, so they are pinned by hand from the pointer and the value.
void TestRemoteWriteBytesOnTheWire() {
	RecordingMaster recording;
	RecordingBus bus(recording);
	RecordingRemote remote(bus, slaveDevice);

	VHAL_CHECK(Write<Register::level>(remote, 0x1234) == ResultStatus::ok);
	VHAL_CHECK(recording.device == slaveDevice);
	VHAL_CHECK(recording.pointer == 0x01);
	VHAL_CHECK(recording.size == 2);
	VHAL_CHECK((recording.bytes == std::array<uint8, 4>{ 0x12, 0x34, 0x00, 0x00 }));

	VHAL_CHECK(Write<Register::block>(remote, std::array<uint8, 4>{ 1, 2, 3, 4 }) == ResultStatus::ok);
	VHAL_CHECK(recording.pointer == 0x10);
	VHAL_CHECK(recording.size == 4);
	VHAL_CHECK((recording.bytes == std::array<uint8, 4>{ 1, 2, 3, 4 }));

	// With a two-byte pointer the pointer goes out high byte first, and the value follows it.
	RecordingMaster wideRecording;
	RecordingBus wideBus(wideRecording);
	WideRecordingRemote wideRemote(wideBus, slaveDevice);
	VHAL_CHECK(Write<Wide::second>(wideRemote, 0x5678) == ResultStatus::ok);
	VHAL_CHECK(wideRecording.device == slaveDevice);
	VHAL_CHECK(wideRecording.pointer == 0x0102);
	VHAL_CHECK(wideRecording.size == 2);
	VHAL_CHECK((wideRecording.bytes == std::array<uint8, 4>{ 0x56, 0x78, 0x00, 0x00 }));
}


// A device address that is not the slave's gets a nack, and the slave sees nothing.
void TestOtherDeviceIsNacked() {
	ResetRegisters();
	FakeI2cSlave slave;
	View view(slave);
	VHAL_CHECK(view.Start() == ResultStatus::ok);
	Master master(slave, view, slaveDevice);
	Bus bus(master);
	Remote remote(bus, 0x2B);

	Result<uint8> flag = Read<Register::flag>(remote);
	VHAL_CHECK(flag.IsErr() && flag.Error() == ResultStatus::nack);
	VHAL_CHECK(Write<Register::flag>(remote, 0x5A) == ResultStatus::nack);
	VHAL_CHECK(flagValue == 0x11);
	VHAL_CHECK(view.DroppedWrites() == 0);
	VHAL_CHECK(view.RejectedBatches() == 0);
}


int main() {
	TestRemoteOverTheWire();
	TestRefusedWriteLeavesValue();
	TestTwoByteAddressWidth();
	TestOtherDeviceIsNacked();
	TestRemoteWriteBytesOnTheWire();
	return VhalCheck::Finish("I2cRegisterRemote");
}
