#include "Harness.h"
#include "../../../../Protocols/BLE/.test/FakeBLEAdapter.h"
#include <TestRunner.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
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


// The bootloader's commands over VUB Requests on a BLE link: the requester and the device each run a stack over one fake BLE connection.
// A fall is a disconnect of both ends; a return is a new connection with both ends subscribed. The link declares ConnectionIsPeer, so the
// device's Requests closes the upload and the erase of the peer that fell, and the requester's open requests close with reset.


// The payload of the stacks: a Reliable payload of 96 bytes, sessionless, as the bootloader's chains are.
constexpr std::size_t PayloadBytes = 96;
using BleLinkType = VUB::BleLink<128, 128>;

inline uint32 bleNowUs = 0;
inline uint32 bleClockMs = 0;


inline uint32 BleClockUs() {
	return bleNowUs;
}


inline void BleReceive(const VUB::Meta&, std::span<const uint8>) {
}


constexpr BLEAdapter::ConnectionHandle bleConnection = 1;


// The loader objects of the tests: a flash of the shim and the plain bootloader on it.
inline FakeFlash bleFlash(kFlashBase, kFlashSize);
inline PlainBootloader bleLoader(bleFlash, kFlashBase, kFlashSize);


// One end of the connection: its adapter, its RX and TX characteristics, and the link over them.
struct BleEnd {
	FakeBLEAdapter adapter;
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<20> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	BleLinkType link{ adapter, rx, tx };


	BleEnd() {
		adapter.SetStarted(true);
	}


	void Connect() {
		adapter.Raise(BLEAdapter::Event::Connected, bleConnection);
		tx.onSubscribe(bleConnection, true, false);
	}


	void Disconnect() {
		adapter.Raise(BLEAdapter::Event::Disconnected, bleConnection);
	}


	// Writes the bytes into RX, as the other end's notification arrives.
	void Write(std::span<const uint8> bytes) {
		adapter.RemoteWrite(rx, bytes, bleConnection);
	}
};


// Moves what one end notified into the other end's RX, and clears the notifications it moved.
void Carry(BleEnd& from, BleEnd& to) {
	for (const FakeBLEAdapter::Notification& notification : from.adapter.notifications) {
		to.Write(std::span<const uint8>(notification.value.data(), notification.value.size()));
	}

	from.adapter.notifications.clear();
}


// The requester's stack: the commands of AllOptions, with the Transfers an upload needs.
using BleRequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<PayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<BleLinkType>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&BleReceive>()
		.Clock<&BleClockUs>();
}>;


// The device's stack for the options of a bootloader: the same layers, with the bootloader's handlers.
template<typename Core, Core& core, BootloaderOptions options, uint32 interimMs>
struct BleDeviceStackFor {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options, interimMs>>>().Tickets(options.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
			.template Layer<VUB::ReliableOf<PayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
			.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.template Framing<VUB::Cobs>()
			.template Link<BleLinkType>()
			.MaxPayload(PayloadBytes)
			.ReceiveRing(1024)
			.template OnReceive<&BleReceive>()
			.template Clock<&BleClockUs>();
	}>;
};


// The answers of the requests, by slot: the tests use a slot per request in flight.
struct BleOutcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
	uint32 interims = 0;
};


inline std::array<BleOutcome, 4> bleOutcomes{};


template<std::size_t Slot>
void RecordBleStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	bleOutcomes[Slot].done = true;
	bleOutcomes[Slot].result = final.result;
	bleOutcomes[Slot].status = final.status;
}


template<std::size_t Slot>
void RecordBleInterim(const VUB::Progress<BootloaderStatus>& progress) {
	(void)progress;
	bleOutcomes[Slot].interims++;
}


// The image of an upload, read by the requester's transfer.
class BleImageSource : public VUB::ISource {
public:
	explicit BleImageSource(const std::vector<uint8>& data) :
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


// One requester and one device on a BLE connection, with the device's bootloader on the loader Core.
template<typename Core, Core& core, BootloaderOptions deviceOptions, uint32 interimMs = EraseInterimMs>
class BleRig {
public:
	using DeviceBootloader = Device<Core, core, deviceOptions, interimMs>;
	using DeviceStack = typename BleDeviceStackFor<Core, core, deviceOptions, interimMs>::Type;


	// Both ends are connected and subscribed when the rig is built.
	BleRig() :
		device(farEnd.link),
		requester(nearEnd.link)
	{
		Connect();
	}


	// The device's statics hold tickets of this device's stack, so they are dropped before the stack is destroyed.
	~BleRig() {
		DeviceBootloader::ResetState();
	}


	// Advances the clock by deltaMs and runs both ends once: the requester, its notifications to the device, the device's bootloader, and
	// the device's notifications back to the requester.
	void Step(uint32 deltaMs) {
		bleClockMs += deltaMs;
		bleNowUs = bleClockMs * 1000;
		VhalSim::SetMs(bleClockMs);
		requester.Process();
		Carry(nearEnd, farEnd);
		device.Process();
		DeviceBootloader::Process(bleClockMs);
		Carry(farEnd, nearEnd);
	}


	// The connection falls: both ends disconnect.
	void Fall() {
		nearEnd.Disconnect();
		farEnd.Disconnect();
	}


	// The connection returns: both ends connect and subscribe again.
	void Connect() {
		nearEnd.Connect();
		farEnd.Connect();
	}


