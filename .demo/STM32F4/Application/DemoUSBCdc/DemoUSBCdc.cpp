#include <DemoUSBCdc/DemoUSBCdc.h>
#include <BSP.h>
#include <DemoUSBCdc/Console/CdcPrint.h>
#include <DemoUSBCdc/Descriptors/CdcDescriptors.h>
#include <Protocols/USB/Class/CDC/CdcAcmFunction.h>
#include <Protocols/USB/Descriptor/USBSerialNumber.h>
#include <Protocols/USB/Device/USBDevice.h>
#include <Utilities/CommandLine/CommandHelp.h>
#include <Utilities/CommandLine/CommandLine.h>
#include <Utilities/CommandLine/CommandSet.h>
#ifdef VHAL_DEMO_PSRAM
#include <DemoPsram/PsramTest.h>
#endif
#ifdef VHAL_DEMO_FLASH
#include <DemoFlash/FlashTest.h>
#endif
#include <array>
#include <span>
#include <string_view>


namespace DemoUSBCdc {
	// Bytes read from the port in one main loop pass.
	constexpr uint16 ReadChunk = 64;
	// The LED changes state every half second while no terminal is open, which is a 1 Hz blink.
	constexpr uint64 BlinkHalfPeriodMs = 500;


	// What the commands act on. The console keeps a reference to it, so it is static.
	struct DemoContext {
		bool ledCommanded = false;
	};


	static ConsolePort consolePort(CdcUsb::Function(0));
	static CdcPrint printer(consolePort);
	static std::array<USBFunction*, 1> functions = { &consolePort };
	static USBDevice usbDevice(BSP::usbAdapter, CdcUsb::Set, functions);
	// The unique ID as the serial number. The descriptor is kept in static storage, as the device requires.
	static std::array<uint8, 2 + 4 * BSP::UniqueIdSize> serialDescriptor{};
	// The result of starting the USB device, readable over SWD.
	static volatile ResultStatus usbStartStatus = ResultStatus::notReady;

	static DemoContext context;
	static bool blinkOn = false;
	static uint64 nextBlinkMs = 0;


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


#ifdef VHAL_DEMO_PSRAM
	// The PSRAM board check. The PSRAM target adds it; the default demo does not compile it.
	static ResultStatus PsramCommand(CommandCall<DemoContext> call) {
		return DemoPsram::Run(call.out);
	}
#endif


#ifdef VHAL_DEMO_FLASH
	// The internal flash board check on sectors 5 to 7. The flash target adds it; the default demo does not compile it.
	static ResultStatus FlashCommand(CommandCall<DemoContext> call) {
		return DemoFlash::Run(call.out);
	}
#endif


	// The led group: led on and led off.
	using LedCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Command("on", "lights the LED", &LedOn)
			.Command("off", "turns the LED off", &LedOff);
	}>;


	// The commands. help is the Help module's, listed with the console, so it is not a command here. The set has no Default(), so the
	// console prints the library's standard text for the events: the banner, unknown commands, a group without a subcommand, argument
	// errors, Ctrl+C and lost input.
	using DemoCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Group<LedCommandSet>("led", "the LED: led on, led off")
			.Command("key", "prints the key state", &KeyCommand)
			.Command("uptime", "prints the milliseconds since start", &UptimeCommand)
			.Command("id", "prints the device ID and the unique ID", &IdCommand)
#ifdef VHAL_DEMO_PSRAM
			.Command("psram", "reads the PSRAM and tests a 4 KiB pattern", &PsramCommand)
#endif
#ifdef VHAL_DEMO_FLASH
			.Command("flash", "erases sector 5, programs a 4 KiB pattern and checks it", &FlashCommand)
#endif
			;
	}>;


	// The console: the commands, the Help module, and the input ring. ReadInput feeds at most ReadChunk (64) bytes per pass, the size of
	// one full-speed bulk packet, so the 128-byte ring holds two passes of input before the console runs its lines.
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


	// The MCU's unique ID as the serial number, so each board keeps its number and several boards are told apart.
	static ResultStatus SetUniqueSerialNumber() {
		std::array<uint8, BSP::UniqueIdSize> uniqueId{};
		BSP::ReadUniqueId(uniqueId);

		ResultStatus status = MakeUSBSerialNumberDescriptor(uniqueId, serialDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		return usbDevice.SetSerialNumber(serialDescriptor);
	}


	// Moves the bytes the port received into the console. The console runs its lines in Process.
	static void ReadInput() {
		std::array<uint8, ReadChunk> buffer{};
		uint16 count = consolePort.Read(buffer);
		for (uint16 index = 0; index < count; index++) {
			console.Feed(buffer[index]);
		}
	}


	void Run() {
		ResultStatus status = SetUniqueSerialNumber();
		if (status == ResultStatus::ok) {
			USBDeviceAdapter::Parameters parameters;
			status = usbDevice.Start(parameters);
		}

		usbStartStatus = status;

		while (true) {
			usbDevice.Process();
			console.SetTerminalOpen(consolePort.IsTerminalOpen());
			ReadInput();
			console.Process();
			UpdateLed(System::GetMs());
		}
	}
}
