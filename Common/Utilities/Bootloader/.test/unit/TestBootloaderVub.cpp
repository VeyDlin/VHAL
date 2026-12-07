#include "Harness.h"
#include <TestRunner.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/TestKit/Loopback.h>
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


// The bootloader's commands over VUB Requests. A requester stack (line end b) talks to the device stack (line end a) over a COBS stream
// line, with CRC-16 under a sessionless Reliable. The device is the bootloader's Device over a loader object: the loader is a global with
// static storage, which the device binds as a template argument. The clock is the simulated one of the shim (VhalSim), set by the rig.

// The payload of the stacks, and the link's packet size: a Reliable payload of 96 bytes is a frame of about 100 bytes on the wire.
constexpr std::size_t PayloadBytes = 96;
using VubStreamEnd = VUB::StreamEnd<128, 512>;
using VubLine = VUB::StreamLine<128, 512>;

// The clock of the stacks, in microseconds, and the milliseconds of the rig. The rig never sets the clock back, so a scheduled Start or
// Reset of one test is not due in the next.
inline uint32 vubNowUs = 0;
inline uint32 clockMs = 0;

inline uint32 VubClockUs() {
	return vubNowUs;
}


inline void VubReceive(const VUB::Meta&, std::span<const uint8>) {
}


using RequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<PayloadBytes, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<VubStreamEnd>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&VubReceive>()
		.Clock<&VubClockUs>();
}>;


template<typename Core, Core& core, BootloaderOptions options, uint32 interimMs>
struct DeviceStackFor {
	using Type = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options, interimMs>>>().Tickets(options.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
		.template Layer<VUB::ReliableOf<PayloadBytes, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.template Framing<VUB::Cobs>()
		.template Link<VubStreamEnd>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.template OnReceive<&VubReceive>()
		.template Clock<&VubClockUs>();
	}>;
};


// The loader objects of the tests. The AES loader is CTR with an all-zero dummy key: a test key, never real key material.
inline FakeFlash plainFlash(kFlashBase, kFlashSize);
inline PlainBootloader plainLoader(plainFlash, kFlashBase, kFlashSize);
inline FakeFlash aesFlash(kFlashBase, kFlashSize);
inline AesBootloader aesLoader(aesFlash, AESMode::CTR, std::array<uint8, 16>{}, kFlashBase, kFlashSize, std::array<uint8, 16>{});


// The answers of the requests, by slot: the tests use a slot per request in flight. The finals and the interims of a slot are kept here.
struct Outcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
	uint32 interims = 0;
	InfoReply info{};
	StatusReply statusReply{};
	UserDataReply userData{};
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
void RecordStatusReply(const VUB::Final<BootloaderStatus, StatusReply>& final) {
	outcomes[Slot].done = true;
	outcomes[Slot].result = final.result;
	outcomes[Slot].status = final.status;
	outcomes[Slot].statusReply = final.body;
}


template<std::size_t Slot>
void RecordUserData(const VUB::Final<BootloaderStatus, UserDataReply>& final) {
	outcomes[Slot].done = true;
	outcomes[Slot].result = final.result;
	outcomes[Slot].status = final.status;
	outcomes[Slot].userData = final.body;
}


