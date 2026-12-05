#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include "FakeRegisterBus.h"
#include "SimCheck.h"
#include <VhalSystem.h>
#include <array>
#include <cstdio>
#include <span>


// The interpreter of section 6.1 over the fake bus. Expected values and transaction counts are hand-computed from the row format
// and the fake's memory. The ten ops, the failure index and pair, the op mask, the image slot and run, and the malformed streams.


struct ClockBus : FakeRegisterBus {
	uint32 advanceOnReadMs = 0;


	ResultStatus ReadRegs(RegisterRef where, std::span<uint8> in) {
		ResultStatus status = FakeRegisterBus::ReadRegs(where, in);
		if (advanceOnReadMs != 0) {
			VhalSim::AdvanceMs(advanceOnReadMs);
		}
		return status;
	}
};


struct StuckReadBus : FakeRegisterBus {
	ResultStatus ReadRegs(RegisterRef where, std::span<uint8> in) {
		for (std::size_t index = 0; index < in.size(); index++) {
			in[index] = 0;
		}
		log.push_back(FakeRegisterTransaction{ true, where, std::vector<uint8>() });
		return ResultStatus::ok;
	}
};


struct MatchAfterBus : FakeRegisterBus {
	uint8 matchValue = 0x01;
	int readsBeforeMatch = 2;
	int reads = 0;


	ResultStatus ReadRegs(RegisterRef where, std::span<uint8> in) {
		if (reads++ >= readsBeforeMatch) {
			memory[where.address] = matchValue;
		}
		return FakeRegisterBus::ReadRegs(where, in);
	}
};


void TestWrite() {
	FakeRegisterBus bus;
	constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
		.Write(0x10, 0x5A)
		.Build();

	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == 1);
	SimCheck(failure.pair == 0);
	SimCheck(bus.memory[0x10] == 0x5A);
	SimCheck(bus.log.size() == 1);
}


void TestWriteVerified() {
	FakeRegisterBus bus;
	constexpr RegisterScript<8> Script = RawScript<0x68, 8, 8>()
		.WriteVerified(0x11, 0x02, 0xFF)
		.Build();
	RegisterFailure ok = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(ok.status == ResultStatus::ok);
	SimCheck(bus.memory[0x11] == 0x02);

	StuckReadBus stuck;
	RegisterFailure mismatch = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(stuck), RegisterImageView{});
	SimCheck(mismatch.status == ResultStatus::writeError);
	SimCheck(mismatch.index == 0);
}


void TestExpect() {
	FakeRegisterBus bus;
	bus.memory[0x12] = 0x03;
	constexpr RegisterScript<8> Script = RawScript<0x68, 8, 8>()
		.Expect(0x12, 0x03, 0xFF)
		.Build();

	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	bus.memory[0x12] = 0x04;
	RegisterFailure mismatch = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(mismatch.status == ResultStatus::notRecognized);
	SimCheck(mismatch.index == 0);
}


