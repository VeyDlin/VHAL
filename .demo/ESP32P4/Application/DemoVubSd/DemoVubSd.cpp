#include <DemoVubSd/DemoVubSd.h>
#include <BSP.h>
#include <DemoVubSd/Descriptors/VubSdP4Descriptors.h>
#include <DemoVubSd/Storage/SdStorage.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/USB/Descriptor/USBSerialNumber.h>
#include <Protocols/USB/Device/USBDevice.h>
#include <Protocols/VUB/.tool/common/ActuatorCommands.h>
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BulkLink.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Stack.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <array>
#include <cstdio>
#include <optional>
#include <span>


namespace DemoVubSd {
	// The ranges of an ASK of a transfer. Three ranges make an ASK of 28 bytes, which is within the 32-byte payload of the stack.
	constexpr uint8 TransferAskRanges = 3;
	// The MAC address is 6 bytes (MAC-48). esp_efuse_mac_get_default() writes it.
	constexpr uint8 MacBytes = 6;


	// The vendor bulk channel: a 512-byte transmit ring and a 512-byte receive ring, with transfers of four packets, as the other demos have it.
	using VendorChannel = VendorBulkFunction<512, 512, 4>;
	// The link's largest packet holds the largest frame: the payload, the delivery layer's header and the two-byte length prefix. It is the
	// size of the vendor function's buffers.
	using BulkLinkType = VUB::BulkLink<VendorChannel, 512>;
	// The delivery layer of the bulk chain, with room for its larger payload (the same as vubcheck's).
	using BulkReliable = VUB::ReliableOf<Actuator::BulkPayloadBytes, 4>;
	using DownloadTicket = VUB::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::download>;
	using UploadTicket = VUB::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::upload>;


	// The transfer in progress of each direction. A transfer holds its source or its sink until it ends, so each one keeps the object it reads
	// from or writes to. The memory objects have no default constructor, so they are held in optionals.
	struct TransferSlots {
		DownloadTicket download;
		UploadTicket upload;
		std::optional<VUB::MemorySource> source;
		std::optional<VUB::MemorySink> sink;
	};


	static VendorChannel vendorChannel(VubSdP4Usb::Function(0));
	static std::array<USBFunction*, 1> functions = { &vendorChannel };
	static USBDevice usbDevice(BSP::usbAdapter, VubSdP4Usb::Set, functions);
	// The serial number string, kept in static storage as the device requires: the MAC address as hex text.
	static std::array<uint8, 2 + 4 * MacBytes> serialDescriptor{};
	// The result of starting the USB device, readable in a debugger.
	static volatile ResultStatus usbStartStatus = ResultStatus::notReady;
	static TransferSlots transfers;
	// The tag of the card's data. It changes with each upload, so a download that resumes after one sees the change.
	static uint32 dataTag = 0;
	// Whether each transfer was open at the last pass of the loop, so the loop prints the end of a transfer once.
	static bool downloadWasOpen = false;
	static bool uploadWasOpen = false;


	// The microsecond clock of the stack: the low 32 bits of the ESP timer, which counts from boot. The stack takes wrap-safe differences of it.
	static uint32 MicrosecondClock() {
		return static_cast<uint32>(esp_timer_get_time());
	}


