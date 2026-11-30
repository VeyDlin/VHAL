#include <VHAL.h>
#include <SimOtgFsController.h>
#include <cstdio>
#include <vector>


// Self-tests of the OTG FS register model. The register sequences are written by hand, as the port writes them, and each case checks
// the answers of the model and the rule errors it counts. The port is not involved: these cases pin the model that the port's tests
// rely on.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestOtgFsSim.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestOtgFsSim.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


constexpr uint32 Base = SimOtgFsController::RegisterBase;


constexpr uint32 InCtl(uint32 n) {
	return SimOtgFsRegister::InBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
}


constexpr uint32 InInt(uint32 n) {
	return SimOtgFsRegister::InBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int;
}


constexpr uint32 InTsiz(uint32 n) {
	return SimOtgFsRegister::InBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz;
}


constexpr uint32 OutCtl(uint32 n) {
	return SimOtgFsRegister::OutBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
}


constexpr uint32 OutInt(uint32 n) {
	return SimOtgFsRegister::OutBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int;
}


constexpr uint32 OutTsiz(uint32 n) {
	return SimOtgFsRegister::OutBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Tsiz;
}


constexpr uint32 Bulk = 0x2U << SimOtgFsBit::EpTypeShift;


// Sets FDMOD and reads the core until the device mode takes effect, 25 ms of the tick later.
void StartDeviceMode(SimOtgFsController& sim) {
	sim.Reset();
	sim.WriteRegister(SimOtgFsRegister::Gusbcfg, SimOtgFsBit::GusbcfgFdmod);
	for (uint32 i = 0; i < SimOtgFsController::DeviceModeDelayMs; i++) {
		sim.ReadRegister(SimOtgFsRegister::Gintsts);
	}

	// The receive FIFO size the port sets at initialization (the core's pushes need it).
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
}


// The words of a packet of bytes, little-endian, padded to a whole word.
std::vector<uint32> WordsOf(const std::vector<uint8>& bytes) {
	std::vector<uint32> words((bytes.size() + 3) / 4, 0);
	for (std::size_t i = 0; i < bytes.size(); i++) {
		words[i / 4] |= static_cast<uint32>(bytes[i]) << (8 * (i % 4));
	}
	return words;
}


// Reads one receive FIFO entry: the status pop, then the data words of a data entry.
uint32 PopEntry(SimOtgFsController& sim, std::vector<uint8>* data) {
	const uint32 status = sim.ReadRegister(SimOtgFsRegister::Grxstsp);
	const uint32 byteCount = (status >> 4) & 0x7FFU;
	const uint32 pktsts = (status >> 17) & 0xFU;
	if (data != nullptr) {
		data->clear();
		for (uint32 i = 0; i < (byteCount + 3) / 4; i++) {
			const uint32 word = sim.ReadFifo(SimOtgFsRegister::FifoBase);
			for (uint32 b = 0; b < 4 && data->size() < byteCount; b++) {
				data->push_back(static_cast<uint8>(word >> (8 * b)));
			}
		}
	}
	return pktsts;
}


void TestDeviceModeTakesEffectAfter25Ms() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	System::tickLow = 1000;
	sim.WriteRegister(SimOtgFsRegister::Gusbcfg, SimOtgFsBit::GusbcfgFdmod);
	uint32 reads = 0;
	while (sim.ReadRegister(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsCmod) {
		reads++;
		if (reads > 100) {
			break;
		}
	}
	EXPECT_EQ(reads + 1, SimOtgFsController::DeviceModeDelayMs);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestDeviceRegisterBeforeDeviceModeIsAnError() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	sim.ReadRegister(SimOtgFsRegister::Dcfg);
	EXPECT_EQ(sim.errorCount, 1);
	sim.Reset();
	sim.WriteRegister(SimOtgFsRegister::Gusbcfg, SimOtgFsBit::GusbcfgFdmod);
	sim.WriteRegister(SimOtgFsRegister::Dcfg, 0x3);
	EXPECT_EQ(sim.errorCount, 1);
}


