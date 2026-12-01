#include <VHAL.h>
#include <Drivers/Battery/BQ34Z100-G1/BQ34Z100.h>
#include <VhalCheck.h>
#include <array>


// Host tests of the byte order of the BQ34Z100 16-bit register reads and of the control command write, against a simulated bus.
// The registers and the control subcommands are little-endian: the low byte is sent first (BQ34Z100-G1 technical reference,
// register and control command format).


namespace {


class SimulatedBus : public AI2C {
public:
	// The address and size of the last write, and the first two bytes it carried.
	uint16 lastWriteAddress = 0;
	uint32 lastWriteSize = 0;
	std::array<uint8, 2> lastWrite{};
	// The address of the last read, and the two bytes a read returns.
	uint16 lastReadAddress = 0;
	std::array<uint8, 2> readBack{};


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		(void)device;
		(void)addressSize;
		lastWriteAddress = address;
		lastWriteSize = dataSize;
		for (uint32 index = 0; index < dataSize && index < lastWrite.size(); index++) {
			lastWrite[index] = writeData[index];
		}
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) override {
		(void)device;
		(void)addressSize;
		lastReadAddress = address;
		for (uint32 index = 0; index < dataSize && index < readBack.size(); index++) {
			readData[index] = readBack[index];
		}
		return ResultStatus::ok;
	}
};


// A 16-bit register is read low byte first: the bytes 0x34 and 0x12 are the value 0x1234.
void CheckRegisterReadOrder() {
	SimulatedBus bus;
	bus.readBack = { 0x34, 0x12 };
	BQ34Z100 gauge(bus);

	Result<uint16> value = gauge.ReadRegister16(0x08);
	VHAL_CHECK(!value.IsErr());
	VHAL_CHECK(bus.lastReadAddress == 0x08);
	VHAL_CHECK_EQ(value.Value(), 0x1234);
}


// A control command is written to the Control register low byte first, and the reply is read back in the same order.
void CheckControlCommandOrder() {
	SimulatedBus bus;
	bus.readBack = { 0xCD, 0xAB };
	BQ34Z100 gauge(bus);

	Result<uint16> reply = gauge.SendControlCommand(0x1234);
	VHAL_CHECK(bus.lastWriteAddress == 0x00);
	VHAL_CHECK(bus.lastWriteSize == 2);
	VHAL_CHECK_EQ(bus.lastWrite[0], 0x34);
	VHAL_CHECK_EQ(bus.lastWrite[1], 0x12);
	VHAL_CHECK(!reply.IsErr());
	VHAL_CHECK_EQ(reply.Value(), 0xABCD);
}


}


int main() {
	CheckRegisterReadOrder();
	CheckControlCommandOrder();
	return VhalCheck::Finish("TestBQ34Z100Wire");
}
