#include <VHAL.h>
#include <driver/spi_master.h>
#include <Adapter/Port/ESP32/Common/SPIAdapterESP.h>
#include <cstdio>
#include <vector>

// Host tests for the chip-select windows of SPIAdapterESP, against the ESP-IDF SPI master model in shim/driver/spi_master.h.
// The model logs each chip-select window with the bytes clocked while CS was asserted. The first group characterises the port
// as it is: one transfer is one window, and a Continuous window of two writes is two windows today. The GPIO chip select path
// holds its window through the base class and is checked through a recording pin.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSPIContinuous.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define SPI_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// Stands in for the GPIO chip-select pin. It records every drive of the pin, so a test can count the transitions a window makes.
class RecordingChipSelect : public GPIOAdapter<> {
public:
	bool state = true;
	std::vector<bool> transitions;


	RecordingChipSelect() : GPIOAdapter(static_cast<uint8>(7)) { }


	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	bool GetPinState() override {
		return state;
	}


	void SetPinState(bool value) override {
		state = value;
		transitions.push_back(value);
	}


	void TogglePinState() override {
		SetPinState(!state);
	}
};


void SetUpAdapter(SPIAdapterESP& spi, GPIOAdapter<>* chipSelect = nullptr) {
	SPIAdapterESP::Parameters parameters;
	parameters.mode = SPIAdapterESP::Mode::Master;
	parameters.direction = SPIAdapterESP::Direction::TxRx;
	parameters.clockPolarity = SPIAdapterESP::ClockPolarity::Low;
	parameters.clockPhase = SPIAdapterESP::ClockPhase::Edge1;
	parameters.firstBit = SPIAdapterESP::FirstBit::MSB;
	parameters.maxSpeedHz = 1000000;
	parameters.chipSelectPin = chipSelect;

	Result<uint32> status = spi.SetParameters(parameters);
	SPI_TRUE(status.IsOk());
}


void ExpectBytes(const std::vector<uint8_t>& actual, std::vector<uint8_t> expected, int line) {
	ExpectTrue(actual == expected, "window bytes", line);
}


// One WriteArray outside Continuous is one chip-select window.
void TestSingleWriteIsOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	uint8 data[3] = { 0x11, 0x22, 0x33 };
	SPI_TRUE(spi.WriteArray(data, 3) == ResultStatus::ok);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0x11, 0x22, 0x33 }, __LINE__);
	}
}


// A WriteArray above the chunk size is still one window: the port acquires the bus and keeps CS active across the chunks.
void TestChunkedWriteIsOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42, 4);
	SetUpAdapter(spi);

	uint8 data[10] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09 };
	SPI_TRUE(spi.WriteArray(data, 10) == ResultStatus::ok);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09 }, __LINE__);
	}
}


// One ReadArray outside Continuous is one window. A read clocks 0xFF out of MOSI and returns the scripted bytes.
void TestSingleReadIsOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.readReply = { 0x5A };

	uint8 value = 0;
	SPI_TRUE(spi.ReadArray(&value, 1) == ResultStatus::ok);
	SPI_TRUE(value == 0x5A);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0xFF }, __LINE__);
		ExpectBytes(window.rxBytes, { 0x5A }, __LINE__);
	}
}


// A read clocks 0xFF out of MOSI for every byte: a master receives only while it clocks, and an SD card needs MOSI high while
// it answers. The STM32 and ENS ports send 0xFF for a read; the ESP32 driver loads no TX data for a NULL tx_buffer.
void TestReadSendsOnesOnMosi() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.readReply = { 0x12, 0x34, 0x56, 0x78 };

	uint8 rx[4] = { 0, 0, 0, 0 };
	SPI_TRUE(spi.ReadArray(rx, 4) == ResultStatus::ok);
	SPI_TRUE(rx[0] == 0x12);
	SPI_TRUE(rx[1] == 0x34);
	SPI_TRUE(rx[2] == 0x56);
	SPI_TRUE(rx[3] == 0x78);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0xFF, 0xFF, 0xFF, 0xFF }, __LINE__);
		ExpectBytes(window.rxBytes, { 0x12, 0x34, 0x56, 0x78 }, __LINE__);
	}
}


