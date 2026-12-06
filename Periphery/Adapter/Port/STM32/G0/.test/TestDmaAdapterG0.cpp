#include <VHAL.h>
#include <Stm32G0DmaSim.h>
#include <Adapter/Port/STM32/G0/DMAAdapterG0.h>
#include <cstdint>
#include <cstdio>


// Host tests of the G0 DMA channel's Deinitialization(). The register model of DMA1 and its DMAMUX requests is in
// shim/Stm32G0DmaSim.h. The checks are: the channel is stopped before its own reset, the reset touches that channel alone and
// never the whole controller, the neighbour channel keeps its registers, the operations return noInit until SetParameters(),
// and the destructor turns off only an initialized channel.


namespace {


int failureCount = 0;

uint16 source[4] = { 1, 2, 3, 4 };
uint16 destination[4] = { 0, 0, 0, 0 };


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterG0.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	simDma1 = DMA_TypeDef();
	for (uint32 index = 0; index < 7; index++) {
		simDmamuxRequest[index] = LL_DMAMUX_REQ_MEM2MEM;
	}
	simDeInitChannels.clear();
	simDeInitCcrAtReset = 0;
	simControllerResets = 0;
}


// A probe reads the state that the port keeps, which the public API does not show.
class DmaProbe : public DMAAdapterG0 {
public:
	DmaProbe(DMA_TypeDef *dma, uint32 channel): DMAAdapterG0(dma, channel) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// Peripheral to memory, 16-bit items, on the ADC request.
DMAAdapterG0::Parameters ReceiveParameters() {
	DMAAdapterG0::Parameters params;
	params.peripheral = DMAAdapterG0::Peripheral::Adc1;
	params.direction = DMAAdapterG0::Direction::PeripheralToMemory;
	params.addressMode = DMAAdapterG0::AddressMode::FixedToIncrementing;
	params.dataWidth = DMAAdapterG0::DataWidth::B16;
	return params;
}


const uint32 ChannelInterruptMask = DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE;


// Deinitialization() stops channel 2, resets its registers, request and flags, and leaves channel 1 and the controller alone.
void TestDeinitializationResetsOnlyItsChannel() {
	ResetCase();
	DmaProbe channel(DMA1, 2);
	EXPECT(channel.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	EXPECT(channel.Start(source, destination, 4) == ResultStatus::ok);
	EXPECT_EQ(simDma1.CCR[1] & DMA_CCR_EN, DMA_CCR_EN);

	simDma1.CCR[0] = DMA_CCR_EN | DMA_CCR_TCIE;
	simDma1.CPAR[0] = 0x4000;
	simDmamuxRequest[0] = LL_DMAMUX_REQ_ADC1;
	simDma1.ISR = SimFlagBit(1, 1) | SimFlagBit(2, 1) | SimFlagBit(2, 3);
	simDeInitChannels.clear();

	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitChannels.size(), 1);
	EXPECT(simDeInitChannels.size() == 1 && simDeInitChannels[0] == LL_DMA_CHANNEL_2);
	EXPECT_EQ(simDeInitCcrAtReset & DMA_CCR_EN, 0);
	EXPECT_EQ(simDeInitCcrAtReset & ChannelInterruptMask, 0);
	EXPECT_EQ(simDma1.CCR[1], 0);
	EXPECT_EQ(simDma1.CMAR[1], 0);
	EXPECT_EQ(simDmamuxRequest[1], LL_DMAMUX_REQ_MEM2MEM);
	EXPECT_EQ(simDma1.ISR, SimFlagBit(1, 1));

	EXPECT_EQ(simDma1.CCR[0], DMA_CCR_EN | DMA_CCR_TCIE);
	EXPECT_EQ(simDma1.CPAR[0], 0x4000);
	EXPECT_EQ(simDmamuxRequest[0], LL_DMAMUX_REQ_ADC1);
	EXPECT_EQ(simControllerResets, 0);
	EXPECT(channel.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the channel keeps its transfer, and no reset runs.
void TestFailingBeforeHookLeavesChannelRunning() {
	ResetCase();
	DmaProbe channel(DMA1, 2);
	EXPECT(channel.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	EXPECT(channel.Start(source, destination, 4) == ResultStatus::ok);
	simDeInitChannels.clear();
	channel.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(channel.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitChannels.empty());
	EXPECT_EQ(simDma1.CCR[1] & DMA_CCR_EN, DMA_CCR_EN);
	EXPECT(channel.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs before the reset, and the after-hook runs once the channel is reset.
void TestHooksRunAroundTheReset() {
	ResetCase();
	DmaProbe channel(DMA1, 2);
	EXPECT(channel.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	simDeInitChannels.clear();
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	channel.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitChannels.size();
		return ResultStatus::ok;
	};
	channel.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitChannels.size();
		return ResultStatus::ok;
	};

	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// After the call, Start, Stop and GetStatus return noInit and touch no register. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	DmaProbe channel(DMA1, 3);
	EXPECT(channel.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	simDeInitChannels.clear();

	EXPECT(channel.Start(source, destination, 4) == ResultStatus::noInit);
	EXPECT(channel.Stop() == ResultStatus::noInit);
	EXPECT(channel.GetStatus() == ResultStatus::noInit);
	EXPECT_EQ(simDma1.CCR[2], 0);
	EXPECT_EQ(simDma1.CNDTR[2], 0);
	EXPECT(simDeInitChannels.empty());

	EXPECT(channel.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	EXPECT(channel.Start(source, destination, 4) == ResultStatus::ok);
	EXPECT(channel.GetStatus() == ResultStatus::busy);
	EXPECT_EQ(simDma1.CCR[2] & DMA_CCR_EN, DMA_CCR_EN);
}


// A channel that is not on the chip is refused, nothing is reset, and its state does not change.
void TestChannelNotOnTheChipIsRefused() {
	ResetCase();
	DmaProbe channel(DMA1, 8);
	simDeInitChannels.clear();

	EXPECT(channel.Deinitialization() == ResultStatus::invalidParameter);
	EXPECT(simDeInitChannels.empty());
	EXPECT(channel.State() == IAdapter::PeripheryState::notInitialized);
}


// The destructor turns off only a channel that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedChannel() {
	ResetCase();
	{
		DMAAdapterG0 neverInitialized(DMA1, 2);
	}
	EXPECT(simDeInitChannels.empty());

	{
		DMAAdapterG0 initialized(DMA1, 2);
		EXPECT(initialized.SetParameters(ReceiveParameters()) == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitChannels.size(), 1);

	{
		DMAAdapterG0 deinitialized(DMA1, 2);
		EXPECT(deinitialized.SetParameters(ReceiveParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitChannels.size(), 2);
}


} // namespace


int main() {
	TestDeinitializationResetsOnlyItsChannel();
	TestFailingBeforeHookLeavesChannelRunning();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestChannelNotOnTheChipIsRefused();
	TestDestructorTurnsOffOnlyAnInitializedChannel();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 DMA checks passed\n");
	return 0;
}
