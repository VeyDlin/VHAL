#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/SPIAdapter001.h>

#include <vector>


namespace {


// The FIFO status has the TX FIFO empty and the block not busy, so every poll of the port completes.
constexpr uint32 IdleFifoStatus = 1 << 0;


void ResetRegisters() {
	simSpi0 = {};
	simSpi1 = {};
	simSyscon = {};
	simSpi0.FSR = IdleFifoStatus;
	simSpi1.FSR = IdleFifoStatus;
}


// Exposes the transfer states the adapter keeps.
class SPIProbe : public SPIAdapter001 {
public:
	using SPIAdapter001::SPIAdapter001;

	ResultStatus RxState() const {
		return rxState;
	}

	ResultStatus TxState() const {
		return txState;
	}
};


// A running receive and a running transmit set their interrupt enables. Deinitialization ends both, clears the enables, and
// disables the peripheral. The other control bits, the other instance and the clock gate are left as they were.
void TestDeinitializationEndsTransfersAndStopsPeripheral() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	uint8 receiveBuffer[4] = {};
	uint8 transmitBuffer[2] = {0x11, 0x22};
	VHAL_CHECK(spi.ReadArrayAsync(receiveBuffer, 4) == ResultStatus::ok);
	VHAL_CHECK(spi.WriteArrayAsync(transmitBuffer, 2) == ResultStatus::ok);
	VHAL_CHECK_EQ(simSpi0.IER & ((1 << 0) | (1 << 1)), (1 << 0) | (1 << 1));
	uint32 control1 = simSpi0.CTRL1;
	simSpi1.IER = (1 << 1);
	simSpi1.CTRL1 = (1 << 0);
	uint32 clockGate = simSyscon.APB_CLKEN;

	VHAL_CHECK(spi.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simSpi0.IER, 0);
	VHAL_CHECK_EQ(simSpi0.CTRL1, control1 & ~(1 << 0));
	VHAL_CHECK(spi.RxState() == ResultStatus::ready);
	VHAL_CHECK(spi.TxState() == ResultStatus::ready);
	VHAL_CHECK_EQ(simSpi1.IER, 1 << 1);
	VHAL_CHECK_EQ(simSpi1.CTRL1, 1 << 0);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN, clockGate);
}