template<std::size_t Slot>
void RecordInterim(const VUB::Progress<BootloaderStatus>& progress) {
	(void)progress;
	outcomes[Slot].interims++;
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


// The bytes of a read, kept by the requester's transfer, and the result it ended with.
class CollectSink : public VUB::ISink {
public:
	explicit CollectSink(std::size_t capacity) :
		data(capacity, 0)
	{
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (offset > data.size() || bytes.size() > data.size() - offset) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishedResult = result;
		finishedSize = size;
	}


	std::vector<uint8> data;
	ResultStatus finishedResult = ResultStatus::notAvailable;
	uint32 finishedSize = 0;
};


// Feeds the device the bytes of its end, and drops the COBS frames whose index (counted from Restart) is a set bit of the mask. A dropped
// frame is a lost packet: Reliable sends it again after its timeout, and the parts after it may arrive first.
template<typename StackT>
class FrameFeed {
public:
	explicit FrameFeed(StackT& target) :
		stack(target)
	{
	}


	void Restart(uint64 mask) {
		dropMask = mask;
		frames = 0;
		dropped = 0;
		atStart = true;
		dropping = false;
	}


	void Feed(uint8 byte) {
		if (atStart) {
			dropping = frames < 64 && ((dropMask >> frames) & 1u) != 0;
			if (dropping) {
				dropped++;
			}

			atStart = false;
		}

		if (!dropping) {
			stack.Feed(byte);
		}

		if (byte == 0) {
			frames++;
			atStart = true;
			dropping = false;
		}
	}


	uint32 Dropped() const {
		return dropped;
	}


private:
	StackT& stack;
	uint64 dropMask = 0;
	uint32 frames = 0;
	uint32 dropped = 0;
	bool atStart = true;
	bool dropping = false;
};


// One requester and one device over a line, with the device's bootloader on the loader Core and the handlers of interimMs.
template<typename Core, Core& core, BootloaderOptions deviceOptions, uint32 interimMs = EraseInterimMs>
class VubRig {
public:
	using DeviceBootloader = Device<Core, core, deviceOptions, interimMs>;
	using DeviceStack = typename DeviceStackFor<Core, core, deviceOptions, interimMs>::Type;


	// Both ends get the session value, as the requests chains do. The first send of an end is busy until its sync is acknowledged, so the
	// rig steps the link for half a second before the test's first request.
	VubRig() :
		device(line.a),
		requester(line.b),
		toDevice(device),
		toRequester(requester)
	{
		device.template Find<VUB::ReliableOf<PayloadBytes, 4>>().SetSession(uint16{0x1234});
		requester.template Find<VUB::ReliableOf<PayloadBytes, 4>>().SetSession(uint16{0x1234});
		auto probe = requester.Requests();
		static_cast<void>(probe.template Send<BootloaderCommand::getInfo, &RecordInfo<0>>(VUB::NoBody{}));
		for (uint32 round = 0; round < 50; round++) {
			Step(10);
		}
	}


	// The device's statics hold tickets of this device's stack, so they are dropped before the stack is destroyed.
	~VubRig() {
		DeviceBootloader::ResetState();
	}


	// Advances the clock by deltaMs and runs both ends once. The requester's packets reach the device with the frame drops of toDevice.
	void Step(uint32 deltaMs) {
		clockMs += deltaMs;
		vubNowUs = clockMs * 1000;
		VhalSim::SetMs(clockMs);
		line.SetNow(vubNowUs);
		line.DeliverToA(toDevice);
		device.Process();
		DeviceBootloader::Process(clockMs);
		line.DeliverToB(toRequester);
		requester.Process();
	}


	VubLine line{VUB::Faults{}};
	DeviceStack device;
	RequesterStack requester;
	FrameFeed<DeviceStack> toDevice;
	FrameFeed<RequesterStack> toRequester;
};


using PlainRig = VubRig<PlainBootloader, plainLoader, AllOptions>;
using PlainDefaultRig = VubRig<PlainBootloader, plainLoader, DefaultOptions>;
using AesRig = VubRig<AesBootloader, aesLoader, AllOptions>;


// Steps the rig until the slot's final is in, for at most maxMs.
template<std::size_t Slot, typename RigT>
bool Await(RigT& rig, uint32 maxMs, uint32 stepMs) {
	for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
		rig.Step(stepMs);
		if (outcomes[Slot].done) {
			return true;
		}
	}

	return outcomes[Slot].done;
}


