#include "FakeBusAdapters.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <span>
#include <string_view>


// Host tests of the widths and spans of the UART, SPI and I2C calls. A value's type decides how many bytes go out, so the
// tests check the byte count each call sends. The refusals of a literal of type int are in BuilderErrors.


using namespace std::chrono_literals;


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestBusWidths.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define BW_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// A count of 2^32 + 1 bytes: a size that a uint32 cannot hold. The calls must refuse it before any byte goes out. The test runs on a
// 64-bit host, where the count is representable; a 32-bit size_t keeps only the low bits, so the test is run on the host only.
constexpr std::size_t oversizeCount = static_cast<std::size_t>(0x100000001ULL);


uint8 sharedByte = 0x5A;


void TestUartWrite() {
	FakeUart uart;
	uint8 byteValue = 0x41;
	uint16 halfValue = 0x1234;
	int32 wideValue = 0x01020304;

	BW_EQ(uart.Write(uint8{0x41}), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);
	BW_EQ(uart.lastFirstByte, 0x41);

	uart.Write(byteValue);
	BW_EQ(uart.lastSize, 1);

	uart.Write(halfValue);
	BW_EQ(uart.lastSize, 2);

	uart.Write<int32>(wideValue);
	BW_EQ(uart.lastSize, 4);

	uart.Write('A');
	BW_EQ(uart.lastSize, 1);

	uart.Write<uint8>(0x41);
	BW_EQ(uart.lastSize, 1);

	uart.Write<int>(5);
	BW_EQ(uart.lastSize, 4);

	BW_EQ(uart.writeCalls, 7);
}


void TestUartWriteAsyncWidth() {
	FakeUart uart;
	uint8 byteValue = 0x41;
	uint32 wideValue = 7;

	uart.WriteAsync(byteValue);
	BW_EQ(uart.lastSize, 1);

	uart.WriteAsync(wideValue);
	BW_EQ(uart.lastSize, 4);

	uart.WriteAsync<uint8>(byteValue);
	BW_EQ(uart.lastSize, 1);
}


void TestUartArrays() {
	FakeUart uart;
	std::array<uint8, 3> pattern = { 1, 2, 3 };
	uint8 raw[4] = { 4, 5, 6, 7 };

	BW_EQ(uart.WriteArray(pattern), ResultStatus::ok);
	BW_EQ(uart.lastSize, 3);

	BW_EQ(uart.WriteArray(raw), ResultStatus::ok);
	BW_EQ(uart.lastSize, 4);

	BW_EQ(uart.WriteArray(std::span<const uint8>(raw).first(2)), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);

	BW_EQ(uart.WriteArray(raw, 3), ResultStatus::ok);
	BW_EQ(uart.lastSize, 3);

	BW_EQ(uart.WriteArray(&sharedByte, 1), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);

	BW_EQ(uart.WriteArrayAsync(pattern), ResultStatus::ok);
	BW_EQ(uart.lastSize, 3);

	BW_EQ(uart.WriteArrayAsync(std::span<const uint8>(raw)), ResultStatus::ok);
	BW_EQ(uart.lastSize, 4);

	uint8 received[2] = { 0, 0 };
	BW_EQ(uart.ReadArray(std::span<uint8>(received)), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);

	BW_EQ(uart.ReadArray(&sharedByte), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);

	BW_EQ(uart.ReadArrayAsync(std::span<uint8>(received)), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);
}


void TestUartArrayOverflowIsRefused() {
	FakeUart uart;
	uart.WriteArray(&sharedByte, 1);
	uint32 before = uart.writeCalls;

	std::span<const uint8> tooLong(&sharedByte, oversizeCount);
	BW_EQ(uart.WriteArray(tooLong), ResultStatus::outOfRange);
	BW_EQ(uart.WriteArrayAsync(tooLong), ResultStatus::outOfRange);
	BW_EQ(uart.writeCalls, before);

	std::span<uint8> tooLongRead(&sharedByte, oversizeCount);
	uint32 readBefore = uart.readCalls;
	BW_EQ(uart.ReadArray(tooLongRead), ResultStatus::outOfRange);
	BW_EQ(uart.ReadArrayAsync(tooLongRead), ResultStatus::outOfRange);
	BW_EQ(uart.readCalls, readBefore);
}


