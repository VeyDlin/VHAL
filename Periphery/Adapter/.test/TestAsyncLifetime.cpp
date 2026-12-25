#include "FakeBusAdapters.h"
#include <cstdio>


// Host tests of the lifetime of the buffers of the asynchronous calls. A fake port keeps the pointer of a call and moves the bytes
// only when CompletePending runs, after the call has returned, as an interrupt or a DMA does. A call that kept the address of its
// own parameter or of a local would point into a dead frame here. Built with the address sanitizer and
// ASAN_OPTIONS=detect_stack_use_after_return=1, such a call fails with a stack-use-after-return report.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAsyncLifetime.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define AL_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


void TestUartWriteOutlivesCall() {
	FakeUart uart;
	uint8 value = 0x5A;

	AL_EQ(uart.WriteAsync(value), ResultStatus::ok);
	uart.CompletePending();
	AL_EQ(uart.lastFirstByte, 0x5A);
}


void TestUartReadOutlivesCall() {
	FakeUart uart;
	uint8 received = 0;

	AL_EQ(uart.ReadAsync(received), ResultStatus::ok);
	uart.CompletePending();
	AL_EQ(received, 0x7E);
}


void TestSpiWriteOutlivesCall() {
	FakeSpi spi;
	uint8 value = 0x5A;

	AL_EQ(spi.WriteAsync(value), ResultStatus::ok);
	spi.CompletePending();
	AL_EQ(spi.lastFirstByte, 0x5A);
}


void TestSpiReadOutlivesCall() {
	FakeSpi spi;
	uint8 received = 0;

	AL_EQ(spi.ReadAsync(&received), ResultStatus::ok);
	spi.CompletePending();
	AL_EQ(received, 0x7E);
}


void TestI2cWriteOutlivesCall() {
	FakeI2c i2c;
	uint8 value = 0x5A;

	AL_EQ(i2c.WriteAsync(0x50, uint8{0x10}, value), ResultStatus::ok);
	i2c.CompletePending();
	AL_EQ(i2c.lastFirstByte, 0x5A);
}


void TestI2cReadOutlivesCall() {
	FakeI2c i2c;
	uint8 received = 0;

	AL_EQ(i2c.ReadAsync(0x50, uint8{0x10}, received), ResultStatus::ok);
	i2c.CompletePending();
	AL_EQ(received, 0x7E);
}


}


int main() {
	TestUartWriteOutlivesCall();
	TestUartReadOutlivesCall();
	TestSpiWriteOutlivesCall();
	TestSpiReadOutlivesCall();
	TestI2cWriteOutlivesCall();
	TestI2cReadOutlivesCall();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAsyncLifetime: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAsyncLifetime: all checks passed\n");
	return 0;
}