template<std::size_t Slot, typename RigT>
bool SendGetInfo(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::getInfo, &RecordInfo<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendGetStatus(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::getStatus, &RecordStatusReply<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendErase(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::erase, &RecordStatus<Slot>, &RecordInterim<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendVerify(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::verify, &RecordStatus<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendStart(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::start, &RecordStatus<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendReset(RigT& rig) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::reset, &RecordStatus<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendFinalize(RigT& rig, uint32 crc, uint32 size) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	FinalizeRequest body{};
	body.crc32 = crc;
	body.size = size;
	return handle.template Send<BootloaderCommand::finalize, &RecordStatus<Slot>>(body).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendInitializationVector(RigT& rig, const std::array<uint8, 16>& iv) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	InitializationVectorRequest body{};
	body.initializationVector = iv;
	return handle.template Send<BootloaderCommand::setInitializationVector, &RecordStatus<Slot>>(body).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendUnlock(RigT& rig, const std::vector<uint8>& password) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	UnlockRequest body{};
	std::copy(password.begin(), password.end(), body.password.begin());
	body.passwordSize = static_cast<uint8>(password.size());
	return handle.template Send<BootloaderCommand::unlockDevice, &RecordStatus<Slot>>(body).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendUserData(RigT& rig, uint8 operation, uint8 dataType, const std::vector<uint8>& data) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	UserDataRequest body{};
	body.operation = operation;
	body.dataType = dataType;
	std::copy(data.begin(), data.end(), body.data.begin());
	body.dataSize = static_cast<uint8>(data.size());
	return handle.template Send<BootloaderCommand::userData, &RecordUserData<Slot>>(body).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendUpload(RigT& rig, ImageSource& source) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::upload, &RecordStatus<Slot>>(VUB::NoBody{}, source).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendRead(RigT& rig, uint32 offset, uint32 size, CollectSink& sink) {
	outcomes[Slot] = Outcome{};
	auto handle = rig.requester.Requests();
	ReadRequest body{};
	body.offset = offset;
	body.size = size;
	return handle.template Send<BootloaderCommand::read, &RecordStatus<Slot>>(body, sink).IsOk();
}


// Prepares a loader for a test: the flash is erased, no write is set to fail, and the write stream is at its start.
template<typename Core>
void PrepareLoader(FakeFlash& flash, Core& loader) {
	FillFlash(flash, 0xFF);
	flash.failWrites = 0;
	loader.eraseStatusOverride.reset();
	loader.ResetWriteStream();
}


// The CRC-32 of the whole image, the size, and the header bytes the device writes for them.
std::vector<uint8> ExpectedHeader(const std::vector<uint8>& image) {
	return FirmwareHeaderBytes(Crc32(image), static_cast<uint32>(image.size()));
}


// Sets the image's payload to the 16-byte blocks the AES path needs: the bytes are the plaintext.
std::vector<uint8> MakeAesImage(std::size_t size, uint8 seed) {
	return MakeImage(size, seed);
}


// Runs a full upload of image, with the Finalize that matches it, and the verify; the device then holds the image. Returns true on success.
template<typename RigT>
bool UploadAndFinalize(RigT& rig, const std::vector<uint8>& wire, const std::vector<uint8>& plain) {
	ImageSource source(wire);
	if (!SendUpload<2>(rig, source) || !Await<2>(rig, 60000, 20)) {
		return false;
	}

	if (outcomes[2].result != ResultStatus::ok || outcomes[2].status != BootloaderStatus::Success) {
		return false;
	}

	if (!SendFinalize<3>(rig, Crc32(plain), static_cast<uint32>(plain.size())) || !Await<3>(rig, 3000, 20)) {
		return false;
	}

	return outcomes[3].status == BootloaderStatus::Success;
}


// The erase of a fresh region: the erase runs in 1000 ms steps, four of them, so it outlasts the reply deadline without interims too.
template<typename RigT>
bool EraseRegion(RigT& rig, uint32 stepMs) {
	if (!SendErase<0>(rig) || !Await<0>(rig, 60000, stepMs)) {
		return false;
	}

	return outcomes[0].result == ResultStatus::ok && outcomes[0].status == BootloaderStatus::Success;
}


// (a) The full flow on the FLASH loader: GetInfo, Erase with interims, one upload, Finalize, Verify, Start (scheduled), and the flash.
TEST_CASE(VubFullFlowOnFlash) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	const uint32 startsBefore = plainLoader.startCount;

	CHECK(SendGetInfo<0>(rig));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].info.memoryStart == kFlashBase);
	CHECK(outcomes[0].info.memorySize == kFlashSize);
	CHECK(outcomes[0].info.cipher == 0);

	CHECK(SendErase<0>(rig));
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].interims >= 1);

	std::vector<uint8> image = MakeImage(1000, 0x50);
	CHECK(UploadAndFinalize(rig, image, image));

	CHECK(SendVerify<3>(rig));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);

	CHECK(SendStart<3>(rig));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);
	for (uint32 elapsed = 0; elapsed < 400; elapsed += 20) {
		rig.Step(20);
	}

	CHECK(plainLoader.startCount == startsBefore + 1);
	CHECK(FlashRead(plainFlash, kFlashBase, image.size()) == image);
	CHECK(FlashRead(plainFlash, kHeaderAddress, 8) == ExpectedHeader(image));
}