void TestUartStrings() {
	FakeUart uart;

	BW_EQ(uart.WriteString("ab"), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);
	BW_EQ(uart.lastFirstByte, 'a');

	std::string_view text = "xyz";
	BW_EQ(uart.WriteString(text), ResultStatus::ok);
	BW_EQ(uart.lastSize, 3);

	BW_EQ(uart.WriteString(std::string_view("xyzw", 2)), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);

	BW_EQ(uart.WriteStringAsync("hello"), ResultStatus::ok);
	BW_EQ(uart.lastSize, 5);
}


void TestUartStringOverflowIsRefused() {
	static const char text[] = "a";
	FakeUart uart;
	uart.WriteString("a");
	uint32 before = uart.writeCalls;

	std::string_view tooLong(text, oversizeCount);
	BW_EQ(uart.WriteString(tooLong), ResultStatus::outOfRange);
	BW_EQ(uart.WriteStringAsync(tooLong), ResultStatus::outOfRange);
	BW_EQ(uart.writeCalls, before);
}


void TestUartTimeout() {
	FakeUart uart;

	BW_EQ(uart.SetTimeout(200ms), ResultStatus::ok);
	BW_EQ(uart.Timeout(), 200);

	BW_EQ(uart.SetTimeout(std::chrono::milliseconds(-1)), ResultStatus::invalidParameter);
	BW_EQ(uart.Timeout(), 200);

	BW_EQ(uart.SetTimeout(std::chrono::milliseconds(4294967296LL)), ResultStatus::invalidParameter);
	BW_EQ(uart.Timeout(), 200);

	BW_EQ(uart.SetTimeout(std::chrono::milliseconds(4294967295LL)), ResultStatus::ok);
	BW_EQ(uart.Timeout(), 4294967295LL);

	uart.SetTimeout(500U);
	BW_EQ(uart.Timeout(), 500);
}


void TestSpiWidthsAndSpans() {
	FakeSpi spi;
	uint8 byteValue = 0x41;
	int32 wideValue = 9;
	std::array<uint8, 3> pattern = { 1, 2, 3 };

	spi.Write(uint8{0x41});
	BW_EQ(spi.lastSize, 1);

	spi.Write(byteValue);
	BW_EQ(spi.lastSize, 1);

	spi.Write<int32>(wideValue);
	BW_EQ(spi.lastSize, 4);

	BW_EQ(spi.WriteArray(pattern), ResultStatus::ok);
	BW_EQ(spi.lastSize, 3);

	BW_EQ(spi.WriteArray(pattern.data(), 2), ResultStatus::ok);
	BW_EQ(spi.lastSize, 2);

	uint8 received[2] = { 0, 0 };
	BW_EQ(spi.ReadArray(std::span<uint8>(received)), ResultStatus::ok);
	BW_EQ(spi.lastSize, 2);

	BW_EQ(spi.WriteArrayAsync(std::span<const uint8>(pattern)), ResultStatus::ok);
	BW_EQ(spi.lastSize, 3);

	BW_EQ(spi.ReadArrayAsync(std::span<uint8>(received)), ResultStatus::ok);
	BW_EQ(spi.lastSize, 2);
}


void TestSpiAsyncCountLimit() {
	static uint8 sixtyFourKilobytes[0x10000];
	FakeSpi spi;

	BW_EQ(spi.WriteArrayAsync(std::span<const uint8>(sixtyFourKilobytes, 0xFFFFU)), ResultStatus::ok);
	BW_EQ(spi.lastSize, 0xFFFF);

	BW_EQ(spi.WriteArrayAsync(std::span<const uint8>(sixtyFourKilobytes, 0x10000U)), ResultStatus::outOfRange);
	BW_EQ(spi.ReadArrayAsync(std::span<uint8>(sixtyFourKilobytes, 0x10000U)), ResultStatus::outOfRange);

	spi.SetTimeout(300U);
	BW_EQ(spi.Timeout(), 300);
}


