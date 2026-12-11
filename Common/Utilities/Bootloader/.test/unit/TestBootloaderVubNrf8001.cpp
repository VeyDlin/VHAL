// The nRF8001 shim comes first: it declares the SPI bus and the pins that the chip fake and the adapter take. The bootloader shim, which
// Harness.h includes through VHAL.h, declares the flash of the loader. The two shims do not clash: each names only its own classes.
#include "../../../../Drivers/Radio/nRF8001/.test/shim/VHAL.h"
#include "Harness.h"
#include "../../../../Drivers/Radio/nRF8001/.test/FakeNrf8001.h"
#include "../../../../Drivers/Radio/nRF8001/BLEAdapterNRF8001.h"
#include "../../../../Protocols/BLE/.test/FakeBLEAdapter.h"
#include <TestRunner.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Bootloader/Communication/BLEVubCommunication.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Bootloader/Vub/ImageSink.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

using namespace Harness;
using namespace VubBootloader;


// The bootloader over the BLE class over the nRF8001 adapter on its fake chip. The chip gives its data credits back one at a time, on a
// schedule, so the device runs out of credits in the middle of its byte stream and the link keeps the rest of the frame for a later call.
// The upload and the finalize still complete, and the flash holds the image.


// The pipes of the bootloader's table on the chip: the stack takes pipes 1 to 3, then each characteristic takes pipes in the order it is
// added, and the RX (write without response, then write) takes 4 and 5, and the TX (notify) takes 6.
constexpr uint8 nrfWritePipe = 5;
constexpr uint8 nrfNotifyPipe = 6;
constexpr uint32 nrfCreditEverySteps = 4;
constexpr std::size_t NrfPayloadBytes = 96;
constexpr BLEAdapter::ConnectionHandle nrfCentral = 1;
constexpr uint8 nrfWireAddress[6] = { 0x66, 0x55, 0x44, 0x33, 0x22, 0x11 };
using NrfLinkType = VUB::BleLink<128, 128>;


inline uint32 nrfNowUs = 0;
inline uint32 nrfClockMs = 0;


inline uint32 NrfClockUs() {
	return nrfNowUs;
}


inline void NrfReceive(const VUB::Meta&, std::span<const uint8>) {
}


// The central: a fake adapter with its own RX and TX, and the link over them.
struct NrfCentralEnd {
	FakeBLEAdapter adapter;
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<20> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	NrfLinkType link{ adapter, rx, tx };


	NrfCentralEnd() {
		adapter.SetStarted(true);
	}
};


using NrfRequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<NrfPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<NrfLinkType>()
		.MaxPayload(NrfPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&NrfReceive>()
		.Clock<&NrfClockUs>();
}>;


template<typename Core, Core& core, BootloaderOptions options, uint32 interimMs>
struct NrfDeviceStackFor {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options, interimMs>>>().Tickets(options.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
			.template Layer<VUB::ReliableOf<NrfPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
			.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.template Framing<VUB::Cobs>()
			.template Link<NrfLinkType>()
			.MaxPayload(NrfPayloadBytes)
			.ReceiveRing(1024)
			.template OnReceive<&NrfReceive>()
			.template Clock<&NrfClockUs>();
	}>;
};


struct NrfOutcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
};


inline std::array<NrfOutcome, 4> nrfOutcomes{};


template<std::size_t Slot>
void RecordNrfStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	nrfOutcomes[Slot].done = true;
	nrfOutcomes[Slot].result = final.result;
	nrfOutcomes[Slot].status = final.status;
}


class NrfImageSource : public VUB::ISource {
public:
	explicit NrfImageSource(const std::vector<uint8>& data) :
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


inline FakeFlash nrfFlash(kFlashBase, kFlashSize);
inline PlainBootloader nrfLoader(nrfFlash, kFlashBase, kFlashSize);
using NrfDeviceBootloader = Device<PlainBootloader, nrfLoader, DefaultOptions, EraseInterimMs>;
using NrfDeviceStack = NrfDeviceStackFor<PlainBootloader, nrfLoader, DefaultOptions, EraseInterimMs>::Type;


// The device: the nRF8001 adapter, the BLE class over it, and the device's stack over the class's link.
class NrfDevice {
public:
	NrfDevice() :
		adapter(chip, chip.requestPin, chip.readyPin, chip.resetPin),
		communication(adapter),
		stack(communication.Link())
	{
		CHECK(communication.RegisterService() == ResultStatus::ok);
		CHECK(adapter.SetParameters(BLEAdapter::Parameters{}) == ResultStatus::ok);
		BLEAdapter::AdvertisingConfig config;
		CHECK(communication.StartAdvertising(config) == ResultStatus::ok);
	}


	~NrfDevice() {
		NrfDeviceBootloader::ResetState();
	}


	// Runs the adapter's Process a few times, so the chip's events and the queued commands go through.
	void Pump() {
		for (int index = 0; index < 4; index++) {
			adapter.Process();
		}
	}


	FakeNrf8001 chip;
	BLEAdapterNRF8001 adapter;
	BLEVubCommunication<> communication;
	NrfDeviceStack stack;
};


// The rig: the central and the device on one connection, with the chip's credits returned on the schedule.
class NrfRig {
public:
	NrfRig() :
		requester(central.link)
	{
		nrfFlash.failWrites = 0;
		for (uint32 index = 0; index < 8; index++) {
			device.Pump();
		}

		device.chip.Connect(nrfWireAddress);
		device.Pump();
		device.chip.SetPipeOpen(nrfNotifyPipe, true);
		device.Pump();
		central.adapter.Raise(BLEAdapter::Event::Connected, nrfCentral);
		central.tx.onSubscribe(nrfCentral, true, false);
	}