// (b) The same flow under AES CTR: the flash holds the plaintext, and Finalize's CRC over the plaintext passes.
TEST_CASE(VubFullFlowUnderAesCtr) {
	ResetSystem();
	PrepareLoader(aesFlash, aesLoader);
	AesRig rig;

	std::array<uint8, 16> iv = TestIv();
	CHECK(SendInitializationVector<0>(rig, iv));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].status == BootloaderStatus::Success);

	CHECK(EraseRegion(rig, 500));

	std::vector<uint8> plain = MakeAesImage(1024, 0x21);
	std::vector<uint8> cipher = CtrReference(std::array<uint8, 16>{}, iv, plain);
	CHECK(UploadAndFinalize(rig, cipher, plain));
	CHECK(FlashRead(aesFlash, kFlashBase, plain.size()) == plain);
}


// (c) A lost upload part: the frame of one part is dropped, Reliable sends it again, and the parts behind it may come first. The image is right.
TEST_CASE(VubLostUploadPart) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1000, 0x33);
	ImageSource source(image);
	rig.toDevice.Restart(uint64{1} << 3);
	CHECK(SendUpload<2>(rig, source));
	CHECK(Await<2>(rig, 60000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Success);
	CHECK(rig.toDevice.Dropped() == 1);

	CHECK(SendFinalize<3>(rig, Crc32(image), 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);
	CHECK(FlashRead(plainFlash, kFlashBase, image.size()) == image);
}


// (d) A short last part: the image is 1001 bytes, so the last part is 41 bytes. The FLASH loader pads its unaligned tail with 0xFF.
TEST_CASE(VubShortLastPartIsPadded) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1001, 0x44);
	CHECK(UploadAndFinalize(rig, image, image));
	CHECK(FlashRead(plainFlash, kFlashBase, image.size()) == image);
	std::vector<uint8> padding = FlashRead(plainFlash, kFlashBase + 1001, 3);
	CHECK(padding == (std::vector<uint8>{0xFF, 0xFF, 0xFF}));
}


// (e) Upload refusals: Busy while an erase runs, InvalidParameters for a size past the region, and NotReady when the stream is not at 0.
TEST_CASE(VubUploadRefusals) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;

	plainLoader.eraseStatusOverride = ResultStatus::inProgress;
	CHECK(SendErase<0>(rig));
	rig.Step(1000);
	std::vector<uint8> small = MakeImage(64, 0x01);
	ImageSource whileErasing(small);
	CHECK(SendUpload<1>(rig, whileErasing));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Busy);
	plainLoader.eraseStatusOverride.reset();
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].status == BootloaderStatus::Success);

	std::vector<uint8> tooBig = MakeImage(kFlashSize - 8 + 1, 0x02);
	ImageSource oversized(tooBig);
	CHECK(SendUpload<1>(rig, oversized));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::InvalidParameters);

	ImageSource first(small);
	CHECK(SendUpload<1>(rig, first));
	CHECK(Await<1>(rig, 60000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Success);
	ImageSource second(small);
	CHECK(SendUpload<1>(rig, second));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::NotReady);
}