void TestI2cAddressWidths() {
	FakeI2c i2c;
	uint8 byteValue = 0x55;

	i2c.Read<uint8>(0x68, uint8{0x75});
	BW_EQ(i2c.lastDevice, 0x68);
	BW_EQ(i2c.lastAddress, 0x75);
	BW_EQ(i2c.lastAddressSize, 1);

	i2c.Read<uint8>(0x68, uint16{0x1234});
	BW_EQ(i2c.lastAddressSize, 2);

	i2c.Write(0x50, uint8{0x10}, byteValue);
	BW_EQ(i2c.lastAddressSize, 1);
	BW_EQ(i2c.lastDataSize, 1);

	i2c.Write(0x50, uint16{0x0102}, uint16{0x0304});
	BW_EQ(i2c.lastAddressSize, 2);
	BW_EQ(i2c.lastDataSize, 2);

	i2c.Write<uint8>(0x50, uint8{0x10}, 0x55);
	BW_EQ(i2c.lastDataSize, 1);

	int32 wideValue = 9;
	i2c.Write<int32>(0x50, uint8{0x10}, wideValue);
	BW_EQ(i2c.lastDataSize, 4);
	BW_EQ(i2c.lastAddressSize, 1);

	i2c.Read<uint8, uint8>(0x68, 0x75);
	BW_EQ(i2c.lastAddressSize, 1);
}


void TestI2cArrays() {
	FakeI2c i2c;
	const uint8 constPattern[3] = { 1, 2, 3 };
	uint8 raw[4] = { 4, 5, 6, 7 };
	std::array<uint8, 2> pattern = { 8, 9 };
	uint8 byteValue = 0x41;

	BW_EQ(i2c.WriteArray(0x50, uint8{0x10}, constPattern, 3), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 3);
	BW_EQ(i2c.lastAddressSize, 1);

	BW_EQ(i2c.WriteArrayAsync(0x50, uint8{0x10}, constPattern, 3), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 3);

	BW_EQ(i2c.WriteArray(0x50, uint16{0x0102}, raw, 4), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 4);
	BW_EQ(i2c.lastAddressSize, 2);

	BW_EQ(i2c.WriteArray(0x50, uint8{0x10}, std::span<const uint8>(pattern)), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 2);

	BW_EQ(i2c.WriteArrayAsync(0x50, uint8{0x10}, std::span<const uint8>(pattern)), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 2);

	BW_EQ(i2c.ReadArray(0x50, uint8{0x10}, std::span<uint8>(raw)), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 4);

	BW_EQ(i2c.ReadArray(0x50, uint8{0x10}, &byteValue), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 1);

	BW_EQ(i2c.ReadArrayAsync(0x50, uint8{0x10}, std::span<uint8>(raw)), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 4);

	BW_EQ(i2c.ReadArray(0x50, uint8{0x10}, raw, 2), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 2);
}


// The read forms that keep their meaning: a pointer to one value, a pointer variable, a pointer with a count, and the async forms.
void TestReadForms() {
	FakeUart uart;
	FakeSpi spi;
	FakeI2c i2c;
	FakeAdc adc;
	uint8 raw[4] = { 0, 0, 0, 0 };
	uint8 *pointerVariable = raw;
	uint16 half = 0;
	uint16 wide[2] = { 0, 0 };

	BW_EQ(uart.ReadArray(&sharedByte), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);

	BW_EQ(uart.ReadArray(pointerVariable), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);

	BW_EQ(uart.ReadArray(&half), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);

	BW_EQ(uart.ReadArray(raw, 3), ResultStatus::ok);
	BW_EQ(uart.lastSize, 3);

	BW_EQ(uart.ReadArrayAsync(&sharedByte), ResultStatus::ok);
	BW_EQ(uart.lastSize, 1);

	BW_EQ(uart.ReadArrayAsync(raw, 2), ResultStatus::ok);
	BW_EQ(uart.lastSize, 2);

	BW_EQ(spi.ReadArray(raw, 3), ResultStatus::ok);
	BW_EQ(spi.lastSize, 3);

	BW_EQ(spi.ReadArrayAsync(raw, 2), ResultStatus::ok);
	BW_EQ(spi.lastSize, 2);

	BW_EQ(i2c.ReadArray(0x50, uint8{0x10}, &sharedByte), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 1);

	BW_EQ(i2c.ReadArray(0x50, uint8{0x10}, raw, 2), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 2);

	BW_EQ(i2c.ReadArrayAsync(0x50, uint8{0x10}, &sharedByte), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 1);

	BW_EQ(i2c.ReadArrayAsync(0x50, uint8{0x10}, raw, 3), ResultStatus::ok);
	BW_EQ(i2c.lastDataSize, 3);

	BW_EQ(adc.ReadArray(&half), ResultStatus::ok);
	BW_EQ(adc.lastSize, 2);

	BW_EQ(adc.ReadArray(wide, 2), ResultStatus::ok);
	BW_EQ(adc.lastSize, 4);

	BW_EQ(adc.ReadArrayAsync(&half), ResultStatus::ok);
	BW_EQ(adc.lastSize, 2);
}