// Every status operation refuses with noInit once deinitialized, and does not touch the block. A following SetParameters() works
// again, and the blocking transfer runs.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	VHAL_CHECK(spi.Deinitialization() == ResultStatus::ok);
	uint32 control1 = simSpi0.CTRL1;

	uint8 buffer[2] = {0x33, 0x44};
	VHAL_CHECK(spi.WriteArray(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(spi.ReadArray(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(spi.WriteArrayAsync(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(spi.ReadArrayAsync(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(spi.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	VHAL_CHECK_EQ(simSpi0.IER, 0);
	VHAL_CHECK_EQ(simSpi0.CTRL1, control1);

	VHAL_CHECK(spi.SetParameters({}).IsOk());
	VHAL_CHECK(spi.WriteArray(buffer, 2) == ResultStatus::ok);
	VHAL_CHECK(spi.TxState() == ResultStatus::ready);
}


// A before-hook that fails leaves the port running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	uint8 buffer[2] = {0x55, 0x66};
	VHAL_CHECK(spi.WriteArrayAsync(buffer, 2) == ResultStatus::ok);
	uint32 control1 = simSpi0.CTRL1;
	spi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(spi.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simSpi0.IER & (1 << 1), 1 << 1);
	VHAL_CHECK_EQ(simSpi0.CTRL1, control1);
	VHAL_CHECK(spi.TxState() == ResultStatus::busy);
}


// The before-hook runs while the transfer is still enabled, and the after-hook runs once the port has turned off.
void TestHooksRunInOrder() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	uint8 buffer[2] = {0x77, 0x88};
	VHAL_CHECK(spi.WriteArrayAsync(buffer, 2) == ResultStatus::ok);
	std::vector<int> order;
	uint32 ierInBeforeHook = 0;
	uint32 ierInAfterHook = 0xFF;
	spi.beforePeripheryDeinitialization = [&order, &ierInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		ierInBeforeHook = simSpi0.IER;
		return ResultStatus::ok;
	};
	spi.afterPeripheryDeinitialization = [&order, &ierInAfterHook]() -> ResultStatus {
		order.push_back(3);
		ierInAfterHook = simSpi0.IER;
		return ResultStatus::ok;
	};

	VHAL_CHECK(spi.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(ierInBeforeHook & (1 << 1), 1 << 1);
	VHAL_CHECK_EQ(ierInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized port off.
void TestDestructorStopsInitializedSpi() {
	ResetRegisters();
	{
		SPIAdapter001 spi(CMSDK_SPI0, 48000000);
		VHAL_CHECK(spi.SetParameters({}).IsOk());
		simSpi0.CTRL1 |= (1 << 0);
		simSpi0.IER = 0x7;
	}

	VHAL_CHECK_EQ(simSpi0.IER, 0);
	VHAL_CHECK_EQ(simSpi0.CTRL1 & (1 << 0), 0);
}


// The destructor of a port that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedSpi() {
	ResetRegisters();
	{
		SPIAdapter001 spi(CMSDK_SPI0, 48000000);
		simSpi0.CTRL1 = (1 << 0);
		simSpi0.IER = 0x5;
	}

	VHAL_CHECK_EQ(simSpi0.IER, 0x5);
	VHAL_CHECK_EQ(simSpi0.CTRL1 & (1 << 0), 1 << 0);
}


// The transfers count in 16 bits. A longer transfer is refused with invalidParameter, blocking or asynchronous, before the
// transmit or receive state changes or an interrupt is enabled. A transfer of 65535 bytes is still accepted.
void TestSizeAboveSixteenBitsIsRefused() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	std::vector<uint8> big(65536, 0);
	uint32 interruptsBefore = simSpi0.IER;

	VHAL_CHECK(spi.WriteArray(big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.ReadArray(big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteReadArray(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.ReadArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteReadArrayAsync(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.RxState() == ResultStatus::ready);
	VHAL_CHECK(spi.TxState() == ResultStatus::ready);
	VHAL_CHECK_EQ(simSpi0.IER, interruptsBefore);

	SPIProbe accepted(CMSDK_SPI0, 48000000);
	VHAL_CHECK(accepted.SetParameters({}).IsOk());
	VHAL_CHECK(accepted.WriteArrayAsync(big.data(), 65535) == ResultStatus::ok);
}


// The count of a transfer is in bytes. A 16-bit item is two bytes, so 32768 items are 65536 bytes and are refused, blocking or
// asynchronous, before anything starts. 32767 items are 65534 bytes, which the counters hold, and each call accepts them.
void TestSixteenBitItemCountIsCountedInBytes() {
	ResetRegisters();
	SPIProbe spi(CMSDK_SPI0, 48000000);
	VHAL_CHECK(spi.SetParameters({}).IsOk());
	std::vector<uint16> big(32768, 0);
	uint32 interruptsBefore = simSpi0.IER;

	VHAL_CHECK(spi.WriteArray(big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.ReadArray(big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteReadArray(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.ReadArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.WriteReadArrayAsync(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	VHAL_CHECK(spi.RxState() == ResultStatus::ready);
	VHAL_CHECK(spi.TxState() == ResultStatus::ready);
	VHAL_CHECK_EQ(simSpi0.IER, interruptsBefore);

	std::vector<uint16> limit(32767, 0);
	SPIProbe accepted(CMSDK_SPI0, 48000000);
	VHAL_CHECK(accepted.SetParameters({}).IsOk());
	VHAL_CHECK(accepted.WriteArrayAsync(limit.data(), 32767) == ResultStatus::ok);

	SPIProbe blocking(CMSDK_SPI0, 48000000);
	VHAL_CHECK(blocking.SetParameters({}).IsOk());
	VHAL_CHECK(blocking.WriteArray(limit.data(), 32767) == ResultStatus::ok);
}


}


int main() {
	TestDeinitializationEndsTransfersAndStopsPeripheral();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestSizeAboveSixteenBitsIsRefused();
	TestSixteenBitItemCountIsCountedInBytes();
	TestDestructorStopsInitializedSpi();
	TestDestructorLeavesNeverInitializedSpi();

	return VhalCheck::Finish("TestSpiAdapter001");
}