// (f) Reset, UnlockDevice and UserData are refused with Busy while an erase runs, and the device is not reset.
TEST_CASE(VubBusyWhileErasing) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	const bool resetBefore = VhalSim::resetCalled;

	// The erase is held in progress, so it runs while the three refusals arrive. The real erase takes four steps and would end first.
	plainLoader.eraseStatusOverride = ResultStatus::inProgress;
	CHECK(SendErase<0>(rig));
	rig.Step(20);
	CHECK(SendReset<1>(rig));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Busy);

	std::vector<uint8> password(16, 0x5A);
	CHECK(SendUnlock<2>(rig, password));
	CHECK(Await<2>(rig, 3000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Busy);

	std::vector<uint8> payload{0x01, 0x02};
	CHECK(SendUserData<3>(rig, 1, 0x07, payload));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Busy);

	plainLoader.eraseStatusOverride.reset();
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	for (uint32 elapsed = 0; elapsed < 400; elapsed += 20) {
		rig.Step(20);
	}

	CHECK(VhalSim::resetCalled == resetBefore);
}


// (g) Read: the written bytes come back; past them EndOfData; under AES Read is refused.
TEST_CASE(VubReadOfWrittenBytes) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1000, 0x60);
	CHECK(UploadAndFinalize(rig, image, image));

	CollectSink whole(1000);
	CHECK(SendRead<1>(rig, 0, 1000, whole));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Success);
	CHECK(whole.data == image);

	CollectSink middle(50);
	CHECK(SendRead<1>(rig, 100, 50, middle));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Success);
	CHECK(middle.data == std::vector<uint8>(image.begin() + 100, image.begin() + 150));

	CollectSink past(16);
	CHECK(SendRead<1>(rig, 1000, 16, past));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::EndOfData);
}


TEST_CASE(VubReadRefusedUnderAes) {
	ResetSystem();
	PrepareLoader(aesFlash, aesLoader);
	AesRig rig;

	std::array<uint8, 16> iv = TestIv();
	std::vector<uint8> plain = MakeAesImage(256, 0x70);
	std::vector<uint8> cipher = CtrReference(std::array<uint8, 16>{}, iv, plain);
	CHECK(SendInitializationVector<0>(rig, iv));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(EraseRegion(rig, 500));
	CHECK(UploadAndFinalize(rig, cipher, plain));

	CollectSink sink(256);
	CHECK(SendRead<1>(rig, 0, 256, sink));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Protected);
}


// (h) Finalize with a wrong CRC answers ChecksumMismatch, and the header is not written.
TEST_CASE(VubFinalizeWrongCrc) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1000, 0x80);
	ImageSource source(image);
	CHECK(SendUpload<2>(rig, source));
	CHECK(Await<2>(rig, 60000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Success);

	CHECK(SendFinalize<3>(rig, Crc32(image) ^ 1u, 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::ChecksumMismatch);
	CHECK(FlashRead(plainFlash, kHeaderAddress, 8) == std::vector<uint8>(8, 0xFF));
}


// (i) A flash write error mid-upload ends the transfer, and Finalize answers the stored error.
TEST_CASE(VubFlashWriteErrorMidUpload) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1000, 0x90);
	ImageSource source(image);
	CHECK(SendUpload<2>(rig, source));
	const uint32 writesBefore = plainFlash.writeCalls;
	for (uint32 steps = 0; steps < 3000 && plainFlash.writeCalls < writesBefore + 3; steps++) {
		rig.Step(20);
	}

	plainFlash.failWrites = 1;
	CHECK(Await<2>(rig, 60000, 20));
	// A sink error ends the upload's ticket with invalidData, and the final carries that result, not a status.
	CHECK(outcomes[2].result == ResultStatus::invalidData);

	CHECK(SendFinalize<3>(rig, Crc32(image), 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Error);
}


