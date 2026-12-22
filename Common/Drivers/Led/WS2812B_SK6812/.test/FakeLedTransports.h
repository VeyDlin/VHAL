#pragma once
#include <VHAL.h>
#include <Adapter/Port/ESP32/Adapter/RmtAdapter.h>
#include <Adapter/SpiAdapter.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdio>
#include <span>
#include <vector>


// Test doubles of the WS2812B_SK6812 tests: a transport that records the frame it is given, an RMT adapter that records the bytes it
// is asked to send, and an SPI adapter with a divider of an 84 MHz bus, whose asynchronous write the test completes by hand.


inline int fakeFailureCount = 0;


inline void FakeExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		fakeFailureCount++;
		std::fprintf(stderr, "Fake check failed at line %d: %s\n", line, expression);
	}
}


#define LED_TRUE(condition) FakeExpectTrue(static_cast<bool>(condition), #condition, __LINE__)


// A transport that copies each frame it is given. It is busy from the start of a frame until the test calls Finish().
class RecordingTransport {
public:
	std::vector<uint8> received;
	uint32 sendCount = 0;
	bool busy = false;


public:
	ResultStatus Send(std::span<const uint8> bytes) {
		if (busy) {
			return ResultStatus::busy;
		}

		received.assign(bytes.begin(), bytes.end());
		sendCount++;
		busy = true;
		return ResultStatus::ok;
	}


	bool IsBusy() {
		return busy;
	}


	void Finish() {
		busy = false;
	}
};


// An RMT adapter that copies the bytes of each frame. It is busy from the start of a frame until the test calls Finish().
class FakeRmtAdapter : public RmtAdapter {
public:
	std::vector<uint8> received;
	uint32 transmitCount = 0;
	bool busy = false;


public:
	ResultStatus SetParameters(Parameters val) override {
		parameters = val;
		return ResultStatus::ok;
	}


	ResultStatus Transmit(const uint8* bytes, uint32 size) override {
		if (busy) {
			return ResultStatus::busy;
		}

		received.assign(bytes, bytes + size);
		transmitCount++;
		busy = true;
		return ResultStatus::ok;
	}


	bool IsBusy() const override {
		return busy;
	}


	ResultStatus Wait(uint32 timeoutMs) override {
		static_cast<void>(timeoutMs);
		return busy ? ResultStatus::timeout : ResultStatus::ok;
	}


	void Finish() {
		busy = false;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


struct FakeSpiHandle {
};


// An SPI adapter on an 84 MHz bus. Its divider is the one of the STM32 F4 port: the first divider of 2 to 256 at or below the request,
// or the slowest one. A nonzero clockOverrideHz replaces the divider: every request then gives that clock. Its synchronous write records
// the bytes. With asyncSupported set, BeginWriteBytes starts a write that stays in flight until the test calls CompleteWrite(). Without
// it, BeginWriteBytes returns notSupported as the base class does.
class FakeSpiAdapter : public SpiAdapter<FakeSpiHandle> {
public:
	static constexpr uint32 busClockHz = 84000000U;

	std::vector<uint8> written;
	uint32 writeCount = 0;
	uint32 beginCount = 0;
	ResultStatus writeStatus = ResultStatus::ok;
	bool asyncSupported = false;
	bool writeInFlight = false;
	bool writeDone = false;
	uint32 clockOverrideHz = 0U;


public:
	FakeSpiAdapter() : SpiAdapter<FakeSpiHandle>(nullptr, busClockHz) { }


	void CompleteWrite() {
		writeDone = true;
	}


	void IrqHandler() override { }
	void AbortReceive() override { }
	void AbortTransmit() override { }


	ResultStatus BeginWriteBytes(const uint8* bytes, uint32 size) override {
		if (!asyncSupported) {
			return ResultStatus::notSupported;
		}

		if (writeInFlight) {
			return ResultStatus::busy;
		}

		written.assign(bytes, bytes + size);
		beginCount++;
		writeInFlight = true;
		writeDone = false;
		return ResultStatus::ok;
	}


	ResultStatus WaitWriteBytes(uint32 timeoutMs) override {
		static_cast<void>(timeoutMs);
		if (!writeInFlight) {
			return ResultStatus::ok;
		}

		if (!writeDone) {
			return ResultStatus::timeout;
		}

		writeInFlight = false;
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	uint32 CalculatePrescaler() override {
		if (clockOverrideHz != 0U) {
			return clockOverrideHz;
		}

		for (uint32 shift = 1U; shift <= 8U; shift++) {
			const uint32 clock = inputBusClockHz / (1U << shift);
			if (clock <= parameters.maxSpeedHz) {
				return clock;
			}
		}

		return inputBusClockHz / 256U;
	}


	ResultStatus WriteByteArray(uint8* buffer, uint32 size) override {
		written.assign(buffer, buffer + size);
		writeCount++;
		return writeStatus;
	}


	ResultStatus ReadByteArray(uint8* buffer, uint32 size) override {
		static_cast<void>(buffer);
		static_cast<void>(size);
		return ResultStatus::notSupported;
	}


	ResultStatus WriteReadByteArray(uint8* txBuffer, uint8* rxBuffer, uint32 size) override {
		static_cast<void>(txBuffer);
		static_cast<void>(rxBuffer);
		static_cast<void>(size);
		return ResultStatus::notSupported;
	}


	ResultStatus WriteByteArrayAsync(uint8* buffer, uint32 size) override {
		static_cast<void>(buffer);
		static_cast<void>(size);
		return ResultStatus::notSupported;
	}


	ResultStatus ReadByteArrayAsync(uint8* buffer, uint32 size) override {
		static_cast<void>(buffer);
		static_cast<void>(size);
		return ResultStatus::notSupported;
	}


	ResultStatus WriteReadByteArrayAsync(uint8* txBuffer, uint8* rxBuffer, uint32 size) override {
		static_cast<void>(txBuffer);
		static_cast<void>(rxBuffer);
		static_cast<void>(size);
		return ResultStatus::notSupported;
	}
};