void TestModify() {
	FakeRegisterBus bus;
	bus.memory[0x13] = 0xA8;
	constexpr RegisterScript<8> Script = RawScript<0x68, 8, 8>()
		.Modify(0x13, 0x07, 0x05)
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(bus.memory[0x13] == 0xAD);

	bus.memory[0x13] = 0xA8;
	std::size_t writes = bus.log.size();
	constexpr RegisterScript<8> Bad = RawScript<0x68, 8, 8>()
		.Modify(0x13, 0x07, 0x08)
		.Build();
	RegisterFailure invalid = RunScript<OpsOf(Bad), UsesImageOf(Bad)>(Bad.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(invalid.status == ResultStatus::invalidParameter);
	SimCheck(bus.memory[0x13] == 0xA8);
	SimCheck(bus.log.size() == writes);
}


void TestDelay() {
	VhalSim::SetMs(0);
	FakeRegisterBus bus;
	constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
		.Delay(25)
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(VhalSim::clockMs == 25);
}


void TestPoll() {
	VhalSim::SetMs(0);
	ClockBus timeoutBus;
	timeoutBus.advanceOnReadMs = 1;
	constexpr RegisterScript<10> TimeoutScript = RawScript<0x68, 8, 8>()
		.Poll(0x1B, 0x01, 0x01, 5)
		.Build();
	RegisterFailure timeout = RunScript<OpsOf(TimeoutScript), UsesImageOf(TimeoutScript)>(TimeoutScript.Bytes(), RefOf(timeoutBus), RegisterImageView{});
	SimCheck(timeout.status == ResultStatus::timeout);
	SimCheck(timeout.index == 0);
	SimCheck(!timeoutBus.log.empty());

	MatchAfterBus matchBus;
	constexpr RegisterScript<10> MatchScript = RawScript<0x68, 8, 8>()
		.Poll(0x1B, 0x01, 0x01, 5)
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(MatchScript), UsesImageOf(MatchScript)>(MatchScript.Bytes(), RefOf(matchBus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(matchBus.log.size() == 3);

	VhalSim::SetMs(0);
	FakeRegisterBus intervalBus;
	constexpr RegisterScript<12> IntervalScript = RawScript<0x68, 8, 8>()
		.PollEvery(0x1B, 0x01, 0x01, 2, 1000)
		.Build();
	RegisterFailure interval = RunScript<OpsOf(IntervalScript), UsesImageOf(IntervalScript)>(IntervalScript.Bytes(), RefOf(intervalBus), RegisterImageView{});
	SimCheck(interval.status == ResultStatus::timeout);
	SimCheck(VhalSim::clockMs >= 3);
}


void TestBurstReadSpan() {
	FakeRegisterBus bus;
	bus.memory[0x15] = 0x11;
	bus.memory[0x16] = 0x22;
	bus.memory[0x17] = 0x33;
	constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
		.BurstRead(0x15, 3)
		.Build();
	std::array<uint8, 3> buffer{};
	RegisterImageView view{};
	view.buffer = buffer;

	RegisterFailure spanRead = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), view);
	SimCheck(spanRead.status == ResultStatus::ok);
	SimCheck(buffer[0] == 0x11 && buffer[1] == 0x22 && buffer[2] == 0x33);

	std::array<uint8, 2> shortBuffer{};
	RegisterImageView shortView{};
	shortView.buffer = shortBuffer;
	RegisterFailure tooSmall = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), shortView);
	SimCheck(tooSmall.status == ResultStatus::invalidParameter);
}


void TestBurstReadRun() {
	constexpr auto Accel = RegisterDescriptor<uint8>(0x68, 0x3B).ReadWrite();
	constexpr auto AccelX = RegisterDescriptor<uint16>(0x68, 0x3C).ReadWrite();
	using Image = RegisterImage<Accel, AccelX>;
	constexpr RegisterScript<8> Script = ScriptBuilder<0x68, RegisterTable::Holding>()
		.BurstReadToRun<Accel>(3, 0)
		.Build();

	FakeRegisterBus bus;
	bus.memory[0x3B] = 0x01;
	bus.memory[0x3C] = 0x02;
	bus.memory[0x3D] = 0x03;
	Image image{};
	std::array<uint8, 4> scratch{};
	RegisterImageView view = image.View(scratch);

	RegisterFailure runRead = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), view);
	SimCheck(runRead.status == ResultStatus::ok);
	SimCheck(image.Get<Accel>() == 0x01);
	SimCheck(image.Get<AccelX>() == 0x0203);
}


void TestBurstWrite() {
	FakeRegisterBus bus;
	constexpr std::array<uint8, 3> bytes{ 0x01, 0x02, 0x03 };
	constexpr RegisterScript<10> Script = RawScript<0x68, 8, 8>()
		.BurstWrite(0x20, bytes.data(), 3)
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(bus.memory[0x20] == 0x01 && bus.memory[0x21] == 0x02 && bus.memory[0x22] == 0x03);
}


void TestBank() {
	FakeRegisterBus bus;
	constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
		.Bank(0x7F, 0x01)
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(bus.memory[0x7F] == 0x01);
}


void TestWriteList() {
	FakeRegisterBus bus;
	constexpr RegisterScript<10> Script = RawScript<0x68, 8, 8>()
		.WriteList({ { 0x18, 0x06 }, { 0x19, 0x07 } })
		.Build();
	RegisterFailure outcome = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(outcome.status == ResultStatus::ok);
	SimCheck(bus.memory[0x18] == 0x06 && bus.memory[0x19] == 0x07);
	SimCheck(bus.log.size() == 2);

	FakeRegisterBus failing;
	failing.failAfterWrites = 1;
	RegisterFailure pairFailure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(failing), RegisterImageView{});
	SimCheck(pairFailure.status == ResultStatus::busy);
	SimCheck(pairFailure.index == 0);
	SimCheck(pairFailure.pair == 1);
}


void TestSlotWrite() {
	constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
	using Image = RegisterImage<Config>;
	constexpr RegisterScript<7> Script = ScriptBuilder<0x68, RegisterTable::Holding>()
		.WriteFromSlot<Config>(0)
		.Build();
	static_assert(UsesImageOf(Script));

	Image image{};
	SimCheck(image.Set<Config>(0x5A) == ResultStatus::ok);
	FakeRegisterBus bus;
	RegisterImageView view = image.View();
	RegisterFailure slotWrite = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), view);
	SimCheck(slotWrite.status == ResultStatus::ok);
	SimCheck(bus.memory[0x1A] == 0x5A);
}