// (j) The erase deadline. With interims, an erase longer than the reply deadline still finishes at the requester. Without them (the
// device built with a long interim period, so only the first interim goes out), the requester times out.
TEST_CASE(VubEraseLongerThanReplyDeadline) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;

	// Five seconds of erase, held in progress: longer than the three-second reply deadline, with an interim each second.
	plainLoader.eraseStatusOverride = ResultStatus::inProgress;
	CHECK(SendErase<0>(rig));
	for (uint32 steps = 0; steps < 5; steps++) {
		rig.Step(1000);
	}

	plainLoader.eraseStatusOverride.reset();
	CHECK(Await<0>(rig, 60000, 1000));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].interims >= 3);
}


TEST_CASE(VubEraseWithoutInterimsTimesOut) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	VubRig<PlainBootloader, plainLoader, AllOptions, 1000000> rig;

	plainLoader.eraseStatusOverride = ResultStatus::inProgress;
	CHECK(SendErase<0>(rig));
	for (uint32 steps = 0; steps < 5; steps++) {
		rig.Step(1000);
	}

	plainLoader.eraseStatusOverride.reset();
	CHECK(Await<0>(rig, 60000, 1000));
	CHECK(outcomes[0].result == ResultStatus::timeout);
	CHECK(outcomes[0].interims <= 1);
	for (uint32 steps = 0; steps < 10 && plainLoader.IsBusy(); steps++) {
		rig.Step(1000);
	}

	CHECK(!plainLoader.IsBusy());
}


// (k) A corrupted image: the host's CRC covers one image and the device receives another. Finalize's CRC over the flash fails.
TEST_CASE(VubCorruptedImageFailsFinalize) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	std::vector<uint8> image = MakeImage(1000, 0xA0);
	std::vector<uint8> corrupted = image;
	corrupted[500] ^= 0x01;
	ImageSource source(corrupted);
	CHECK(SendUpload<2>(rig, source));
	CHECK(Await<2>(rig, 60000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Success);

	CHECK(SendFinalize<3>(rig, Crc32(image), 1000));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::ChecksumMismatch);
}


// (l) userData round trip through the core's handler: a write of 0, 1 and the largest tail echoes its bytes back.
namespace UserDataEcho {

inline std::array<uint8, TailMaxBytes> buffer{};
inline std::size_t length = 0;


std::span<const uint8> Echo(uint8 operation, uint8 dataType, std::span<const uint8> data) {
	(void)dataType;
	if (operation == 1) {
		std::copy(data.begin(), data.end(), buffer.begin());
		length = data.size();
	}

	return std::span<const uint8>(buffer.data(), length);
}

}


TEST_CASE(VubUserDataRoundTrip) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	plainLoader.SetUserDataHandler(&UserDataEcho::Echo);
	PlainRig rig;

	const std::array<std::size_t, 3> sizes{0, 1, TailMaxBytes};
	for (std::size_t size : sizes) {
		std::vector<uint8> data = MakeImage(size, 0x30);
		CHECK(SendUserData<1>(rig, 1, 0x07, data));
		CHECK(Await<1>(rig, 3000, 20));
		CHECK(outcomes[1].status == BootloaderStatus::Success);
		CHECK(static_cast<std::size_t>(outcomes[1].userData.dataSize) == size);
		CHECK(std::vector<uint8>(outcomes[1].userData.data.begin(), outcomes[1].userData.data.begin() + size) == data);
	}
}