	// Gives the device its serial number string from the chip's base MAC address (factory-programmed in eFuse). Called once, before the first
	// Start(). The same chip always gives the same text, so the host finds the device again after a reboot.
	static ResultStatus SetMacSerialNumber() {
		std::array<uint8, MacBytes> mac{};
		if (esp_efuse_mac_get_default(mac.data()) != ESP_OK) {
			return ResultStatus::notReady;
		}

		ResultStatus status = MakeUSBSerialNumberDescriptor(mac, serialDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		return usbDevice.SetSerialNumber(serialDescriptor);
	}


	// A download of the request's size from offset 0 of the card. A request while the download slot runs one is busy. A request the card cannot
	// serve (not ready, or larger than the card) or the layer cannot send is refused.
	static void OnDownload(DownloadTicket ticket, const Actuator::SizeBody& body) {
		if (transfers.download.Open()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
			return;
		}

		uint32 capacity = GetStorage().GetCapacity();
		if (capacity == 0 || body.bytes > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		transfers.source.emplace(GetStorage(), 0, body.bytes, dataTag);
		transfers.download = ticket;
		if (transfers.download.Send(*transfers.source, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		printf("download started, %lu bytes\n", static_cast<unsigned long>(body.bytes));
	}


	// An upload of the size the ticket declares, written from offset 0 of the card. The refusals are those of OnDownload, and the size must fit
	// the card.
	static void OnUpload(UploadTicket ticket, const Actuator::SizeBody& body) {
		(void)body;
		if (transfers.upload.Open()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
			return;
		}

		uint32 declared = ticket.Declared().size;
		uint32 capacity = GetStorage().GetCapacity();
		if (capacity == 0 || declared > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		dataTag++;
		transfers.sink.emplace(GetStorage(), 0, declared);
		transfers.upload = ticket;
		if (transfers.upload.Receive(*transfers.sink, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		printf("upload started, %lu bytes\n", static_cast<unsigned long>(declared));
	}


	// The payloads the requests layer does not take. The transfer check sends none, so they are dropped.
	static void OnPayload(const VUB::Meta&, std::span<const uint8> payload) {
		(void)payload;
	}


	// Prints once when a transfer that was open at the last pass is closed. A transfer ends in the stack's Process(), so the end is seen here.
	static void ReportTransferEnds() {
		bool downloadOpen = transfers.download.Open();
		if (downloadWasOpen && !downloadOpen) {
			printf("download ended\n");
		}

		downloadWasOpen = downloadOpen;

		bool uploadOpen = transfers.upload.Open();
		if (uploadWasOpen && !uploadOpen) {
			printf("upload ended\n");
		}

		uploadWasOpen = uploadOpen;
	}


	// The handlers of the stack: the two transfers. The other commands of the set have no handler, so the layer refuses them.
	using DeviceHandlers = VUB::Handlers<
		VUB::On<Actuator::ActuatorCommand::download, &OnDownload>,
		VUB::On<Actuator::ActuatorCommand::upload, &OnUpload>
	>;


	// The chain of the vendor bulk interface: the transfers over the requests layer, over Reliable, with a two-byte length prefix. The options
	// are those of the PC's bulk chain (vubcheck --link bulk --target p4), so the two ends agree on the part size and the window.
	using BulkStack = VUB::Stack<+[] {
		return VUB::Builder()
			.Layer<VUB::Requests<Actuator::ActuatorCommands, DeviceHandlers>>().Tickets(4).Transfers(1).TransferCrc().AskRanges(TransferAskRanges).PartBytes(Actuator::BulkTransferPartBytes)
			.Layer<BulkReliable>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(Actuator::BulkPayloadBytes)
			.Framing<VUB::LengthPrefix<2>>()
			.Link<BulkLinkType>()
			.MaxPayload(Actuator::BulkPayloadBytes)
			.OnReceive<&OnPayload>()
			.Clock<&MicrosecondClock>();
	}>;


	void Run() {
		// A failed initialization is kept, and the transfers are refused until the card is ready.
		ResultStatus storageStatus = InitializeStorage();
		printf("sd init status %lu (0 is ok)\n", static_cast<unsigned long>(static_cast<uint32>(storageStatus)));
		if (storageStatus == ResultStatus::ok) {
			printf("sd capacity %lu blocks, %lu bytes\n", static_cast<unsigned long>(StorageBlockCount()), static_cast<unsigned long>(GetStorage().GetCapacity()));
		}

		static BulkLinkType bulkLink(vendorChannel);
		static BulkStack bulkStack(bulkLink);
		// The session is random on every boot. A run of vubcheck picks its own random session, so each run starts with a fresh one.
		bulkStack.Find<BulkReliable>().SetSession(static_cast<uint16>(esp_random()));

		ResultStatus status = SetMacSerialNumber();
		if (status == ResultStatus::ok) {
			USBDeviceAdapter::Parameters parameters;
			status = usbDevice.Start(parameters);
		}

		usbStartStatus = status;
		printf("usb start status %lu (0 is ok)\n", static_cast<unsigned long>(static_cast<uint32>(status)));

		while (true) {
			usbDevice.Process();
			bulkStack.Process();
			ReportTransferEnds();
			// vTaskDelay(1) yields each pass. It is 1 ms at CONFIG_FREERTOS_HZ=1000 (sdkconfig.defaults), so the idle task runs and the task
			// watchdog is fed. This version polls at that rate; an interrupt-driven wait is a later change.
			vTaskDelay(1);
		}
	}
}
