#pragma once
#include "FakeI2cSlave.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A host stand-in for an I2C master that drives a FakeI2cSlave, with the ReadArray and WriteArray that I2cRegisterBus calls. The slave
// is the one the view serves. A write is the pointer bytes then the data, as one master write; a read is the pointer bytes, a repeated
// START, and the read. The pointer is one byte for the uint8 overload and two bytes, high byte first, for the uint16 overload. After
// each write the view runs its Process, as the thread that serves the slave would. A device address that is not the slave's gets a
// nack, as an adapter reports a device that does not acknowledge its address.
template<typename View>
class FakeI2cMaster {
private:
	FakeI2cSlave& slave;
	View& view;
	uint8 slaveDevice;


public:
	FakeI2cMaster(FakeI2cSlave& slaveRef, View& viewRef, uint8 slaveDeviceAddress) : slave(slaveRef), view(viewRef), slaveDevice(slaveDeviceAddress) {
	}


	ResultStatus WriteArray(uint8 device, uint8 address, const uint8* buffer, uint32 size) {
		std::array<uint8, 1> pointer{ address };
		return WriteBytes(device, std::span<const uint8>(pointer), buffer, size);
	}


	ResultStatus WriteArray(uint8 device, uint16 address, const uint8* buffer, uint32 size) {
		std::array<uint8, 2> pointer{ static_cast<uint8>(address >> 8U), static_cast<uint8>(address & 0xFFU) };
		return WriteBytes(device, std::span<const uint8>(pointer), buffer, size);
	}


	ResultStatus ReadArray(uint8 device, uint8 address, uint8* buffer, uint32 size) {
		std::array<uint8, 1> pointer{ address };
		return ReadBytes(device, std::span<const uint8>(pointer), buffer, size);
	}


	ResultStatus ReadArray(uint8 device, uint16 address, uint8* buffer, uint32 size) {
		std::array<uint8, 2> pointer{ static_cast<uint8>(address >> 8U), static_cast<uint8>(address & 0xFFU) };
		return ReadBytes(device, std::span<const uint8>(pointer), buffer, size);
	}


private:
	// One master write of the pointer and the data, then the view's commit. The status is ok once the slave has the bytes: the master
	// cannot learn whether the view refused the data.
	ResultStatus WriteBytes(uint8 device, std::span<const uint8> pointer, const uint8* buffer, uint32 size) {
		if (device != slaveDevice) {
			return ResultStatus::nack;
		}

		std::vector<uint8> bytes(pointer.begin(), pointer.end());
		for (uint32 index = 0; index < size; index++) {
			bytes.push_back(buffer[index]);
		}
		slave.MasterWrite(std::span<const uint8>(bytes));
		view.Process();
		return ResultStatus::ok;
	}


	// One master write of the pointer, a repeated START, and a read of the size. The slave's bytes are copied into the buffer.
	ResultStatus ReadBytes(uint8 device, std::span<const uint8> pointer, uint8* buffer, uint32 size) {
		if (device != slaveDevice) {
			return ResultStatus::nack;
		}

		std::vector<uint8> received = slave.MasterWriteThenRead(pointer, size);
		if (received.size() != size) {
			return ResultStatus::error;
		}
		for (uint32 index = 0; index < size; index++) {
			buffer[index] = received[index];
		}
		return ResultStatus::ok;
	}
};