// The asynchronous read uses the same 0xFF transmit buffer, and its completion callback reports only the receive side.
void TestAsyncReadSendsOnesOnMosi() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.readReply = { 0x9A };

	uint8 value = 0;
	SPI_TRUE(spi.ReadArrayAsync(&value, 1) == ResultStatus::ok);
	SPI_TRUE(value == 0x9A);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0xFF }, __LINE__);
		ExpectBytes(window.rxBytes, { 0x9A }, __LINE__);
	}
}


// One WriteReadArray outside Continuous is one window with the transmit bytes and the scripted receive bytes.
void TestSingleWriteReadIsOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.readReply = { 0x10, 0x20 };

	uint8 tx[2] = { 0x01, 0x02 };
	uint8 rx[2] = { 0, 0 };
	SPI_TRUE(spi.WriteReadArray(tx, rx, 2) == ResultStatus::ok);
	SPI_TRUE(rx[0] == 0x10);
	SPI_TRUE(rx[1] == 0x20);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0x01, 0x02 }, __LINE__);
		ExpectBytes(window.rxBytes, { 0x10, 0x20 }, __LINE__);
	}
}


// A Continuous window of two writes is one chip-select window.
void TestContinuousTwoWritesAreOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	uint8 first[2] = { 0xAA, 0xBB };
	uint8 second[3] = { 0xCC, 0xDD, 0xEE };
	spi.Continuous(true);
	SPI_TRUE(spi.WriteArray(first, 2) == ResultStatus::ok);
	SPI_TRUE(spi.WriteArray(second, 3) == ResultStatus::ok);
	spi.Continuous(false);

	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE }, __LINE__);
	}
}


// The issue's case: two writes and one read between Continuous(true) and Continuous(false) are one window. A read clocks 0xFF
// out of MOSI, and the scripted reply comes back inside the same window.
void TestContinuousWriteWriteReadAreOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.readReply = { 0x5A };

	uint8 first[2] = { 0xAA, 0xBB };
	uint8 second[1] = { 0xCC };
	uint8 value = 0;
	spi.Continuous(true);
	SPI_TRUE(spi.WriteArray(first, 2) == ResultStatus::ok);
	SPI_TRUE(spi.WriteArray(second, 1) == ResultStatus::ok);
	SPI_TRUE(spi.ReadArray(&value, 1) == ResultStatus::ok);
	spi.Continuous(false);

	SPI_TRUE(value == 0x5A);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0xAA, 0xBB, 0xCC, 0xFF }, __LINE__);
		ExpectBytes(window.rxBytes, { 0x5A }, __LINE__);
	}
}


// Opening the window acquires the bus and closing it releases the bus, even when no transfer runs in between.
void TestContinuousAcquiresAndReleasesTheBus() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	spi.Continuous(true);
	SPI_TRUE(spiMasterModel.acquireCount == 1);
	SPI_TRUE(spiMasterModel.hosts[SPI2_HOST].acquiring != nullptr);

	spi.Continuous(false);
	SPI_TRUE(spiMasterModel.releaseCount == 1);
	SPI_TRUE(spiMasterModel.hosts[SPI2_HOST].acquiring == nullptr);
}


// BeginWriteBytes owns its window outside Continuous, so it is refused while the window is open.
void TestBeginWriteInsideWindowIsBusy() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	uint8 first[2] = { 0x11, 0x22 };
	uint8 data[2] = { 0x33, 0x44 };
	spi.Continuous(true);
	SPI_TRUE(spi.WriteArray(first, 2) == ResultStatus::ok);
	SPI_TRUE(spi.BeginWriteBytes(data, 2) == ResultStatus::busy);
	spi.Continuous(false);

	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		SPI_TRUE(spiMasterModel.windows[0].closed);
		ExpectBytes(spiMasterModel.windows[0].txBytes, { 0x11, 0x22 }, __LINE__);
	}
}


// The asynchronous calls assert CS for their own transfer, so they are refused while a window is open.
void TestQueueAsyncInsideWindowIsBusy() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	uint8 first[2] = { 0x11, 0x22 };
	uint8 data[2] = { 0x33, 0x44 };
	spi.Continuous(true);
	SPI_TRUE(spi.WriteArray(first, 2) == ResultStatus::ok);
	SPI_TRUE(spi.WriteArrayAsync(data, 2) == ResultStatus::busy);
	spi.Continuous(false);

	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		SPI_TRUE(spiMasterModel.windows[0].closed);
		ExpectBytes(spiMasterModel.windows[0].txBytes, { 0x11, 0x22 }, __LINE__);
	}
}


