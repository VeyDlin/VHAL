#include "Harness.h"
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


// The bootloader's BLE class on VUB: the GATT it registers, the advertising it runs, and the upload and erase it carries over its link.
// The device's table is a FakeBLEAdapter, so the requester finds the device's RX and TX by their UUIDs, as a central does.


constexpr const char *serviceUuidText = "00004242-0000-1000-8000-00805F9B34FB";
constexpr const char *rxUuidText = "00004243-0000-1000-8000-00805F9B34FB";
constexpr const char *txUuidText = "00004244-0000-1000-8000-00805F9B34FB";
constexpr BLEAdapter::ConnectionHandle commCentral = 1;
constexpr std::size_t CommPayloadBytes = 96;
using CommLinkType = VUB::BleLink<128, 128>;


inline uint32 commNowUs = 0;
inline uint32 commClockMs = 0;


inline uint32 CommClockUs() {
	return commNowUs;
}


inline void CommReceive(const VUB::Meta&, std::span<const uint8>) {
}


// The requester's end of the connection: its own adapter with the RX and TX of a central's table, and the link over them.
struct CommCentralEnd {
	FakeBLEAdapter adapter;
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<20> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	CommLinkType link{ adapter, rx, tx };


	CommCentralEnd() {
		adapter.SetStarted(true);
	}
};


// Moves the notifications of one adapter into the RX of the other, and clears them.
void CommCarry(FakeBLEAdapter& from, FakeBLEAdapter& to, BLEAdapter::Characteristic& rx) {
	for (const FakeBLEAdapter::Notification& notification : from.notifications) {
		to.RemoteWrite(rx, std::span<const uint8>(notification.value.data(), notification.value.size()), commCentral);
	}

	from.notifications.clear();
}


using CommRequesterStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<CommPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<CommLinkType>()
		.MaxPayload(CommPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&CommReceive>()
		.Clock<&CommClockUs>();
}>;


template<typename Core, Core& core, BootloaderOptions options, uint32 interimMs>
struct CommDeviceStackFor {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options, interimMs>>>().Tickets(options.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
			.template Layer<VUB::ReliableOf<CommPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
			.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.template Framing<VUB::Cobs>()
			.template Link<CommLinkType>()
			.MaxPayload(CommPayloadBytes)
			.ReceiveRing(1024)
			.template OnReceive<&CommReceive>()
			.template Clock<&CommClockUs>();
	}>;
};


struct CommOutcome {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
};


inline std::array<CommOutcome, 4> commOutcomes{};


template<std::size_t Slot>
void RecordCommStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	commOutcomes[Slot].done = true;
	commOutcomes[Slot].result = final.result;
	commOutcomes[Slot].status = final.status;
}


class CommImageSource : public VUB::ISource {
public:
	explicit CommImageSource(const std::vector<uint8>& data) :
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


inline FakeFlash commFlash(kFlashBase, kFlashSize);
inline PlainBootloader commLoader(commFlash, kFlashBase, kFlashSize);
using CommDeviceStack = CommDeviceStackFor<PlainBootloader, commLoader, DefaultOptions, EraseInterimMs>::Type;
using CommDeviceBootloader = Device<PlainBootloader, commLoader, DefaultOptions, EraseInterimMs>;


// The device side of the test: the bootloader class with its GATT in a fake table, and the device's stack over the class's link.
class CommDevice {
public:
	CommDevice() :
		communication(table),
		stack(communication.Link())
	{
		CHECK(communication.RegisterService() == ResultStatus::ok);
		table.SetStarted(true);
	}


	~CommDevice() {
		CommDeviceBootloader::ResetState();
	}


	FakeBLEAdapter table;
	BLEVubCommunication<> communication;
	CommDeviceStack stack;
};


// The requester and the device on one connection, with the requester's link and the device's GATT.
class CommRig {
public:
	CommRig() :
		requester(central.link)
	{
		commFlash.failWrites = 0;
		Connect();
	}


	~CommRig() {
		CommDeviceBootloader::ResetState();
	}


	// Advances the clock by deltaMs and runs both ends once.
	void Step(uint32 deltaMs) {
		commClockMs += deltaMs;
		commNowUs = commClockMs * 1000;
		VhalSim::SetMs(commClockMs);
		requester.Process();
		CommCarry(central.adapter, device.table, *device.table.FindCharacteristic(BLEAdapter::Uuid::FromString(rxUuidText)));
		device.stack.Process();
		CommDeviceBootloader::Process(commClockMs);
		CommCarry(device.table, central.adapter, central.rx);
	}


	// The central connects and subscribes to the device's TX.
	void Connect() {
		central.adapter.Raise(BLEAdapter::Event::Connected, commCentral);
		central.tx.onSubscribe(commCentral, true, false);
		device.table.Raise(BLEAdapter::Event::Connected, commCentral);
		device.table.FindCharacteristic(BLEAdapter::Uuid::FromString(txUuidText))->onSubscribe(commCentral, true, false);
	}


	CommCentralEnd central;
	CommDevice device;
	CommRequesterStack requester;
};


// Steps the rig until the slot's final is in, for at most maxMs.
template<std::size_t Slot>
bool AwaitComm(CommRig& rig, uint32 maxMs, uint32 stepMs) {
	for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
		rig.Step(stepMs);
		if (commOutcomes[Slot].done) {
			return true;
		}
	}