	BleEnd nearEnd;
	BleEnd farEnd;
	DeviceStack device;
	BleRequesterStack requester;
};


using BleDefaultRig = BleRig<PlainBootloader, bleLoader, DefaultOptions>;


// Steps the rig until the slot's final is in, for at most maxMs.
template<std::size_t Slot, typename RigT>
bool AwaitBle(RigT& rig, uint32 maxMs, uint32 stepMs) {
	for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
		rig.Step(stepMs);
		if (bleOutcomes[Slot].done) {
			return true;
		}
	}

	return bleOutcomes[Slot].done;
}


template<std::size_t Slot, typename RigT>
bool SendBleErase(RigT& rig) {
	bleOutcomes[Slot] = BleOutcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::erase, &RecordBleStatus<Slot>, &RecordBleInterim<Slot>>(VUB::NoBody{}).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendBleUpload(RigT& rig, BleImageSource& source) {
	bleOutcomes[Slot] = BleOutcome{};
	auto handle = rig.requester.Requests();
	return handle.template Send<BootloaderCommand::upload, &RecordBleStatus<Slot>>(VUB::NoBody{}, source).IsOk();
}


template<std::size_t Slot, typename RigT>
bool SendBleFinalize(RigT& rig, uint32 crc, uint32 size) {
	bleOutcomes[Slot] = BleOutcome{};
	auto handle = rig.requester.Requests();
	FinalizeRequest body{};
	body.crc32 = crc;
	body.size = size;
	return handle.template Send<BootloaderCommand::finalize, &RecordBleStatus<Slot>>(body).IsOk();
}


// True when every byte of the flash range is value.
bool FlashIsFilledWith(uint8 value) {
	std::vector<uint8> bytes = FlashRead(bleFlash, kFlashBase, kFlashSize);
	for (uint8 byte : bytes) {
		if (byte != value) {
			return false;
		}
	}

	return true;
}


// Prepares the loader for a test: the flash is erased, no write is set to fail, and the write stream is at its start.
void PrepareBleLoader() {
	FillFlash(bleFlash, 0xFF);
	bleFlash.failWrites = 0;
	bleLoader.eraseStatusOverride.reset();
	bleLoader.ResetWriteStream();
}


// An upload cut by a fall. The device had taken part of the image; the fall closes the requester's upload with reset, and the device closes
// its ticket of the upload. After the return, an erase starts a new image, and the new upload is written and finalized.
TEST_CASE(BleUploadCutByFallThenNewUploadFinalizes) {
	ResetSystem();
	PrepareBleLoader();
	BleDefaultRig rig;
	std::vector<uint8> image = MakeImage(2048, 0x31);

	CHECK(SendBleErase<0>(rig));
	CHECK(AwaitBle<0>(rig, 60000, 20));
	CHECK(bleOutcomes[0].result == ResultStatus::ok);
	CHECK(bleOutcomes[0].status == BootloaderStatus::Success);

	BleImageSource source(image);
	CHECK(SendBleUpload<2>(rig, source));
	for (uint32 elapsed = 0; elapsed < 2000 && bleLoader.Status().bytesReceived < 256; elapsed += 10) {
		rig.Step(10);
	}

	CHECK(bleLoader.Status().bytesReceived >= 256);
	CHECK(bleLoader.Status().bytesReceived < image.size());
	CHECK(bleOutcomes[2].done == false);

	rig.Fall();
	CHECK(AwaitBle<2>(rig, 1000, 20));
	CHECK(bleOutcomes[2].result == ResultStatus::reset);

	rig.Connect();
	for (uint32 elapsed = 0; elapsed < 200; elapsed += 20) {
		rig.Step(20);
	}

	CHECK(SendBleErase<0>(rig));
	CHECK(AwaitBle<0>(rig, 60000, 20));
	CHECK(bleOutcomes[0].result == ResultStatus::ok);
	CHECK(bleOutcomes[0].status == BootloaderStatus::Success);

	BleImageSource again(image);
	CHECK(SendBleUpload<2>(rig, again));
	CHECK(AwaitBle<2>(rig, 60000, 20));
	CHECK(bleOutcomes[2].status == BootloaderStatus::Success);

	CHECK(SendBleFinalize<3>(rig, Crc32(image), static_cast<uint32>(image.size())));
	CHECK(AwaitBle<3>(rig, 3000, 20));
	CHECK(bleOutcomes[3].status == BootloaderStatus::Success);
	CHECK(FlashRead(bleFlash, kFlashBase, image.size()) == image);
}


// An erase cut by a fall. The requester's erase closes with reset, the device's ticket of the erase closes, and the erase itself runs to its
// end: the flash is erased and the bootloader is idle once the link is back.
TEST_CASE(BleEraseRunsToEndAfterFall) {
	ResetSystem();
	PrepareBleLoader();
	FillFlash(bleFlash, 0x00);
	BleDefaultRig rig;

	CHECK(SendBleErase<0>(rig));
	for (uint32 elapsed = 0; elapsed < 2000 && bleLoader.IsBusy() == false; elapsed += 5) {
		rig.Step(5);
	}

	CHECK(bleLoader.IsBusy());
	rig.Fall();
	for (uint32 elapsed = 0; elapsed < 100; elapsed += 5) {
		rig.Step(5);
	}

	rig.Connect();
	CHECK(AwaitBle<0>(rig, 1000, 20));
	CHECK(bleOutcomes[0].result == ResultStatus::reset);

	for (uint32 elapsed = 0; elapsed < 60000 && bleLoader.IsBusy(); elapsed += 20) {
		rig.Step(20);
	}

	CHECK(bleLoader.IsBusy() == false);
	CHECK(FlashIsFilledWith(0xFF));
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("BootloaderVubBle");
}
