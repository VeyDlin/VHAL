#include <VHAL.h>
#include <Drivers/Battery/BQ2579x/BQ25798.h>
#include <VhalCheck.h>
#include <cstddef>
#include <vector>


namespace {


// A fake I2C bus: a read returns the bytes the device holds, and each write is recorded with its address.
class FakeI2C : public AI2C {
public:
	struct Transfer {
		uint8 device = 0;
		uint16 address = 0;
		std::vector<uint8> data;
	};

	std::vector<Transfer> writes;
	std::vector<uint8> deviceBytes;
	uint16 readAddress = 0;


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		(void)addressSize;
		Transfer transfer;
		transfer.device = device;
		transfer.address = address;
		transfer.data.assign(writeData, writeData + dataSize);
		writes.push_back(transfer);
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) override {
		(void)device;
		(void)addressSize;
		readAddress = address;
		for (uint32 index = 0; index < dataSize && index < deviceBytes.size(); index++) {
			readData[index] = deviceBytes[index];
		}
		return ResultStatus::ok;
	}
};


// A 16-bit register is big-endian on the bus: the high byte is sent first.
void CheckRead16() {
	FakeI2C bus;
	bus.deviceBytes = { 0x12, 0x34 };
	BQ25798 driver(bus);

	auto read = driver.ReadRegister16(0x10);
	VHAL_CHECK(!read.IsErr());
	VHAL_CHECK_EQ(read.Value(), 0x1234);
	VHAL_CHECK_EQ(bus.readAddress, 0x10);
}


void CheckWrite16() {
	FakeI2C bus;
	BQ25798 driver(bus);

	VHAL_CHECK(driver.WriteRegister16(0x10, 0xABCD) == ResultStatus::ok);
	VHAL_CHECK_EQ(bus.writes.size(), 1);
	if (bus.writes.size() == 1) {
		const FakeI2C::Transfer& transfer = bus.writes[0];
		VHAL_CHECK_EQ(transfer.device, DeviceInfo::SlaveAddress);
		VHAL_CHECK_EQ(transfer.address, 0x10);
		VHAL_CHECK_EQ(transfer.data.size(), 2);
		if (transfer.data.size() == 2) {
			VHAL_CHECK_EQ(transfer.data[0], 0xAB);
			VHAL_CHECK_EQ(transfer.data[1], 0xCD);
		}
	}
}


}


int main() {
	CheckRead16();
	CheckWrite16();
	return VhalCheck::Finish("TestBQ25798Register");
}
