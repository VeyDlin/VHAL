#include <DemoVubPsram/DemoVubPsram.h>
#include <BSP.h>
#include <DemoVubPsram/Clock/WrappingClock.h>
#include <DemoVubPsram/Console/CdcPrint.h>
#include <DemoVubPsram/Descriptors/VubPsramF411Descriptors.h>
#include <DemoVubPsram/Storage/PsramStorage.h>
#include <Protocols/USB/Class/CDC/CdcAcmFunction.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/USB/Descriptor/USBSerialNumber.h>
#include <Protocols/USB/Device/USBDevice.h>
#include <Protocols/VUB/.tool/common/ActuatorCommands.h>
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Link/BulkLink.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/CommandLine/CommandHelp.h>
#include <Utilities/CommandLine/CommandLine.h>
#include <Utilities/CommandLine/CommandSet.h>
#include <array>
#include <optional>
#include <span>


namespace DemoVubPsram {
	// Bytes read from the console port in one main loop pass.
	constexpr uint16 ReadChunk = 64;
	// The LED changes state every half second while no terminal is open, which is a 1 Hz blink.
	constexpr uint64 BlinkHalfPeriodMs = 500;
	// The ranges of an ASK of a transfer. Three ranges make an ASK of 28 bytes, which is within the 32-byte payload of the stack.
	constexpr uint8 TransferAskRanges = 3;


	// The vendor bulk channel: 4 KB transmit and receive rings, with IN transfers of 16 packets (1024 bytes at the 64-byte packets of the engine).
	// OUT transfers are 16 packets too, which needs the host to end each write with a short or zero-length packet (the PC link does).
	using VendorChannel = VendorBulkFunction<4096, 4096, 16, 16>;
	// The link's largest packet is the chain's payload, a PART of the bulk part size with its header (2056 bytes). It is also the bound the
	// stack checks the payload against.
	using BulkLinkType = VUB::BulkLink<VendorChannel, Actuator::BulkPayloadBytes>;
	using DownloadTicket = VUB::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::download>;
	using UploadTicket = VUB::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::upload>;


	// What the console's commands act on. The console keeps a reference to it, so it is static.
	struct DemoContext {
		bool ledCommanded = false;
	};


	// The transfer in progress of each direction. A transfer holds its source or its sink until it ends, so each one keeps the object it reads
	// from or writes to. The memory objects have no default constructor, so they are held in optionals.
	struct TransferSlots {
		DownloadTicket download;
		UploadTicket upload;
		std::optional<VUB::MemorySource> source;
		std::optional<VUB::MemorySink> sink;
	};


	static ConsolePort consolePort(VubPsramF411Usb::Function(0));
	static CdcPrint printer(consolePort);
	static VendorChannel vendorChannel(VubPsramF411Usb::Function(1));
	static std::array<USBFunction*, 2> functions = { &consolePort, &vendorChannel };
	static USBDevice usbDevice(BSP::usbAdapter, VubPsramF411Usb::Set, functions);
	// The unique ID as the serial number, kept in static storage as the device requires.
	static std::array<uint8, 2 + 4 * BSP::UniqueIdSize> serialDescriptor{};
	// The result of starting the USB device, readable over SWD.
	static volatile ResultStatus usbStartStatus = ResultStatus::notReady;
	// The microsecond clock of the stack: the cycle counter with its wraps counted (WrappingClock).
	static WrappingClock cycleClock;
	static TransferSlots transfers;
	// The tag of the PSRAM's data. It changes with each upload, so a download that resumes after one sees the change.
	static uint32 dataTag = 0;

	static DemoContext context;
	static bool blinkOn = false;
	static uint64 nextBlinkMs = 0;


	// The microsecond clock of the stack. The receive interrupt of the bulk link does not read it, but the critical section is kept, so the
	// read is safe whichever context calls it.
	static uint32 MicrosecondClock() {
		System::CriticalSection(true);
		uint32 microseconds = cycleClock.Microseconds(System::GetCoreTick(), System::GetCoreClock() / 1000000U);
		System::CriticalSection(false);
		return microseconds;
	}


	// The cycle counter that MicrosecondClock reads. System::Init() enables it already; this repeats the setting, so the clock does not
	// depend on the order of the BSP steps.
	static void EnableCycleCounter() {
		CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
		DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	}