void TestCoreResetPollsCsrstThenAhbIdle() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	sim.Reset();
	sim.WriteRegister(SimOtgFsRegister::Grstctl, SimOtgFsBit::GrstctlCsrst);
	EXPECT(sim.ReadRegister(SimOtgFsRegister::Grstctl) & SimOtgFsBit::GrstctlCsrst);
	EXPECT(sim.ReadRegister(SimOtgFsRegister::Grstctl) & SimOtgFsBit::GrstctlCsrst);
	const uint32 idle = sim.ReadRegister(SimOtgFsRegister::Grstctl);
	EXPECT((idle & SimOtgFsBit::GrstctlCsrst) == 0);
	EXPECT(idle & SimOtgFsBit::GrstctlAhbidl);

	sim.Reset();
	sim.ahbIdleStuck = true;
	sim.WriteRegister(SimOtgFsRegister::Grstctl, SimOtgFsBit::GrstctlCsrst);
	for (uint32 i = 0; i < 4; i++) {
		sim.ReadRegister(SimOtgFsRegister::Grstctl);
	}
	EXPECT((sim.Peek(SimOtgFsRegister::Grstctl) & SimOtgFsBit::GrstctlAhbidl) == 0);
}


void TestInTransferTakesThePacketFromTheFifo() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(SimOtgFsRegister::Dieptxf0, (16U << 16) | 64U);
	sim.WriteRegister(InTsiz(0), 8U | (1U << SimOtgFsBit::TsizPktcntShift));
	sim.WriteRegister(InCtl(0), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | 64U);
	const std::vector<uint8> bytes = {1, 2, 3, 4, 5, 6, 7, 8};
	for (uint32 word : WordsOf(bytes)) {
		sim.WriteFifo(SimOtgFsRegister::FifoBase, word);
	}
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	EXPECT(sim.hostReceived[0] == bytes);
	EXPECT(sim.Peek(InInt(0)) & SimOtgFsBit::IntXfrc);
	EXPECT((sim.Peek(InCtl(0)) & SimOtgFsBit::EpEpena) == 0);
	EXPECT_EQ(sim.Peek(InTsiz(0)) & SimOtgFsBit::TsizXfrsizMask, 0);
	EXPECT_EQ((sim.Peek(InTsiz(0)) >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask, 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestInTokenShortOfTheFifoIsAnError() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(SimOtgFsRegister::Dieptxf0, (16U << 16) | 64U);
	sim.WriteRegister(InTsiz(0), 8U | (1U << SimOtgFsBit::TsizPktcntShift));
	sim.WriteRegister(InCtl(0), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | 64U);
	sim.WriteFifo(SimOtgFsRegister::FifoBase, 0x01020304);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Nak);
	EXPECT_EQ(sim.errorCount, 1);
}


void TestOutTwoPacketsCompleteTheTransfer() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(OutTsiz(1), 128U | (2U << SimOtgFsBit::TsizPktcntShift));
	sim.WriteRegister(OutCtl(1), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | Bulk | 64U);
	std::vector<uint8> first(64, 0xA1);
	std::vector<uint8> second(64, 0xB2);
	EXPECT(sim.HostOut(1, first) == SimOtgHandshake::Ack);
	EXPECT(sim.HostOut(1, second) == SimOtgHandshake::Ack);

	std::vector<uint8> received;
	EXPECT_EQ(PopEntry(sim, &received), SimOtgFsPktsts::OutData);
	EXPECT(received == first);
	EXPECT_EQ(PopEntry(sim, &received), SimOtgFsPktsts::OutData);
	EXPECT(received == second);
	EXPECT_EQ(PopEntry(sim, nullptr), SimOtgFsPktsts::OutComplete);

	EXPECT(sim.Peek(OutInt(1)) & SimOtgFsBit::IntXfrc);
	EXPECT((sim.Peek(OutCtl(1)) & SimOtgFsBit::EpEpena) == 0);
	EXPECT(sim.HostOut(1, first) == SimOtgHandshake::Nak);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestOutPacketLongerThanMaxPacketIsAnError() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(OutTsiz(1), 128U | (2U << SimOtgFsBit::TsizPktcntShift));
	sim.WriteRegister(OutCtl(1), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | Bulk | 64U);
	std::vector<uint8> tooLong(65, 0);
	EXPECT(sim.HostOut(1, tooLong) == SimOtgHandshake::Nak);
	EXPECT_EQ(sim.errorCount, 1);
}


void TestEpdisNeedsAnEnabledEndpoint() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(InCtl(1), SimOtgFsBit::EpUsbaep | SimOtgFsBit::EpEpdis | 64U);
	EXPECT_EQ(sim.errorCount, 1);
	EXPECT((sim.Peek(InCtl(1)) & SimOtgFsBit::EpEpdis) == 0);
}


