#include <VHAL.h>
#include <Stm32F4AdcSim.h>
#include <Adapter/Port/STM32/F4/ADCAdapterF4.h>
#include <cstdio>


// Host tests for the F4 ADC adapter: the size a read must have to hold one result. The register model is in
// shim/Stm32F4AdcSim.h.


namespace {


int failureCount = 0;

ADC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


void ResetCase() {
	regs = ADC_TypeDef();
	simConversionCompletes = true;
}


// The adapter with a chosen resolution. The resolution is protected in the adapter, so the test sets it through this subclass.
class ResolutionAdapter : public ADCAdapterF4 {
public:
	ResolutionAdapter(ADC_TypeDef *adc, Resolution resolutionValue): ADCAdapterF4(adc) {
		parameters.resolution = resolutionValue;
	}
};


// The blocking read already refuses a size that holds no result. It is the reference for the asynchronous read.
void TestBlockingReadRefusesSizeBelowOneResult() {
	ResetCase();
	ADCAdapterF4 adapter(&regs);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::invalidParameter);
}



// At 12-bit resolution one result takes two bytes. A one-byte buffer holds no result, so the read is refused before a
// conversion can write past the buffer.
void TestAsyncReadRefusesSizeBelowOneResult() {
	ResetCase();
	ADCAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
}


// The conversion never ends, so the wait for the end-of-conversion flag runs out its timeout and the read gives up. The wait
// counts its ticks in flag reads, so the tick moved by at least the timeout.
void TestBlockingReadTimesOutWhenConversionNeverEnds() {
	ResetCase();
	simConversionCompletes = false;
	ADCAdapterF4 adapter(&regs);
	adapter.SetTimeout(20);
	uint8 buffer[2] = { 0, 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// A blocking read stores a 12-bit result as two bytes, the low byte first.
void TestBlockingReadStoresTwelveBitResultLowByteFirst() {
	ResetCase();
	ADCAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };
	regs.DR = 0x0ABC;

	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(buffer[0] == 0xBC);
	EXPECT(buffer[1] == 0x0A);
}


// A blocking read stores an 8-bit result as one byte, the low byte of the result.
void TestBlockingReadStoresEightBitResult() {
	ResetCase();
	ResolutionAdapter adapter(&regs, ADCAdapterF4::Resolution::B8);
	uint8 buffer[1] = { 0 };
	regs.DR = 0x00C3;

	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::ok);
	EXPECT(buffer[0] == 0xC3);
}


// The interrupt path stores a 12-bit result the same way: two bytes, the low byte first. The simulator's software start sets the
// end-of-conversion flag, so the test calls the interrupt handler by hand.
void TestInterruptReadStoresTwelveBitResultLowByteFirst() {
	ResetCase();
	ADCAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };
	regs.DR = 0x0ABC;

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	adapter.IrqHandler();
	EXPECT(buffer[0] == 0xBC);
	EXPECT(buffer[1] == 0x0A);
}


// The interrupt path stores an 8-bit result as one byte.
void TestInterruptReadStoresEightBitResult() {
	ResetCase();
	ResolutionAdapter adapter(&regs, ADCAdapterF4::Resolution::B8);
	uint8 buffer[1] = { 0 };
	regs.DR = 0x00C3;

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::ok);
	adapter.IrqHandler();
	EXPECT(buffer[0] == 0xC3);
}


} // namespace


int main() {
	TestBlockingReadRefusesSizeBelowOneResult();
	TestAsyncReadRefusesSizeBelowOneResult();
	TestBlockingReadTimesOutWhenConversionNeverEnds();
	TestBlockingReadStoresTwelveBitResultLowByteFirst();
	TestBlockingReadStoresEightBitResult();
	TestInterruptReadStoresTwelveBitResultLowByteFirst();
	TestInterruptReadStoresEightBitResult();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all ADC checks passed\n");
	return 0;
}
