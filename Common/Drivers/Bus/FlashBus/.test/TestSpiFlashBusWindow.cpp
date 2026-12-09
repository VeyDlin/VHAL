#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include "FakeSpi.h"
#include <array>
#include <cstdio>
#include <string>
#include <vector>


// Host tests of the full-duplex window of the plain SPI bus. A bus opted in with the window arms the adapter before chip select falls,
// moves the header and the data in one WriteReadArray inside the window, copies the data out after the header, and disarms after chip
// select rises. A bus without the opt-in, and a read too large for the scratch, keeps the separate header and data transfers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiFlashBusWindow.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiFlashBusWindow.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define WB_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define WB_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// A fake SPI with the three window calls. It logs the calls in order, the select and the release included, and it keeps the bytes the
// window sent. The window fills the receive buffer with 0xA0 plus the index, so the copy-out is checkable.
struct WindowSpi : FakeSpiAdapter {
	std::vector<std::string> calls;
	std::vector<uint8> transmitted;
	uint32 armedSize = 0;
	ResultStatus armStatus = ResultStatus::ok;
	ResultStatus windowStatus = ResultStatus::ok;


	ResultStatus ArmWriteRead(uint8* transmit, uint8* receive, uint32 size) {
		(void)transmit;
		(void)receive;
		calls.push_back("arm");
		armedSize = size;
		return armStatus;
	}


	void Continuous(bool enable) {
		calls.push_back(enable ? "select" : "release");
		FakeSpiAdapter::Continuous(enable);
	}


	// The window's chip select is the same call the fake logs for Continuous, so the order checks see one select and one release around the
	// transfer.
	ResultStatus WriteReadWindow(uint8* transmit, uint8* receive, uint32 size) {
		Continuous(true);
		ResultStatus status = WriteReadArray(transmit, receive, size);
		Continuous(false);
		return status;
	}


	ResultStatus WriteReadArray(uint8* transmit, uint8* receive, uint32 size) {
		calls.push_back("window");
		transmitted.assign(transmit, transmit + size);
		for (uint32 index = 0; index < size; index++) {
			receive[index] = static_cast<uint8>(0xA0 + index);
		}
		return windowStatus;
	}


	ResultStatus DisarmWriteRead() {
		calls.push_back("disarm");
		return ResultStatus::ok;
	}
};


FlashTransaction PsramRead(uint32 address) {
	FlashTransaction transaction;
	transaction.opcode = 0x0B;
	transaction.address = address;
	transaction.addressBytes = 3;
	transaction.dummyCycles = 8;
	return transaction;
}


// A twelve-byte read is one window: arm, select, the one WriteReadArray, release, disarm. The header and the 0xFF clocks go out, and
// the data comes back from after the header.
void TestWindowIsOneFullDuplexTransfer() {
	WindowSpi spi;
	SpiFlashBus<WindowSpi> bus(spi, true);
	std::array<uint8, 12> data{};

	WB_EQ(bus.Read(PsramRead(0x123), data), ResultStatus::ok);
	WB_TRUE(spi.calls == (std::vector<std::string>{ "arm", "select", "window", "release", "disarm" }));
	WB_EQ(spi.armedSize, 17);
	WB_EQ(spi.transmitted.size(), 17);
	WB_EQ(spi.transmitted[0], 0x0B);
	WB_EQ(spi.transmitted[1], 0x00);
	WB_EQ(spi.transmitted[2], 0x01);
	WB_EQ(spi.transmitted[3], 0x23);
	WB_EQ(spi.transmitted[4], 0xFF);
	for (std::size_t index = 5; index < spi.transmitted.size(); index++) {
		WB_EQ(spi.transmitted[index], 0xFF);
	}
	for (std::size_t index = 0; index < data.size(); index++) {
		WB_EQ(data[index], 0xA0 + 5 + index);
	}
}


// Without the opt-in the read is the header transfer and the data transfer, as before, and no window call is made.
void TestPlainBusKeepsSeparateTransfers() {
	WindowSpi spi;
	spi.reply = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
	SpiFlashBus<WindowSpi> bus(spi);
	std::array<uint8, 12> data{};

	WB_EQ(bus.Read(PsramRead(0x123), data), ResultStatus::ok);
	WB_TRUE(spi.calls == (std::vector<std::string>{ "select", "release" }));
	for (std::size_t index = 0; index < data.size(); index++) {
		WB_EQ(data[index], index + 1);
	}
}


// A read whose window does not fit the scratch keeps the separate transfers, even on the opt-in bus.
void TestLargeReadKeepsSeparateTransfers() {
	WindowSpi spi;
	SpiFlashBus<WindowSpi> bus(spi, true);
	std::vector<uint8> data(100, 0);

	WB_EQ(bus.Read(PsramRead(0x000), data), ResultStatus::ok);
	for (const std::string& call : spi.calls) {
		WB_TRUE(call != "arm");
		WB_TRUE(call != "window");
	}
}


// A window that fails still releases chip select and disarms, and its status is returned.
void TestWindowFailureReleasesChipSelect() {
	WindowSpi spi;
	spi.windowStatus = ResultStatus::busError;
	SpiFlashBus<WindowSpi> bus(spi, true);
	std::array<uint8, 12> data{};

	WB_EQ(bus.Read(PsramRead(0x123), data), ResultStatus::busError);
	WB_TRUE(spi.calls == (std::vector<std::string>{ "arm", "select", "window", "release", "disarm" }));
}


// A refused arm starts no window: chip select does not fall.
void TestRefusedArmStartsNoWindow() {
	WindowSpi spi;
	spi.armStatus = ResultStatus::busy;
	SpiFlashBus<WindowSpi> bus(spi, true);
	std::array<uint8, 12> data{};

	WB_EQ(bus.Read(PsramRead(0x123), data), ResultStatus::busy);
	WB_TRUE(spi.calls == (std::vector<std::string>{ "arm" }));
}


} // namespace


int main() {
	TestWindowIsOneFullDuplexTransfer();
	TestPlainBusKeepsSeparateTransfers();
	TestLargeReadKeepsSeparateTransfers();
	TestWindowFailureReleasesChipSelect();
	TestRefusedArmStartsNoWindow();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiFlashBusWindow: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiFlashBusWindow: all checks passed\n");
	return 0;
}
