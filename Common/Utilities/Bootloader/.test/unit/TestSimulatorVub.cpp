#include "Harness.h"
#include <TestRunner.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/TestKit/Loopback.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>
#include "../VubSimulator.h"

using namespace Harness;
using namespace VubBootloader;


// The simulator's device stack, the one main.cpp runs over stdio, here over an in-process line. A requester (the C++ host) talks to
// the device stack through the line, and the device's core is the simulator's adapter with a plain FLASH loader emplaced in it. The
// test is the only TEST_CASE of the binary: the adapter takes one loader per process.

using VubStreamEnd = VUB::StreamEnd<128, 512>;
using VubLine = VUB::StreamLine<128, 512>;
using SimulatorStack = VubSimulatorDevice::Stack<VubStreamEnd>;

constexpr std::size_t PayloadBytes = 96;

inline uint32 requesterNowUs = 0;
inline uint32 clockMs = 0;


inline uint32 RequesterClockUs() {
	return requesterNowUs;
}


inline void RequesterReceive(const VUB::Meta&, std::span<const uint8>) {
}


using RequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<PayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<VubStreamEnd>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&RequesterReceive>()
		.Clock<&RequesterClockUs>();
}>;


// The answers of the requests in one slot, as the tests read them.
struct Outcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
	InfoReply info{};
};


inline std::array<Outcome, 4> outcomes{};


template<std::size_t Slot>
void RecordStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	outcomes[Slot].done = true;
	outcomes[Slot].result = final.result;
	outcomes[Slot].status = final.status;
}


template<std::size_t Slot>
void RecordInfo(const VUB::Final<BootloaderStatus, InfoReply>& final) {
	outcomes[Slot].done = true;
	outcomes[Slot].result = final.result;
	outcomes[Slot].status = final.status;
	outcomes[Slot].info = final.body;
}


template<std::size_t Slot>
void RecordInterim(const VUB::Progress<BootloaderStatus>& progress) {
	(void)progress;
}


// The image of an upload, read by the requester's transfer.
class ImageSource : public VUB::ISource {
public:
	explicit ImageSource(const std::vector<uint8>& data) :
		bytes(data)
	{
	}


	uint32 Size() const override {
		return static_cast<uint32>(bytes.size());
	}


	uint32 Tag() const override {
		return 0;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> out) override {
		if (offset > bytes.size() || out.size() > bytes.size() - offset) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < out.size(); index++) {
			out[index] = bytes[offset + index];
		}

		return ResultStatus::ok;
	}


private:
	const std::vector<uint8>& bytes;
};


// Hands the bytes of one end of the line to the stack on that end.
template<typename StackT>
struct ByteFeed {
	explicit ByteFeed(StackT& target) :
		stack(target)
	{
	}


	void Feed(uint8 byte) {
		stack.Feed(byte);
	}


	StackT& stack;
};


// The simulator's core on the flash of the test, and the requester on the other end of a line.
inline FakeFlash simulatorFlash(kFlashBase, kFlashSize);


class SimRig {
public:
	SimRig() :
		device(line.a),
		requester(line.b),
		toDevice(device),
		toRequester(requester)
	{
		requester.template Find<VUB::ReliableOf<PayloadBytes, 4>>().SetStart(uint16{0x1234});
		auto probe = requester.Requests();
		static_cast<void>(probe.template Send<BootloaderCommand::getInfo, &RecordInfo<0>>(VUB::NoBody{}));
		for (uint32 round = 0; round < 50; round++) {
			Step(10);
		}
	}


	~SimRig() {
		VubSimulatorDevice::SimulatorDevice::ResetState();
	}


	void Step(uint32 deltaMs) {
		clockMs += deltaMs;
		requesterNowUs = clockMs * 1000;
		VubSimulatorDevice::simulatorNowUs = clockMs * 1000;
		VhalSim::SetMs(clockMs);
		line.SetNow(clockMs * 1000);
		line.DeliverToA(toDevice);
		device.Process();
		VubSimulatorDevice::SimulatorDevice::Process(clockMs);
		line.DeliverToB(toRequester);
		requester.Process();
	}


	VubLine line{VUB::Faults{}};
	SimulatorStack device;
	RequesterStack requester;
	ByteFeed<SimulatorStack> toDevice;
	ByteFeed<RequesterStack> toRequester;
};


// Steps the rig until the slot's final is in, for at most maxMs.
template<std::size_t Slot>
bool Await(SimRig& rig, uint32 maxMs, uint32 stepMs) {
	for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
		rig.Step(stepMs);
		if (outcomes[Slot].done) {
			return true;
		}
	}

	return outcomes[Slot].done;
}


template<std::size_t Slot>
bool SendGetInfo(SimRig& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::getInfo, &RecordInfo<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot>
bool SendErase(SimRig& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::erase, &RecordStatus<Slot>, &RecordInterim<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot>
bool SendUpload(SimRig& rig, ImageSource& source) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::upload, &RecordStatus<Slot>>(VUB::NoBody{}, source).IsOk();
}


template<std::size_t Slot>
bool SendFinalize(SimRig& rig, uint32 crc, uint32 size) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	FinalizeRequest body{};
	body.crc32 = crc;
	body.size = size;
	return handle.template Send<BootloaderCommand::finalize, &RecordStatus<Slot>>(body).IsOk();
}


// The whole flow over the simulator's stack: GetInfo, Erase, one upload, Finalize with the CRC, and a Finalize with a wrong CRC.
TEST_CASE(SimulatorAdapterRunsTheVubFlow) {
	ResetSystem();
	VubSimulatorDevice::simulatorCore.EmplacePlain(simulatorFlash, kFlashBase, kFlashSize, 4);
	SimRig rig;

	CHECK(SendGetInfo<0>(rig));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].info.memoryStart == kFlashBase);
	CHECK(outcomes[0].info.memorySize == kFlashSize);

	CHECK(SendErase<0>(rig));
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].status == BootloaderStatus::Success);

	std::vector<uint8> image = MakeImage(1000, 0x70);
	ImageSource source(image);
	CHECK(SendUpload<2>(rig, source));
	CHECK(Await<2>(rig, 60000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Success);

	CHECK(SendFinalize<3>(rig, Crc32(image) ^ 1u, 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::ChecksumMismatch);

	CHECK(SendFinalize<3>(rig, Crc32(image), 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);
	CHECK(FlashRead(simulatorFlash, kFlashBase, image.size()) == image);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("SimulatorVub");
}
