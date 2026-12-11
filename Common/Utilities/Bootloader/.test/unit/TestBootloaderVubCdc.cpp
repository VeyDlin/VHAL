#include "Harness.h"
#include "../../../../Protocols/VUB/.test/UsbDoubles.h"
#include <TestRunner.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/CdcLink.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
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


// The bootloader over USB on VUB: the bootloader's sessionless chain over VUB::CdcLink. The device and the requester each run a stack over
// a CDC function, and the two functions loop their bytes through two queues. The function is the fake with the members of
// CdcAcmFunction<512, 256, 2> that a link uses: the real class needs a USB descriptor layout, and the link is the same code over either.


constexpr std::size_t CdcPayloadBytes = 96;
using CdcFunction = FakeCdc<512>;
using CdcLinkType = VUB::CdcLink<CdcFunction, 128>;


inline uint32 cdcNowUs = 0;
inline uint32 cdcClockMs = 0;


inline uint32 CdcClockUs() {
	return cdcNowUs;
}


inline void CdcReceive(const VUB::Meta&, std::span<const uint8>) {
}


using CdcRequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<CdcPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(CdcPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&CdcReceive>()
		.Clock<&CdcClockUs>();
}>;


template<typename Core, Core& core, BootloaderOptions options, uint32 interimMs>
struct CdcDeviceStackFor {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options, interimMs>>>().Tickets(options.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
			.template Layer<VUB::ReliableOf<CdcPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
			.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.template Framing<VUB::Cobs>()
			.template Link<CdcLinkType>()
			.MaxPayload(CdcPayloadBytes)
			.ReceiveRing(1024)
			.template OnReceive<&CdcReceive>()
			.template Clock<&CdcClockUs>();
	}>;
};


struct CdcOutcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
};


inline std::array<CdcOutcome, 4> cdcOutcomes{};


template<std::size_t Slot>
void RecordCdcStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	cdcOutcomes[Slot].done = true;
	cdcOutcomes[Slot].result = final.result;
	cdcOutcomes[Slot].status = final.status;
}


class CdcImageSource : public VUB::ISource {
public:
	explicit CdcImageSource(const std::vector<uint8>& data) :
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


inline FakeFlash cdcFlash(kFlashBase, kFlashSize);
inline PlainBootloader cdcLoader(cdcFlash, kFlashBase, kFlashSize);
using CdcDeviceBootloader = Device<PlainBootloader, cdcLoader, DefaultOptions, EraseInterimMs>;
using CdcDeviceStack = CdcDeviceStackFor<PlainBootloader, cdcLoader, DefaultOptions, EraseInterimMs>::Type;


// The two ends of a CDC connection: the host's function writes into the device's read queue and the other way round.
struct CdcWire {
	ByteQueue<512> hostToDevice;
	ByteQueue<512> deviceToHost;
	CdcFunction hostFunction{ hostToDevice, deviceToHost };
	CdcFunction deviceFunction{ deviceToHost, hostToDevice };


	CdcWire() {
		hostFunction.SetConfigured(true);
		hostFunction.SetTerminalOpen(true);
		deviceFunction.SetConfigured(true);
		deviceFunction.SetTerminalOpen(true);
	}
};


// The rig: the requester on the host's function and the device on the device's function, both over CdcLink.
class CdcRig {
public:
	CdcRig() :
		hostLink(wire.hostFunction),
		deviceLink(wire.deviceFunction),
		requester(hostLink),
		device(deviceLink)
	{
		cdcFlash.failWrites = 0;
	}


	~CdcRig() {
		CdcDeviceBootloader::ResetState();
	}


	// Advances the clock by deltaMs and runs both ends once.
	void Step(uint32 deltaMs) {
		cdcClockMs += deltaMs;
		cdcNowUs = cdcClockMs * 1000;
		VhalSim::SetMs(cdcClockMs);
		requester.Process();
		device.Process();
		CdcDeviceBootloader::Process(cdcClockMs);
	}


	// Steps the rig until the slot's final is in, for at most maxMs.
	template<std::size_t Slot>
	bool Await(uint32 maxMs, uint32 stepMs) {
		for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
			Step(stepMs);
			if (cdcOutcomes[Slot].done) {
				return true;
			}
		}

		return cdcOutcomes[Slot].done;
	}


	CdcWire wire;
	CdcLinkType hostLink;
	CdcLinkType deviceLink;
	CdcRequesterStack requester;
	CdcDeviceStack device;
};


// An erase, an upload and a finalize over the CDC composition: the device's flash holds the image afterwards.
TEST_CASE(UploadOverCdcCompositionFinalizes) {
	ResetSystem();
	FillFlash(cdcFlash, 0xFF);
	cdcLoader.eraseStatusOverride.reset();
	cdcLoader.ResetWriteStream();
	cdcOutcomes = {};
	CdcRig rig;
	std::vector<uint8> image = MakeImage(2048, 0x27);

	auto eraseHandle = rig.requester.Requests();
	bool eraseSent = eraseHandle.template Send<BootloaderCommand::erase, &RecordCdcStatus<0>>(VUB::NoBody{}).IsOk();
	CHECK(eraseSent);
	CHECK(rig.Await<0>(60000, 20));
	CHECK(cdcOutcomes[0].result == ResultStatus::ok);
	CHECK(cdcOutcomes[0].status == BootloaderStatus::Success);

	CdcImageSource source(image);
	auto uploadHandle = rig.requester.Requests();
	bool uploadSent = uploadHandle.template Send<BootloaderCommand::upload, &RecordCdcStatus<1>>(VUB::NoBody{}, source).IsOk();
	CHECK(uploadSent);
	CHECK(rig.Await<1>(60000, 20));
	CHECK(cdcOutcomes[1].result == ResultStatus::ok);
	CHECK(cdcOutcomes[1].status == BootloaderStatus::Success);

	FinalizeRequest body{};
	body.crc32 = Crc32(image);
	body.size = static_cast<uint32>(image.size());
	auto finalizeHandle = rig.requester.Requests();
	bool finalizeSent = finalizeHandle.template Send<BootloaderCommand::finalize, &RecordCdcStatus<2>>(body).IsOk();
	CHECK(finalizeSent);
	CHECK(rig.Await<2>(3000, 20));
	CHECK(cdcOutcomes[2].result == ResultStatus::ok);
	CHECK(cdcOutcomes[2].status == BootloaderStatus::Success);
	CHECK(FlashRead(cdcFlash, kFlashBase, image.size()) == image);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("BootloaderVubCdc");
}
