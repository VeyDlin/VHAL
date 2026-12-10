#include <DemoVubSd/DemoVubSd.h>
#include <BSP.h>
#include <DemoVubSd/Descriptors/VubSdP4Descriptors.h>
#include <DemoVubSd/Storage/SdStorage.h>
#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/USB/Descriptor/USBSerialNumber.h>
#include <Protocols/USB/Device/USBDevice.h>
#include <Protocols/VUB/.tool/common/ActuatorCommands.h>
#include <Protocols/VUB/Files/FileService.h>
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Link/BulkLink.h>
#include <Protocols/VUB/Requests/ReadAheadSource.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/WriteBehindSink.h>
#include <Protocols/VUB/Stack.h>
#include <System/System.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <optional>
#include <span>


namespace DemoVubSd {
	// The ranges of an ASK of a transfer. Three ranges make an ASK of 28 bytes, which is within the 32-byte payload of the stack.
	constexpr uint8 TransferAskRanges = 3;
	// The MAC address is 6 bytes (MAC-48). esp_efuse_mac_get_default() writes it.
	constexpr uint8 MacBytes = 6;
	// The stages of the transfers' reads and writes, 64 KB each. A transfer's parts are staged in one, so the card is read and written in large
	// blocks, not one 2 KB part at a time. The layer runs one send and one receive at once: its Transfers(1) gives one entry to the sends, which
	// the responder counts against that limit (Requests/Responder.h:1545-1557), and one to the receives, a second array of the same size
	// (Requests/Responder.h:1618-1626). So a read stage serves the one download or file get that runs, and a write stage the one upload.
	constexpr std::size_t TransferStageBytes = 65536;
	// The cache line of the P4's internal memory, which a DMA buffer is aligned to: the SDMMC adapter takes a span only when its start and its
	// length are multiples of it (Periphery/Adapter/Port/ESP32/Common/SDMMCAdapterESP.h:346-351, and the IDF check at sdmmc_host.c:1287-1316).
	// The P4 reads its internal memory through the L1 cache, so the line is the L1 data cache line of 64 bytes (cache_ll.h:931-939).
	constexpr std::size_t CacheLineBytes = 64;
	// The longest the loop runs its passes back to back while a transfer is open. The task sleeps 1 ms at least this often, so the idle task
	// runs and the task watchdog is fed during a long transfer.
	constexpr uint64 BusySleepIntervalMilliseconds = 100;
#ifdef CONFIG_VHAL_DEMO_RAW_PSRAM
	// The PSRAM buffer of the raw transfers: 16 MiB, the largest transfer the PC tool sends. A smaller free PSRAM block is taken instead.
	constexpr std::size_t RawPsramBytes = 16U * 1024U * 1024U;
#endif


	// The vendor bulk channel at high speed. The stages are 64 units of 64 bytes, which is 4 KB, or 8 packets of 512 bytes: the high-speed engine
	// refuses a stage that is not a whole number of packets. The ring is copied 512 bytes per critical section. The rings are four stages, so a transfer's packets are buffered while the previous
	// one drains. OUT transfers are whole stages too, which needs the host to end each write with a short or zero-length packet (the PC link does).
	// The stages are aligned to the cache line, so the DMA adapter moves them without its bounce packets.
	using VendorChannel = VendorBulkFunction<16384, 16384, 64, 64, 512, CacheLineBytes>;
	// The link's largest packet is the chain's payload, a PART of the bulk part size with its header (2056 bytes). It is also the bound the
	// stack checks the payload against.
	using BulkLinkType = VUB::BulkLink<VendorChannel, Actuator::BulkPayloadBytes>;
	using DownloadTicket = VUB::Ticket<Actuator::ActuatorFileCommands, Actuator::ActuatorCommand::download>;
	using UploadTicket = VUB::Ticket<Actuator::ActuatorFileCommands, Actuator::ActuatorCommand::upload>;
	using ListTicket = VUB::Ticket<Actuator::ActuatorFileCommands, Actuator::ActuatorCommand::list>;
	using GetTicket = VUB::Ticket<Actuator::ActuatorFileCommands, Actuator::ActuatorCommand::get>;
	using FileServiceType = VUB::FileService<Actuator::ActuatorFileCommands, Actuator::ActuatorCommand::list, Actuator::ActuatorCommand::get>;
	// The card's volume: a FAT module that only reads, so the file service can list and get, and a raw write to the card can never leave it
	// mounted over the new bytes. The FAT sector cache is on because a file get walks the cluster chain: one card read per 128 clusters.
	using VolumeFileSystem = FatFileSystem<512, 4, 2, 128, 256, false, true>;