void TestFailureIndex() {
	FakeRegisterBus bus;
	bus.failAfterWrites = 1;
	constexpr RegisterScript<13> Script = RawScript<0x68, 8, 8>()
		.Write(0x10, 0x01)
		.Write(0x11, 0x02)
		.Write(0x12, 0x03)
		.Build();
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(failure.status == ResultStatus::busy);
	SimCheck(failure.index == 1);
	SimCheck(failure.pair == 0);
}


void TestOpMask() {
	FakeRegisterBus bus;
	constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
		.Write(0x10, 0x01)
		.Build();
	RegisterFailure unsupported = RunScript<0, false>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(unsupported.status == ResultStatus::notSupported);
	SimCheck(unsupported.index == 0);
	SimCheck(bus.log.empty());
}


void TestMalformed() {
	FakeRegisterBus bus;
	constexpr std::array<uint8, 3> shortHead{ 0x68, 0x00, 0x00 };
	RegisterFailure shortFailure = RunScript<1, false>(std::span<const uint8>(shortHead.data(), shortHead.size()), RefOf(bus), RegisterImageView{});
	SimCheck(shortFailure.status == ResultStatus::invalidParameter);

	constexpr std::array<uint8, 7> wrongLength{ 0x68, 0x00, 0x04, 0x00, 0x00, 0x10, 0x01 };
	RegisterFailure lengthFailure = RunScript<1, false>(std::span<const uint8>(wrongLength.data(), wrongLength.size()), RefOf(bus), RegisterImageView{});
	SimCheck(lengthFailure.status == ResultStatus::invalidParameter);

	constexpr std::array<uint8, 6> truncated{ 0x68, 0x00, 0x02, 0x00, 0x00, 0x10 };
	RegisterFailure truncatedFailure = RunScript<1, false>(std::span<const uint8>(truncated.data(), truncated.size()), RefOf(bus), RegisterImageView{});
	SimCheck(truncatedFailure.status == ResultStatus::invalidData);
}


void TestFullScript() {
	VhalSim::SetMs(0);
	FakeRegisterBus bus;
	bus.memory[0x12] = 0x03;
	bus.memory[0x13] = 0xA8;
	bus.memory[0x14] = 0x01;
	bus.memory[0x15] = 0x11;
	bus.memory[0x16] = 0x22;
	constexpr std::array<uint8, 2> burstBytes{ 0xAA, 0x55 };
	constexpr RegisterScript<45> Full = RawScript<0x68, 8, 8>()
		.Write(0x10, 0x01)
		.WriteVerified(0x11, 0x02, 0xFF)
		.Expect(0x12, 0x03, 0xFF)
		.Modify(0x13, 0x07, 0x05)
		.Delay(1)
		.Poll(0x14, 0x01, 0x01, 5)
		.BurstRead(0x15, 2)
		.BurstWrite(0x17, burstBytes.data(), 2)
		.Bank(0x7F, 0x01)
		.WriteList({ { 0x18, 0x06 }, { 0x19, 0x07 } })
		.Build();
	static_assert(OpsOf(Full) == 0x3FF);
	static_assert(!UsesImageOf(Full));

	std::array<uint8, 2> buffer{};
	RegisterImageView view{};
	view.buffer = buffer;
	RegisterFailure failure = RunScript<OpsOf(Full), UsesImageOf(Full)>(Full.Bytes(), RefOf(bus), view);
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == 10);
	SimCheck(bus.memory[0x10] == 0x01);
	SimCheck(bus.memory[0x11] == 0x02);
	SimCheck(bus.memory[0x13] == 0xAD);
	SimCheck(buffer[0] == 0x11 && buffer[1] == 0x22);
	SimCheck(bus.memory[0x17] == 0xAA && bus.memory[0x18] == 0x06);
	SimCheck(bus.memory[0x19] == 0x07);
	SimCheck(bus.memory[0x7F] == 0x01);
}


int main() {
	TestWrite();
	TestWriteVerified();
	TestExpect();
	TestModify();
	TestDelay();
	TestPoll();
	TestBurstReadSpan();
	TestBurstReadRun();
	TestBurstWrite();
	TestBank();
	TestWriteList();
	TestSlotWrite();
	TestFailureIndex();
	TestOpMask();
	TestMalformed();
	TestFullScript();

	if (simFailures != 0) {
		std::printf("TestRegisterScriptRun: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestRegisterScriptRun: every check holds\n");
	return 0;
}