	~NrfRig() {
		NrfDeviceBootloader::ResetState();
	}


	// One step of the clock: the central's stack, its bytes to the chip, the device, and the chip's sent packets back to the central.
	void Step() {
		nrfClockMs += 5;
		nrfNowUs = nrfClockMs * 1000;
		VhalSim::SetMs(nrfClockMs);
		requester.Process();
		for (const FakeBLEAdapter::Notification& notification : central.adapter.notifications) {
			device.chip.ReceiveWrite(nrfWritePipe, notification.value);
		}

		central.adapter.notifications.clear();

		device.Pump();
		device.stack.Process();
		NrfDeviceBootloader::Process(nrfClockMs);

		for (std::size_t index = carriedPackets; index < device.chip.sentPackets.size(); index++) {
			const std::vector<uint8>& packet = device.chip.sentPackets[index];
			if (packet.size() > 1 && packet[0] == nrfNotifyPipe) {
				central.adapter.RemoteWrite(central.rx, std::span<const uint8>(packet.data() + 1, packet.size() - 1), nrfCentral);
			}
		}

		carriedPackets = device.chip.sentPackets.size();
		steps++;
		if (steps % nrfCreditEverySteps == 0) {
			device.chip.GiveCredit(1);
			creditsGiven++;
		}

		// The chip sends a packet only with a credit: the packets it sent never exceed the three it started with and the credits it gave.
		if (device.chip.sentPackets.size() > FakeNrf8001::totalCredit + creditsGiven) {
			invariantHeld = false;
		}

		if (device.chip.sentPackets.size() == FakeNrf8001::totalCredit + creditsGiven) {
			ranOutOfCredit = true;
		}
	}


	// Steps the rig until the slot's final is in, for at most maxSteps.
	template<std::size_t Slot>
	bool Await(uint32 maxSteps) {
		for (uint32 step = 0; step < maxSteps; step++) {
			Step();
			if (nrfOutcomes[Slot].done) {
				return true;
			}
		}

		return nrfOutcomes[Slot].done;
	}


	NrfCentralEnd central;
	NrfDevice device;
	NrfRequesterStack requester;
	std::size_t carriedPackets = 0;
	uint32 steps = 0;
	uint32 creditsGiven = 0;
	bool invariantHeld = true;
	bool ranOutOfCredit = false;
};


template<std::size_t Slot>
bool SendNrfErase(NrfRig& rig) {
	nrfOutcomes[Slot] = NrfOutcome{};
	auto handle = rig.requester.Requests();
	bool sent = handle.template Send<BootloaderCommand::erase, &RecordNrfStatus<Slot>>(VUB::NoBody{}).IsOk();
	return sent;
}


template<std::size_t Slot>
bool SendNrfUpload(NrfRig& rig, NrfImageSource& source) {
	nrfOutcomes[Slot] = NrfOutcome{};
	auto handle = rig.requester.Requests();
	bool sent = handle.template Send<BootloaderCommand::upload, &RecordNrfStatus<Slot>>(VUB::NoBody{}, source).IsOk();
	return sent;
}


template<std::size_t Slot>
bool SendNrfFinalize(NrfRig& rig, uint32 crc, uint32 size) {
	nrfOutcomes[Slot] = NrfOutcome{};
	auto handle = rig.requester.Requests();
	FinalizeRequest body{};
	body.crc32 = crc;
	body.size = size;
	bool sent = handle.template Send<BootloaderCommand::finalize, &RecordNrfStatus<Slot>>(body).IsOk();
	return sent;
}


// The device's chip gets the same loader state for every test, and the flash starts erased.
void PrepareNrfLoader() {
	FillFlash(nrfFlash, 0xFF);
	nrfFlash.failWrites = 0;
	nrfLoader.eraseStatusOverride.reset();
	nrfLoader.ResetWriteStream();
}


// An erase, an upload and a finalize over the nRF8001, with the credits returned one at a time. The device spends its credits and
// waits for the next one in the middle of its stream, and the transfer still completes and finalizes.
TEST_CASE(UploadOverNrf8001RunsOutOfCreditMidStream) {
	ResetSystem();
	PrepareNrfLoader();
	nrfOutcomes = {};
	NrfRig rig;
	std::vector<uint8> image = MakeImage(2048, 0x5A);

	CHECK(SendNrfErase<0>(rig));
	CHECK(rig.Await<0>(20000));
	CHECK(nrfOutcomes[0].result == ResultStatus::ok);
	CHECK(nrfOutcomes[0].status == BootloaderStatus::Success);

	NrfImageSource source(image);
	CHECK(SendNrfUpload<1>(rig, source));
	CHECK(rig.Await<1>(20000));
	CHECK(nrfOutcomes[1].result == ResultStatus::ok);
	CHECK(nrfOutcomes[1].status == BootloaderStatus::Success);

	CHECK(SendNrfFinalize<2>(rig, Crc32(image), static_cast<uint32>(image.size())));
	CHECK(rig.Await<2>(2000));
	CHECK(nrfOutcomes[2].result == ResultStatus::ok);
	CHECK(nrfOutcomes[2].status == BootloaderStatus::Success);
	CHECK(FlashRead(nrfFlash, kFlashBase, image.size()) == image);

	// The chip held the device to its credits the whole time: it never sent more packets than it had credits for, and it did run out.
	CHECK(rig.invariantHeld);
	CHECK(rig.ranOutOfCredit);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("BootloaderVubNrf8001");
}