void TestDmaSpanCount() {
	FakeDma dma(nullptr, 0);
	std::array<uint16, 4> source = { 1, 2, 3, 4 };
	std::array<uint16, 4> target = { 0, 0, 0, 0 };
	uint16 small[3] = { 0, 0, 0 };

	BW_EQ(dma.Start(source.data(), std::span<uint16>(target)), ResultStatus::ok);
	BW_EQ(dma.lastSize, 8);

	BW_EQ(dma.Start(source.data(), small), ResultStatus::ok);
	BW_EQ(dma.lastSize, 6);

	BW_EQ(dma.Start(source.data(), std::span<uint16>(target).first(2)), ResultStatus::ok);
	BW_EQ(dma.lastSize, 4);

	static uint8 bytes[1];
	uint32 startsBefore = dma.startCalls;
	BW_EQ(dma.Start(bytes, std::span<uint8>(bytes, oversizeCount)), ResultStatus::outOfRange);
	BW_EQ(dma.startCalls, startsBefore);
}


void TestAdcReadCount() {
	FakeAdc adc;
	uint16 buffer[4] = { 0, 0, 0, 0 };
	uint16 big[1] = { 0 };

	BW_EQ(adc.ReadArray(buffer, 4), ResultStatus::ok);
	BW_EQ(adc.lastSize, 8);

	BW_EQ(adc.ReadArray(big, 0x7FFFU), ResultStatus::ok);
	BW_EQ(adc.lastSize, 0xFFFE);

	uint32 readsBefore = adc.readCalls;
	BW_EQ(adc.ReadArray(big, 0x8000U), ResultStatus::outOfRange);
	BW_EQ(adc.ReadArrayAsync(big, 0x8000U), ResultStatus::outOfRange);
	BW_EQ(adc.readCalls, readsBefore);

	BW_EQ(adc.SetTimeout(100ms), ResultStatus::ok);
	BW_EQ(adc.Timeout(), 100);
	BW_EQ(adc.SetTimeout(std::chrono::milliseconds(-1)), ResultStatus::invalidParameter);
	BW_EQ(adc.Timeout(), 100);
}


void TestI2cTimeout() {
	FakeI2c i2c;

	BW_EQ(i2c.SetTimeout(250ms), ResultStatus::ok);
	BW_EQ(i2c.Timeout(), 250);

	BW_EQ(i2c.SetTimeout(std::chrono::milliseconds(-5)), ResultStatus::invalidParameter);
	BW_EQ(i2c.Timeout(), 250);

	BW_EQ(i2c.SetTimeout(std::chrono::milliseconds(4294967296LL)), ResultStatus::invalidParameter);
	BW_EQ(i2c.Timeout(), 250);
}


}


int main() {
	TestUartWrite();
	TestUartWriteAsyncWidth();
	TestUartArrays();
	TestUartArrayOverflowIsRefused();
	TestUartStrings();
	TestUartStringOverflowIsRefused();
	TestUartTimeout();
	TestSpiWidthsAndSpans();
	TestSpiAsyncCountLimit();
	TestI2cAddressWidths();
	TestI2cArrays();
	TestI2cTimeout();
	TestReadForms();
	TestDmaSpanCount();
	TestAdcReadCount();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBusWidths: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBusWidths: all checks passed\n");
	return 0;
}