void TestInDisableCompletesAtTheNextToken() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(InTsiz(1), 64U | (1U << SimOtgFsBit::TsizPktcntShift));
	sim.WriteRegister(InCtl(1), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | Bulk | 64U);
	sim.WriteRegister(InCtl(1), SimOtgFsBit::EpEpena | SimOtgFsBit::EpUsbaep | SimOtgFsBit::EpEpdis | Bulk | 64U);
	EXPECT(sim.Peek(InCtl(1)) & SimOtgFsBit::EpEpdis);
	EXPECT(sim.Peek(InCtl(1)) & SimOtgFsBit::EpEpena);
	EXPECT((sim.Peek(InInt(1)) & SimOtgFsBit::IntEpdisd) == 0);
	EXPECT(sim.HostIn(1) == SimOtgHandshake::None);
	EXPECT((sim.Peek(InCtl(1)) & (SimOtgFsBit::EpEpena | SimOtgFsBit::EpEpdis)) == 0);
	EXPECT(sim.Peek(InInt(1)) & SimOtgFsBit::IntEpdisd);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestOutDisableNeedsGlobalNak() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(OutCtl(2), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | Bulk | 64U);
	sim.WriteRegister(OutCtl(2), SimOtgFsBit::EpEpena | SimOtgFsBit::EpUsbaep | SimOtgFsBit::EpEpdis | Bulk | 64U);
	EXPECT_EQ(sim.errorCount, 1);

	sim.Reset();
	StartDeviceMode(sim);
	sim.WriteRegister(OutCtl(2), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | Bulk | 64U);
	sim.WriteRegister(SimOtgFsRegister::Dctl, SimOtgFsBit::DctlSgonak);
	EXPECT(sim.Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlGonsts);
	sim.HostGlobalNakEffective();
	sim.WriteRegister(OutCtl(2), SimOtgFsBit::EpEpena | SimOtgFsBit::EpUsbaep | SimOtgFsBit::EpEpdis | Bulk | 64U);
	EXPECT_EQ(sim.errorCount, 0);
	EXPECT(sim.HostOut(2, std::span<const uint8>{}) == SimOtgHandshake::None);
	EXPECT(sim.Peek(OutInt(2)) & SimOtgFsBit::IntEpdisd);
	EXPECT((sim.Peek(OutCtl(2)) & SimOtgFsBit::EpEpena) == 0);
}


void TestSetupRewritesStupcntAndSecondFourthIsB2bstup() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(OutTsiz(0), 24U | (3U << SimOtgFsBit::TsizStupcntShift));
	sim.WriteRegister(OutCtl(0), SimOtgFsBit::EpEpena | SimOtgFsBit::EpUsbaep | 64U);
	const std::array<uint8, 8> setup = {0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00};
	for (uint32 i = 0; i < 3; i++) {
		EXPECT(sim.HostSetup(setup) == SimOtgHandshake::Ack);
		std::vector<uint8> received;
		EXPECT_EQ(PopEntry(sim, &received), SimOtgFsPktsts::SetupData);
		EXPECT(received.size() == 8 && received[1] == 0x06);
		EXPECT_EQ(PopEntry(sim, nullptr), SimOtgFsPktsts::SetupComplete);
	}
	EXPECT_EQ((sim.Peek(OutTsiz(0)) >> SimOtgFsBit::TsizStupcntShift) & SimOtgFsBit::TsizStupcntMask, 0);
	EXPECT((sim.Peek(OutInt(0)) & SimOtgFsBit::IntB2bstup) == 0);
	EXPECT(sim.HostSetup(setup) == SimOtgHandshake::Ack);
	EXPECT(sim.Peek(OutInt(0)) & SimOtgFsBit::IntB2bstup);
	EXPECT(sim.Peek(OutInt(0)) & SimOtgFsBit::IntStup);
	std::vector<uint8> fourth;
	PopEntry(sim, &fourth);
	PopEntry(sim, nullptr);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Control OUT" (RM 44545): a SETUP is received irrespective of EPENA and NAK, so it is in the receive FIFO with its completion.