// (m) The sink on its own: a part past the next offset is busy and changes nothing, a part below it is invalidData, and the declared size
// and the region bound the parts. A failed flash write is the write error, and the core keeps it.
TEST_CASE(VubImageSinkOffsets) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	ImageSink<PlainBootloader> sink(plainLoader);
	sink.Start(100, kFlashSize - 8);

	std::vector<uint8> first = MakeImage(16, 0xB0);
	std::vector<uint8> second = MakeImage(16, 0xB1);
	std::vector<uint8> rest = MakeImage(84, 0xB2);
	CHECK(sink.Write(0, first) == ResultStatus::ok);
	CHECK(sink.Write(32, second) == ResultStatus::busy);
	CHECK(sink.Write(0, first) == ResultStatus::invalidData);
	CHECK(sink.Write(16, std::vector<uint8>(96, 0)) == ResultStatus::outOfRange);
	CHECK(sink.Write(16, rest) == ResultStatus::ok);
	CHECK(sink.Write(100, std::vector<uint8>(1, 0)) == ResultStatus::outOfRange);

	std::vector<uint8> expected = first;
	expected.insert(expected.end(), rest.begin(), rest.end());
	CHECK(FlashRead(plainFlash, kFlashBase, 100) == expected);

	std::array<uint8, 4> readBack{};
	CHECK(sink.ReadBack(0, readBack) == ResultStatus::notSupported);

	plainLoader.ResetWriteStream();
	ImageSink<PlainBootloader> failing(plainLoader);
	failing.Start(64, kFlashSize - 8);
	plainFlash.failWrites = 1;
	CHECK(failing.Write(0, std::vector<uint8>(16, 0xC0)) == ResultStatus::error);
	CHECK(failing.Write(0, std::vector<uint8>(16, 0xC0)) == ResultStatus::error);
	CHECK(plainLoader.WrittenBytes() == 0);
}


// (n) The image changes refused while an upload is open: erase, SetInitializationVector and unlockDevice answer Busy, and the upload then
// completes with the image it was given, which Finalize checks.
TEST_CASE(VubImageChangesRefusedMidUpload) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainRig rig;
	CHECK(EraseRegion(rig, 1000));

	// A long image: the device holds the upload open for many steps, so the refusals arrive while it is open.
	std::vector<uint8> image = MakeImage(16000, 0xB0);
	ImageSource source(image);
	CHECK(SendUpload<2>(rig, source));
	const uint32 writesBefore = plainFlash.writeCalls;
	for (uint32 steps = 0; steps < 3000 && plainFlash.writeCalls < writesBefore + 3; steps++) {
		rig.Step(20);
	}
	CHECK(!outcomes[2].done);

	CHECK(SendErase<0>(rig));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].status == BootloaderStatus::Busy);

	CHECK(SendInitializationVector<1>(rig, TestIv()));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].status == BootloaderStatus::Busy);

	std::vector<uint8> password(16, 0x5A);
	CHECK(SendUnlock<3>(rig, password));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Busy);

	CHECK(Await<2>(rig, 60000, 20));
	CHECK(outcomes[2].result == ResultStatus::ok);
	CHECK(outcomes[2].status == BootloaderStatus::Success);

	CHECK(SendFinalize<2>(rig, Crc32(image), static_cast<uint32>(image.size())));
	CHECK(Await<2>(rig, 3000, 20));
	CHECK(outcomes[2].status == BootloaderStatus::Success);
}


// (o) The sink's write gate: a part the gate refuses (an erase is running on the core) ends the transfer with an error, and the core's
// stream is failed, so Finalize answers the stored error and not a success. The stored error of a Busy gate is Error.
TEST_CASE(VubSinkRefusedByGate) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	std::vector<uint8> image = MakeImage(96, 0xC0);

	ImageSink<PlainBootloader> sink(plainLoader);
	sink.Start(96, kFlashSize - 8);
	CHECK(plainLoader.BeginErase() == BootloaderStatus::Success);
	CHECK(sink.Write(0, std::span<const uint8>(image.data(), 48)) == ResultStatus::error);

	while (plainLoader.IsBusy()) {
		static_cast<void>(plainLoader.EraseStep());
	}

	CHECK(plainLoader.FinalizeGate() == BootloaderStatus::Error);
	CHECK(sink.Write(0, std::span<const uint8>(image.data(), 48)) == ResultStatus::error);
	CHECK(plainLoader.WrittenBytes() == 0);
}