	return commOutcomes[Slot].done;
}


// A GATT with the bootloader's service and characteristics: the adapter has the service, the RX takes writes and the TX notifies.
TEST_CASE(RegisterServiceAddsBootloaderGatt) {
	FakeBLEAdapter adapter;
	BLEVubCommunication<> communication(adapter);

	CHECK(communication.RegisterService() == ResultStatus::ok);
	CHECK(adapter.FindService(BLEAdapter::Uuid::FromString(serviceUuidText)) != nullptr);

	BLEAdapter::Characteristic *rx = adapter.FindCharacteristic(BLEAdapter::Uuid::FromString(rxUuidText));
	CHECK(rx != nullptr);
	CHECK(rx->properties.write);
	CHECK(rx->properties.writeWithoutResponse);
	CHECK(!rx->properties.notify);

	BLEAdapter::Characteristic *tx = adapter.FindCharacteristic(BLEAdapter::Uuid::FromString(txUuidText));
	CHECK(tx != nullptr);
	CHECK(tx->properties.notify);
	CHECK(!tx->properties.write);
	CHECK(!tx->properties.writeWithoutResponse);
}


// The GATT table is fixed once the radio runs, so the service is added before SetParameters() starts it.
TEST_CASE(RegisterServiceRefusedOnceRadioStarted) {
	FakeBLEAdapter adapter;
	BLEVubCommunication<> communication(adapter);
	adapter.SetStarted(true);

	CHECK(communication.RegisterService() == ResultStatus::busy);
	CHECK(adapter.FindService(BLEAdapter::Uuid::FromString(serviceUuidText)) == nullptr);
}


// A port that stops advertising at a disconnect is advertised again by the class's Process, and nothing restarts it before a disconnect.
TEST_CASE(AdvertisingRestartsAfterDisconnect) {
	FakeBLEAdapter adapter;
	BLEVubCommunication<> communication(adapter);
	communication.RegisterService();
	BLEAdapter::AdvertisingConfig config;

	CHECK(communication.StartAdvertising(config) == ResultStatus::ok);
	CHECK(adapter.advertising);

	adapter.advertising = false;
	communication.Process();
	CHECK(!adapter.advertising);

	adapter.Raise(BLEAdapter::Event::Connected, commCentral);
	adapter.Raise(BLEAdapter::Event::Disconnected, commCentral);
	communication.Process();
	CHECK(adapter.advertising);
}


// A stopped advertising is not restarted by a disconnect.
TEST_CASE(StoppedAdvertisingStaysStoppedAfterDisconnect) {
	FakeBLEAdapter adapter;
	BLEVubCommunication<> communication(adapter);
	communication.RegisterService();
	BLEAdapter::AdvertisingConfig config;

	CHECK(communication.StartAdvertising(config) == ResultStatus::ok);
	CHECK(communication.StopAdvertising() == ResultStatus::ok);
	CHECK(!adapter.advertising);

	adapter.Raise(BLEAdapter::Event::Disconnected, commCentral);
	communication.Process();
	CHECK(!adapter.advertising);
}


// The bootloader over the class's link, over the GATT of the table: an erase, an upload and a finalize reach the flash.
TEST_CASE(UploadOverClassGattFinalizes) {
	ResetSystem();
	FillFlash(commFlash, 0xFF);
	commLoader.eraseStatusOverride.reset();
	commLoader.ResetWriteStream();
	commOutcomes = {};
	CommRig rig;
	std::vector<uint8> image = MakeImage(2048, 0x42);

	auto eraseHandle = rig.requester.Requests();
	bool eraseSent = eraseHandle.template Send<BootloaderCommand::erase, &RecordCommStatus<0>>(VUB::NoBody{}).IsOk();
	CHECK(eraseSent);
	CHECK(AwaitComm<0>(rig, 60000, 20));
	CHECK(commOutcomes[0].result == ResultStatus::ok);
	CHECK(commOutcomes[0].status == BootloaderStatus::Success);

	CommImageSource source(image);
	auto uploadHandle = rig.requester.Requests();
	bool uploadSent = uploadHandle.template Send<BootloaderCommand::upload, &RecordCommStatus<1>>(VUB::NoBody{}, source).IsOk();
	CHECK(uploadSent);
	CHECK(AwaitComm<1>(rig, 60000, 20));
	CHECK(commOutcomes[1].result == ResultStatus::ok);
	CHECK(commOutcomes[1].status == BootloaderStatus::Success);

	FinalizeRequest body{};
	body.crc32 = Crc32(image);
	body.size = static_cast<uint32>(image.size());
	auto finalizeHandle = rig.requester.Requests();
	bool finalizeSent = finalizeHandle.template Send<BootloaderCommand::finalize, &RecordCommStatus<2>>(body).IsOk();
	CHECK(finalizeSent);
	CHECK(AwaitComm<2>(rig, 3000, 20));
	CHECK(commOutcomes[2].result == ResultStatus::ok);
	CHECK(commOutcomes[2].status == BootloaderStatus::Success);
	CHECK(FlashRead(commFlash, kFlashBase, image.size()) == image);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("BootloaderVubCommunication");
}