	// The session of the delivery layer. The STM32F411 has no RNG, so the session is the unique ID folded to 32 bits and mixed with the cycle
	// counter. Two boots of one board can give the same value, so the session does not change on every boot. A run of vubcheck picks its own
	// session from the clock, so each run starts with a value different from the last one on the PC side.
	static uint16 MakeSession() {
		std::array<uint8, BSP::UniqueIdSize> uniqueId{};
		BSP::ReadUniqueId(uniqueId);
		uint32 idFold = 0;
		for (uint8 byte : uniqueId) {
			idFold = idFold * 31U + byte;
		}

		return static_cast<uint16>(idFold ^ System::GetCoreTick());
	}


	// Gives the device its serial number string from the unique ID. Called once, before the first Start().
	static ResultStatus SetUniqueSerialNumber() {
		std::array<uint8, BSP::UniqueIdSize> uniqueId{};
		BSP::ReadUniqueId(uniqueId);

		ResultStatus status = MakeUSBSerialNumberDescriptor(uniqueId, serialDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		return usbDevice.SetSerialNumber(serialDescriptor);
	}


	// A download of the request's size from offset 0 of the PSRAM. A request while the download slot runs one is busy. A request the PSRAM cannot
	// serve (not ready, or larger than the part) or the layer cannot send is refused.
	static void OnDownload(DownloadTicket ticket, const Actuator::SizeBody& body) {
		if (transfers.download.Open()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
			return;
		}

		uint32 capacity = GetPsram().GetCapacity();
		if (capacity == 0 || body.bytes > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		transfers.source.emplace(GetPsram(), 0, body.bytes, dataTag);
		transfers.download = ticket;
		if (transfers.download.Send(*transfers.source, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
		}
	}


	// An upload of the size the ticket declares, written from offset 0 of the PSRAM. The refusals are those of OnDownload, and the size must fit
	// the part.
	static void OnUpload(UploadTicket ticket, const Actuator::SizeBody& body) {
		(void)body;
		if (transfers.upload.Open()) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
			return;
		}

		uint32 declared = ticket.Declared().size;
		uint32 capacity = GetPsram().GetCapacity();
		if (capacity == 0 || declared > capacity) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
			return;
		}

		dataTag++;
		transfers.sink.emplace(GetPsram(), 0, declared);
		transfers.upload = ticket;
		if (transfers.upload.Receive(*transfers.sink, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
		}
	}


	// The payloads the requests layer does not take. The transfer check sends none, so they are dropped.
	static void OnPayload(const VUB::Meta&, std::span<const uint8> payload) {
		(void)payload;
	}


	// The handlers of the stack: the two transfers. The other commands of the set have no handler, so the layer refuses them.
	using DeviceHandlers = VUB::Handlers<
		VUB::On<Actuator::ActuatorCommand::download, &OnDownload>,
		VUB::On<Actuator::ActuatorCommand::upload, &OnUpload>
	>;


	// The chain of the vendor bulk interface: the transfers over the requests layer, with no delivery layer, and a two-byte length prefix. The
	// options are those of the PC's bulk chain (vubcheck --link bulk --target f411), so the two ends agree on the part size and the CRC engine.
	using BulkStack = VUB::Stack<+[] {
		return VUB::Builder()
			.Layer<VUB::Requests<Actuator::ActuatorCommands, DeviceHandlers>>().Tickets(4).Transfers(1).TransferCrc().TransferCrcEngine(VUB::CrcEngine::table).AskRanges(TransferAskRanges).TransferWindow(Actuator::BulkTransferWindow).PartBytes(Actuator::BulkTransferPartBytes)
			.Framing<VUB::LengthPrefix<2>>()
			.Link<BulkLinkType>()
			.MaxPayload(Actuator::BulkPayloadBytes)
			.ReceiveRing(Actuator::BulkReceiveRingBytes)
			.OnReceive<&OnPayload>()
			.Clock<&MicrosecondClock>();
	}>;


	// The PSRAM's state for the console: the result of its initialization and its capacity. A transfer is refused while the capacity is 0.
	static ResultStatus PsramCommand(CommandCall<DemoContext> call) {
		call.out.Write("psram init 0x");
		call.out.Write(static_cast<uint32>(PsramInitializationStatus()), Print::Format::Hex);
		call.out.Line();
		call.out.Write("psram capacity ");
		call.out.WriteLine(GetPsram().GetCapacity());
		return ResultStatus::ok;
	}


	static ResultStatus LedOn(CommandCall<DemoContext> call) {
		call.app.ledCommanded = true;
		call.out.WriteLine("led on");
		return ResultStatus::ok;
	}


	static ResultStatus LedOff(CommandCall<DemoContext> call) {
		call.app.ledCommanded = false;
		call.out.WriteLine("led off");
		return ResultStatus::ok;
	}


	static ResultStatus KeyCommand(CommandCall<DemoContext> call) {
		call.out.WriteLine(BSP::IsKeyPressed() ? "key pressed" : "key released");
		return ResultStatus::ok;
	}


	static ResultStatus UptimeCommand(CommandCall<DemoContext> call) {
		call.out.Write("uptime ");
		call.out.Write(System::GetMs());
		call.out.WriteLine(" ms");
		return ResultStatus::ok;
	}


	// One byte of the unique ID as two hexadecimal digits.
	static void WriteHexByte(Print& out, uint8 byte) {
		if (byte < 0x10) {
			out.Write("0");
		}

		out.Write(byte, Print::Format::Hex);
	}


	static ResultStatus IdCommand(CommandCall<DemoContext> call) {
		std::array<uint8, BSP::UniqueIdSize> uniqueId{};
		BSP::ReadUniqueId(uniqueId);

		call.out.Write("device id 0x");
		call.out.Write(static_cast<uint32>(DBGMCU->IDCODE & DBGMCU_IDCODE_DEV_ID), Print::Format::Hex);
		call.out.Write("\r\nunique id ");
		for (uint8 byte : uniqueId) {
			WriteHexByte(call.out, byte);
		}

		call.out.Line();
		return ResultStatus::ok;
	}


	// The led group: led on and led off.
	using LedCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Command("on", "lights the LED", &LedOn)
			.Command("off", "turns the LED off", &LedOff);
	}>;


	// The commands. help is the Help module's, listed with the console. The set has no Default(), so the console prints the library's
	// standard text for the events.
	using DemoCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Group<LedCommandSet>("led", "the LED: led on, led off")
			.Command("key", "prints the key state", &KeyCommand)
			.Command("uptime", "prints the milliseconds since start", &UptimeCommand)
			.Command("id", "prints the device ID and the unique ID", &IdCommand)
			.Command("psram", "prints the PSRAM's init status and capacity", &PsramCommand);
	}>;