// (p) The defaults: Read, UnlockDevice and UserData are not in the device's command set, so the layer refuses a request for each as not
// supported, and the image is not changed.
TEST_CASE(VubDefaultOptionsRefuseOptionalCommands) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainDefaultRig rig;

	CollectSink sink(16);
	CHECK(SendRead<1>(rig, 0, 16, sink));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].result == ResultStatus::notSupported);

	std::vector<uint8> password(16, 0x5A);
	CHECK(SendUnlock<2>(rig, password));
	CHECK(Await<2>(rig, 3000, 20));
	CHECK(outcomes[2].result == ResultStatus::notSupported);

	std::vector<uint8> payload{0x01, 0x02};
	CHECK(SendUserData<3>(rig, 1, 0x07, payload));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].result == ResultStatus::notSupported);

	CHECK(plainLoader.WrittenBytes() == 0);
}


// (q) The full flash flow with the defaults: GetInfo, Erase with interims, one upload, Finalize, Verify, and Start (scheduled).
TEST_CASE(VubDefaultOptionsFullFlow) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainDefaultRig rig;
	const uint32 startsBefore = plainLoader.startCount;

	CHECK(SendGetInfo<0>(rig));
	CHECK(Await<0>(rig, 3000, 20));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].info.memoryStart == kFlashBase);
	CHECK(outcomes[0].info.memorySize == kFlashSize);

	CHECK(SendErase<0>(rig));
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);
	CHECK(outcomes[0].interims >= 1);

	std::vector<uint8> image = MakeImage(1000, 0x51);
	CHECK(UploadAndFinalize(rig, image, image));

	CHECK(SendVerify<3>(rig));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);

	CHECK(SendStart<3>(rig));
	CHECK(Await<3>(rig, 3000, 20));
	CHECK(outcomes[3].status == BootloaderStatus::Success);
	for (uint32 elapsed = 0; elapsed < 400; elapsed += 20) {
		rig.Step(20);
	}

	CHECK(plainLoader.startCount == startsBefore + 1);
	CHECK(FlashRead(plainFlash, kFlashBase, image.size()) == image);
}


// (r) With one ticket, the erase holds it: a GetStatus during the erase is refused by the layer as busy (the requester's final carries the
// result busy, and no reply), and GetStatus answers once the erase's final is in.
TEST_CASE(VubDefaultOptionsGetStatusDuringErase) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);
	PlainDefaultRig rig;

	plainLoader.eraseStatusOverride = ResultStatus::inProgress;
	CHECK(SendErase<0>(rig));
	rig.Step(20);
	CHECK(SendGetStatus<1>(rig));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].result == ResultStatus::busy);

	plainLoader.eraseStatusOverride.reset();
	CHECK(Await<0>(rig, 60000, 500));
	CHECK(outcomes[0].result == ResultStatus::ok);
	CHECK(outcomes[0].status == BootloaderStatus::Success);

	CHECK(SendGetStatus<1>(rig));
	CHECK(Await<1>(rig, 3000, 20));
	CHECK(outcomes[1].result == ResultStatus::ok);
	CHECK(outcomes[1].status == BootloaderStatus::Success);
}


// (s) GetInfo's bit field of the optional commands: none with the defaults, and all three with every option on.
TEST_CASE(VubInfoReportsOptionalCommands) {
	ResetSystem();
	PrepareLoader(plainFlash, plainLoader);

	{
		PlainDefaultRig rig;
		CHECK(SendGetInfo<0>(rig));
		CHECK(Await<0>(rig, 3000, 20));
		CHECK(outcomes[0].status == BootloaderStatus::Success);
		CHECK(outcomes[0].info.commands == 0);
	}

	{
		PlainRig rig;
		CHECK(SendGetInfo<0>(rig));
		CHECK(Await<0>(rig, 3000, 20));
		CHECK(outcomes[0].status == BootloaderStatus::Success);
		CHECK(outcomes[0].info.commands == (OptionalCommandBits::read | OptionalCommandBits::unlockDevice | OptionalCommandBits::userData));
	}
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("BootloaderVub");
}