void TestSetupIsReceivedWhileEp0OutIsDisabled() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	const std::array<uint8, 8> setup = {0, 0, 0, 0, 0, 0, 0, 0};
	EXPECT(sim.HostSetup(setup) == SimOtgHandshake::Ack);
	EXPECT((sim.Peek(SimOtgFsRegister::Gintsts) & SimOtgFsBit::GintstsRxflvl) != 0);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestSuspendRaisesNoStartOfFrame() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	EXPECT(sim.HostSof());
	const uint32 frame = (sim.Peek(SimOtgFsRegister::Dsts) >> SimOtgFsBit::DstsFnsofShift) & 0x3FFFU;
	sim.HostSuspend();
	EXPECT(sim.Peek(SimOtgFsRegister::Dsts) & SimOtgFsBit::DstsSuspsts);
	EXPECT(!sim.HostSof());
	EXPECT(!sim.HostSof());
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Dsts) >> SimOtgFsBit::DstsFnsofShift) & 0x3FFFU, frame);
	sim.HostResume();
	EXPECT(sim.HostSof());
	EXPECT_EQ((sim.Peek(SimOtgFsRegister::Dsts) >> SimOtgFsBit::DstsFnsofShift) & 0x3FFFU, frame + 1);
	EXPECT_EQ(sim.errorCount, 0);
}


void TestRemoteWakeupWindow() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.HostSuspend();
	sim.WriteRegister(SimOtgFsRegister::Dctl, SimOtgFsBit::DctlRwusig);
	EXPECT_EQ(sim.errorCount, 1);
	sim.WriteRegister(SimOtgFsRegister::Dctl, 0);

	sim.Reset();
	StartDeviceMode(sim);
	sim.HostSuspend();
	System::tickLow = System::tickLow + 10;
	sim.WriteRegister(SimOtgFsRegister::Dctl, SimOtgFsBit::DctlRwusig);
	System::tickLow = System::tickLow + 10;
	sim.WriteRegister(SimOtgFsRegister::Dctl, 0);
	EXPECT_EQ(sim.errorCount, 0);

	sim.Reset();
	StartDeviceMode(sim);
	sim.HostSuspend();
	System::tickLow = System::tickLow + 10;
	sim.WriteRegister(SimOtgFsRegister::Dctl, SimOtgFsBit::DctlRwusig);
	System::tickLow = System::tickLow + 20;
	sim.WriteRegister(SimOtgFsRegister::Dctl, 0);
	EXPECT_EQ(sim.errorCount, 1);
}


void TestStalledEndpointAnswersStall() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(InCtl(2), SimOtgFsBit::EpEpena | SimOtgFsBit::EpUsbaep | SimOtgFsBit::EpStall | 64U);
	EXPECT(sim.HostIn(2) == SimOtgHandshake::Stall);
	sim.WriteRegister(InCtl(2), SimOtgFsBit::EpUsbaep | 64U);
	EXPECT(sim.HostIn(2) == SimOtgHandshake::Nak);
}


void TestTxFifoOverlapIsAnError() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grxfsiz, 64);
	sim.WriteRegister(SimOtgFsRegister::Dieptxf1, (8U << 16) | 32U);
	EXPECT_EQ(sim.errorCount, 1);
	sim.WriteRegister(SimOtgFsRegister::Dieptxf1, (16U << 16) | 64U);
	sim.WriteRegister(SimOtgFsRegister::Dieptxf1 + 4, (8U << 16) | 70U);
	EXPECT_EQ(sim.errorCount, 2);
}


void TestInterruptLineFollowsTheMask() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Gahbcfg, SimOtgFsBit::GahbcfgGint);
	sim.WriteRegister(SimOtgFsRegister::Gintmsk, SimOtgFsBit::GintstsUsbrst);
	EXPECT(!sim.InterruptPending());
	sim.HostBusReset();
	EXPECT(sim.InterruptPending());
	sim.WriteRegister(SimOtgFsRegister::Gintsts, SimOtgFsBit::GintstsUsbrst);
	EXPECT(!sim.InterruptPending());
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, "Endpoint initialization on SetAddress command": the address is latched from DCFG.DAD at the status stage, and a later write of
// DCFG.DAD is not applied until the next one.
void TestAddressLatchesAtStatusAndIgnoresLaterDadWrites() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Dcfg, 9U << 4);
	EXPECT_EQ(sim.MatchedAddress(), 0);
	sim.WriteRegister(InTsiz(0), 1U << SimOtgFsBit::TsizPktcntShift);
	sim.WriteRegister(InCtl(0), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | 64U);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	EXPECT_EQ(sim.MatchedAddress(), 9);
	sim.WriteRegister(SimOtgFsRegister::Dcfg, 5U << 4);
	EXPECT_EQ(sim.MatchedAddress(), 9);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, DCTL.SDIS: with the soft disconnect set the core is not on the bus, so the host's tokens get no answer.