	// The console: the commands, the Help module, and the input ring. ReadInput feeds at most ReadChunk (64) bytes per pass, the size of one
	// full-speed bulk packet, so the 128-byte ring holds two passes of input before the console runs its lines.
	static CommandLine<DemoCommandSet, DemoContext, InputRing<128>, Help> console(context, printer);


	// With a terminal open the LED follows the led command. Without one it blinks at 1 Hz.
	static void UpdateLed(uint64 nowMs) {
		if (consolePort.IsTerminalOpen()) {
			BSP::SetLed(context.ledCommanded);
			return;
		}

		if (nowMs >= nextBlinkMs) {
			blinkOn = !blinkOn;
			nextBlinkMs = nowMs + BlinkHalfPeriodMs;
		}

		BSP::SetLed(blinkOn);
	}


	// Moves the bytes the console port received into the console. The console runs its lines in Process.
	static void ReadInput() {
		std::array<uint8, ReadChunk> buffer{};
		uint16 count = consolePort.Read(buffer);
		for (uint16 index = 0; index < count; index++) {
			console.Feed(buffer[index]);
		}
	}


	void Run() {
		EnableCycleCounter();
		// A failed initialization is kept for the psram command, and the transfers are refused until the part is ready.
		static_cast<void>(InitializePsram());

		static BulkLinkType bulkLink(vendorChannel);
		static BulkStack bulkStack(bulkLink);
		bulkStack.Requests().SetSession(MakeSession());

		ResultStatus status = SetUniqueSerialNumber();
		if (status == ResultStatus::ok) {
			USBDeviceAdapterF4::Parameters parameters;
			status = usbDevice.Start(parameters);
		}

		usbStartStatus = status;

		while (true) {
			usbDevice.Process();
			console.SetTerminalOpen(consolePort.IsTerminalOpen());
			ReadInput();
			console.Process();
			bulkStack.Process();
			UpdateLed(System::GetMs());
		}
	}
}