// Destroying an adapter closes its open window and releases the bus before the device is removed.
void TestDeinitializeClosesWindow() {
	ResetSpiMasterModel();
	{
		SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
		SetUpAdapter(spi);

		uint8 data[2] = { 0x71, 0x72 };
		spi.Continuous(true);
		SPI_TRUE(spi.WriteArray(data, 2) == ResultStatus::ok);
		SPI_TRUE(spiMasterModel.windows.size() == 1);
		if (spiMasterModel.windows.size() == 1) {
			SPI_TRUE(!spiMasterModel.windows[0].closed);
		}
	}

	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		SPI_TRUE(spiMasterModel.windows[0].closed);
	}
	SPI_TRUE(spiMasterModel.releaseCount == 1);
	SPI_TRUE(!spiMasterModel.removedWhileAcquired);
}


// BeginWriteBytes outside Continuous owns its window: one transfer is one window.
void TestBeginWriteSingleTransferIsOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	uint8 data[2] = { 0x31, 0x32 };
	SPI_TRUE(spi.BeginWriteBytes(data, 2) == ResultStatus::ok);
	SPI_TRUE(spi.WaitWriteBytes(100) == ResultStatus::ok);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0x31, 0x32 }, __LINE__);
	}
}


// BeginWriteBytes outside Continuous holds CS across its chunks: several transfers are still one window.
void TestBeginWriteSeveralTransfersAreOneWindow() {
	ResetSpiMasterModel();
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, 42, 4);
	SetUpAdapter(spi);

	uint8 data[10] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09 };
	SPI_TRUE(spi.BeginWriteBytes(data, 10) == ResultStatus::ok);
	SPI_TRUE(spi.WaitWriteBytes(100) == ResultStatus::ok);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		const SpiModelWindow& window = spiMasterModel.windows[0];
		SPI_TRUE(window.closed);
		ExpectBytes(window.txBytes, { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09 }, __LINE__);
	}
}


// A GPIO chip select holds its window through the base class: the pin changes only at the open and at the close, not at the
// transfers inside the window.
void TestGpioChipSelectWindowHolds() {
	ResetSpiMasterModel();
	RecordingChipSelect chipSelect;
	SPIAdapterESP spi(SPI2_HOST, 44, 39, 43, -1);
	SetUpAdapter(spi, &chipSelect);
	size_t transitionsBefore = chipSelect.transitions.size();

	uint8 first[1] = { 0x01 };
	uint8 second[1] = { 0x02 };
	spi.Continuous(true);
	SPI_TRUE(chipSelect.state == false);
	SPI_TRUE(spi.WriteArray(first, 1) == ResultStatus::ok);
	SPI_TRUE(spi.WriteArray(second, 1) == ResultStatus::ok);
	spi.Continuous(false);

	SPI_TRUE(chipSelect.state == true);
	SPI_TRUE(chipSelect.transitions.size() == transitionsBefore + 2);
	SPI_TRUE(spiMasterModel.windows.empty());
}


}


int main() {
	TestSingleWriteIsOneWindow();
	TestChunkedWriteIsOneWindow();
	TestSingleReadIsOneWindow();
	TestReadSendsOnesOnMosi();
	TestAsyncReadSendsOnesOnMosi();
	TestSingleWriteReadIsOneWindow();
	TestContinuousTwoWritesAreOneWindow();
	TestContinuousWriteWriteReadAreOneWindow();
	TestContinuousAcquiresAndReleasesTheBus();
	TestBeginWriteInsideWindowIsBusy();
	TestQueueAsyncInsideWindowIsBusy();
	TestDeinitializeClosesWindow();
	TestBeginWriteSingleTransferIsOneWindow();
	TestBeginWriteSeveralTransfersAreOneWindow();
	TestGpioChipSelectWindowHolds();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSPIContinuous: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSPIContinuous: all checks passed\n");
	return 0;
}