void TestSoftDisconnectAnswersNoToken() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(InTsiz(0), 1U << SimOtgFsBit::TsizPktcntShift);
	sim.WriteRegister(InCtl(0), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | 64U);
	sim.WriteRegister(SimOtgFsRegister::Dctl, SimOtgFsBit::DctlSdis);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::None);
	sim.WriteRegister(SimOtgFsRegister::Dctl, 0);
	EXPECT(sim.HostIn(0) == SimOtgHandshake::Ack);
	EXPECT_EQ(sim.errorCount, 0);
}


// RM0383, TXFFLSH: the FIFO of an enabled endpoint is not flushed; the transfer-stop sequence flushes after EPDISD.
void TestFlushOfAnEnabledEndpointIsAnError() {
	SimOtgFsController& sim = SimOtgFsController::Current();
	StartDeviceMode(sim);
	sim.WriteRegister(InTsiz(1), 1U << SimOtgFsBit::TsizPktcntShift);
	sim.WriteRegister(InCtl(1), SimOtgFsBit::EpEpena | SimOtgFsBit::EpCnak | SimOtgFsBit::EpUsbaep | 64U);
	sim.WriteRegister(SimOtgFsRegister::Grstctl, SimOtgFsBit::GrstctlTxfflsh | (1U << 6));
	EXPECT_EQ(sim.errorCount, 1);
	sim.Reset();
	StartDeviceMode(sim);
	sim.WriteRegister(SimOtgFsRegister::Grstctl, SimOtgFsBit::GrstctlTxfflsh | (1U << 6));
	EXPECT_EQ(sim.errorCount, 0);
}


void RunCase(void (*testCase)(), const char* name) {
	const int before = failureCount;
	testCase();
	if (failureCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestDeviceModeTakesEffectAfter25Ms, "TestDeviceModeTakesEffectAfter25Ms");
	RunCase(TestDeviceRegisterBeforeDeviceModeIsAnError, "TestDeviceRegisterBeforeDeviceModeIsAnError");
	RunCase(TestCoreResetPollsCsrstThenAhbIdle, "TestCoreResetPollsCsrstThenAhbIdle");
	RunCase(TestInTransferTakesThePacketFromTheFifo, "TestInTransferTakesThePacketFromTheFifo");
	RunCase(TestInTokenShortOfTheFifoIsAnError, "TestInTokenShortOfTheFifoIsAnError");
	RunCase(TestOutTwoPacketsCompleteTheTransfer, "TestOutTwoPacketsCompleteTheTransfer");
	RunCase(TestOutPacketLongerThanMaxPacketIsAnError, "TestOutPacketLongerThanMaxPacketIsAnError");
	RunCase(TestEpdisNeedsAnEnabledEndpoint, "TestEpdisNeedsAnEnabledEndpoint");
	RunCase(TestInDisableCompletesAtTheNextToken, "TestInDisableCompletesAtTheNextToken");
	RunCase(TestOutDisableNeedsGlobalNak, "TestOutDisableNeedsGlobalNak");
	RunCase(TestSetupRewritesStupcntAndSecondFourthIsB2bstup, "TestSetupRewritesStupcntAndSecondFourthIsB2bstup");
	RunCase(TestSetupIsReceivedWhileEp0OutIsDisabled, "TestSetupIsReceivedWhileEp0OutIsDisabled");
	RunCase(TestSuspendRaisesNoStartOfFrame, "TestSuspendRaisesNoStartOfFrame");
	RunCase(TestRemoteWakeupWindow, "TestRemoteWakeupWindow");
	RunCase(TestStalledEndpointAnswersStall, "TestStalledEndpointAnswersStall");
	RunCase(TestTxFifoOverlapIsAnError, "TestTxFifoOverlapIsAnError");
	RunCase(TestInterruptLineFollowsTheMask, "TestInterruptLineFollowsTheMask");
	RunCase(TestAddressLatchesAtStatusAndIgnoresLaterDadWrites, "TestAddressLatchesAtStatusAndIgnoresLaterDadWrites");
	RunCase(TestSoftDisconnectAnswersNoToken, "TestSoftDisconnectAnswersNoToken");
	RunCase(TestFlushOfAnEnabledEndpointIsAnError, "TestFlushOfAnEnabledEndpointIsAnError");
	return failureCount == 0 ? 0 : 1;
}