	// The transfer in progress of each direction. A transfer holds its source or its sink until it ends, so each one keeps the object it reads
	// from or writes to. The memory objects have no default constructor, so they are held in optionals.
	struct TransferSlots {
		DownloadTicket download;
		UploadTicket upload;
		// The get of the file service, kept here as well: the service keeps its ticket private, and the loop needs to know whether a get runs.
		GetTicket get;
		std::optional<VUB::MemorySource> source;
		std::optional<VUB::MemorySink> sink;
		std::optional<VUB::ReadAheadSource> readAhead;
		std::optional<VUB::WriteBehindSink> writeBehind;
	};


	static VendorChannel vendorChannel(VubSdP4Usb::Function(0));
	static std::array<USBFunction*, 1> functions = { &vendorChannel };
	static USBDevice usbDevice(BSP::usbAdapter, VubSdP4Usb::Set, functions);
	// The serial number string, kept in static storage as the device requires: the MAC address as hex text.
	static std::array<uint8, 2 + 4 * MacBytes> serialDescriptor{};
	// The result of starting the USB device, readable in a debugger.
	static volatile ResultStatus usbStartStatus = ResultStatus::notReady;
	static TransferSlots transfers;
	// The stages, in internal memory and aligned to the cache line, so the SDMMC adapter moves them without a bounce buffer. The read stage is
	// the file service's too, as its get reads through it.
	alignas(CacheLineBytes) static std::array<uint8, TransferStageBytes> readStage{};
#ifndef CONFIG_VHAL_DEMO_RAW_PSRAM
	alignas(CacheLineBytes) static std::array<uint8, TransferStageBytes> writeStage{};
#endif
#ifdef CONFIG_VHAL_DEMO_RAW_PSRAM
	// The view of the PSRAM buffer that the raw transfers read and write. It is empty when the allocation failed, and the raw transfers are refused.
	static std::optional<MappedMemory> rawMemory;
#endif
	// The tag of the card's data. It changes with each upload, so a download that resumes after one sees the change.
	static uint32 dataTag = 0;
	// Whether each transfer was open at the last pass of the loop, so the loop prints the end of a transfer once.
	static bool downloadWasOpen = false;
	static bool uploadWasOpen = false;
	// The card's volume and the file service that serves it. The volume is mounted by the first list or get, and is released before a raw
	// upload writes the card, so the next list or get mounts it again.
	static VolumeFileSystem volume;
	static bool volumeMounted = false;
	static FileServiceType fileService(readStage);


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

#ifdef CONFIG_VHAL_DEMO_RAW_PSRAM
		if (!rawMemory.has_value() || body.bytes > rawMemory->GetCapacity()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		// The layer reads the PSRAM directly. A read of mapped memory needs no staging, so there is no read-ahead wrapper.
		transfers.source.emplace(*rawMemory, 0, body.bytes, dataTag);
		transfers.download = ticket;
		if (transfers.download.Send(*transfers.source, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}
#else
		uint32 capacity = GetStorage().GetCapacity();
		if (capacity == 0 || body.bytes > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		transfers.source.emplace(GetStorage(), 0, body.bytes, dataTag);
		transfers.readAhead.emplace(*transfers.source, readStage);
		transfers.download = ticket;
		if (transfers.download.Send(*transfers.readAhead, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}
#endif

		printf("download started, %lu bytes\n", static_cast<unsigned long>(body.bytes));
	}


	// Mounts the card's volume read-only when it is not mounted. A mount that fails is answered by the command, and the next command tries it
	// again. Returns whether the volume is mounted.
	static bool EnsureVolume() {
		if (volumeMounted) {
			return true;
		}

		ResultStatus status = volume.Mount(GetBlockDevice(), MountOptions{.readOnly = true});
		if (status != ResultStatus::ok) {
			printf("volume mount status %lu\n", static_cast<unsigned long>(static_cast<uint32>(status)));
			return false;
		}

		volumeMounted = true;
		fileService.SetFileSystem(&volume);
		printf("volume mounted\n");
		return true;
	}


#ifndef CONFIG_VHAL_DEMO_RAW_PSRAM
	// Takes the volume away before a raw upload writes the card. The service closes its sources first, so a transfer that reads the volume
	// ends with its read error, and then the module unmounts.
	static void ReleaseVolume() {
		if (!volumeMounted) {
			return;
		}

		fileService.SetFileSystem(nullptr);
		static_cast<void>(volume.Unmount());
		volumeMounted = false;
		printf("volume released\n");
	}
#endif


	// A list of a directory of the volume. While an upload writes the card the volume is not read, so the request is busy. The rest is the
	// file service's (VUB::FileService), after the volume is mounted.
	static void OnFileList(ListTicket ticket, const VUB::FilePathBody& body) {
		if (transfers.upload.Open()) {
			static_cast<void>(ticket.Finish(VUB::FileStatus::busy));
			return;
		}

		if (!EnsureVolume()) {
			static_cast<void>(ticket.Finish(VUB::FileStatus::noVolume));
			return;
		}

		fileService.OnList(ticket, body);
	}


	// A get of a file of the volume, with the refusals of OnFileList.
	static void OnFileGet(GetTicket ticket, const VUB::FilePathBody& body) {
		if (transfers.upload.Open() || transfers.get.Open()) {
			static_cast<void>(ticket.Finish(VUB::FileStatus::busy));
			return;
		}

		if (!EnsureVolume()) {
			static_cast<void>(ticket.Finish(VUB::FileStatus::noVolume));
			return;
		}

		fileService.OnGet(ticket, body);
		// The service accepted the get, or answered it and finished the ticket, so the copy is open only while the get runs.
		transfers.get = ticket;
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
#ifdef CONFIG_VHAL_DEMO_RAW_PSRAM
		if (!rawMemory.has_value() || declared > rawMemory->GetCapacity()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		// The layer writes the PSRAM directly, with no write-behind wrapper. The card is not written, so the volume stays mounted.
		dataTag++;
		transfers.sink.emplace(*rawMemory, 0, declared);
		transfers.upload = ticket;
		if (transfers.upload.Receive(*transfers.sink, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}
#else
		uint32 capacity = GetStorage().GetCapacity();
		if (capacity == 0 || declared > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		ReleaseVolume();
		dataTag++;
		transfers.sink.emplace(GetStorage(), 0, declared);
		transfers.writeBehind.emplace(*transfers.sink, writeStage);
		transfers.upload = ticket;
		if (transfers.upload.Receive(*transfers.writeBehind, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}
#endif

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


	// Whether a transfer is open in either direction, or a file get runs. While one does, the loop runs its passes back to back.
	static bool TransferOpen() {
		return transfers.download.Open() || transfers.upload.Open() || transfers.get.Open();
	}


	// The handlers of the stack: the two raw transfers and the file service's list and get. The other commands of the set have no handler, so
	// the layer refuses them.
	using DeviceHandlers = VUB::Handlers<
		VUB::On<Actuator::ActuatorCommand::download, &OnDownload>,
		VUB::On<Actuator::ActuatorCommand::upload, &OnUpload>,
		VUB::On<Actuator::ActuatorCommand::list, &OnFileList>,
		VUB::On<Actuator::ActuatorCommand::get, &OnFileGet>
	>;


	// The chain of the vendor bulk interface: the transfers over the requests layer, with no delivery layer, and a two-byte length prefix. The
	// options are those of the PC's bulk chain (vubcheck --link bulk --target p4), so the two ends agree on the part size. The CRC engine is the
	// one choice that may differ: every engine gives the same CRC.
	using BulkStack = VUB::Stack<+[] {
		return VUB::Builder()
			.Layer<VUB::Requests<Actuator::ActuatorFileCommands, DeviceHandlers>>().Tickets(4).Transfers(1).TransferCrc().TransferCrcEngine(VUB::CrcEngine::slicing).AskRanges(TransferAskRanges).TransferWindow(Actuator::BulkTransferWindow).PartBytes(Actuator::BulkTransferPartBytes)
			.Framing<VUB::LengthPrefix<2>>()
			.Link<BulkLinkType>()
			.MaxPayload(Actuator::BulkPayloadBytes)
			.ReceiveRing(Actuator::BulkReceiveRingBytes)
			.OnReceive<&OnPayload>()
			.Clock<&MicrosecondClock>();
	}>;


	void Run() {
#ifdef CONFIG_VHAL_DEMO_RAW_PSRAM
		// A failed allocation leaves rawMemory empty, and the raw transfers are then refused, as they are while the card is not ready.
		std::size_t rawBytes = std::min(RawPsramBytes, heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
		uint8* rawBlock = static_cast<uint8*>(heap_caps_malloc(rawBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
		if (rawBlock == nullptr) {
			printf("raw psram buffer not allocated\n");
		} else {
			rawMemory.emplace(std::span<uint8>(rawBlock, rawBytes));
			printf("raw psram buffer %lu bytes\n", static_cast<unsigned long>(rawBytes));
		}
#endif
		// A failed initialization is kept, and the transfers are refused until the card is ready.
		ResultStatus storageStatus = InitializeStorage();
		printf("sd init status %lu (0 is ok)\n", static_cast<unsigned long>(static_cast<uint32>(storageStatus)));
		if (storageStatus == ResultStatus::ok) {
			printf("sd capacity %lu blocks, %lu bytes\n", static_cast<unsigned long>(StorageBlockCount()), static_cast<unsigned long>(GetStorage().GetCapacity()));
		}

		static BulkLinkType bulkLink(vendorChannel);
		static BulkStack bulkStack(bulkLink);
		// The session is random on every boot. A run of vubcheck picks its own session from the clock, so each run starts with a value
		// different from the last.
		bulkStack.Requests().SetSession(static_cast<uint16>(esp_random()));

		ResultStatus status = SetMacSerialNumber();
		if (status == ResultStatus::ok) {
			// The HS Type-C enumerates at high speed. A full-speed host or hub gives a full-speed enumeration, which the same descriptor set answers.
			USBDeviceAdapter::Parameters parameters;
			parameters.highSpeed = true;
			status = usbDevice.Start(parameters);
		}

		usbStartStatus = status;
		printf("usb start status %lu (0 is ok)\n", static_cast<unsigned long>(static_cast<uint32>(status)));

		// The time of the last 1 ms sleep, in the System clock, so the busy loop knows when it must sleep again.
		uint64 lastSleepMilliseconds = System::GetMs();
		while (true) {
			usbDevice.Process();
			bulkStack.Process();
			ReportTransferEnds();
			// A 1 ms sleep per pass caps a high-speed transfer far below the bus, so the passes run back to back while a transfer is open. The
			// task still sleeps at least once every 100 ms, so the idle task runs and the task watchdog is fed. The demo always runs under the
			// RTOS, so the sleep is the RTOS one. An interrupt-driven wait is a later change.
			uint64 nowMilliseconds = System::GetMs();
			if (!TransferOpen() || nowMilliseconds - lastSleepMilliseconds >= BusySleepIntervalMilliseconds) {
				OS::RTOS::Sleep(std::chrono::milliseconds(1));
				lastSleepMilliseconds = System::GetMs();
			}
		}
	}
}
