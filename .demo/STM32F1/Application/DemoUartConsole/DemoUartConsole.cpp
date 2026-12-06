#include <DemoUartConsole/DemoUartConsole.h>
#include <BSP.h>
#include <DemoUartConsole/Console/UartPrint.h>
#include <Utilities/CommandLine/CommandHelp.h>
#include <Utilities/CommandLine/CommandLine.h>
#include <Utilities/CommandLine/CommandSet.h>
#include <array>


namespace DemoUartConsole {
	// The LED changes state every half second while the led command is blink, which is a 1 Hz blink.
	constexpr uint64 BlinkHalfPeriodMs = 500;


	// What the LED command selects. The led commands set it, and the main loop follows it.
	enum class LedMode {
		Blink,
		On,
		Off
	};


	// What the commands act on. The console keeps a reference to it, so it is static.
	struct DemoContext {
		LedMode ledMode = LedMode::Blink;
	};


	static UartPrint printer(BSP::consoleSerial);
	static DemoContext context;
	static bool blinkOn = false;
	static uint64 nextBlinkMs = 0;


	static ResultStatus LedOn(CommandCall<DemoContext> call) {
		call.app.ledMode = LedMode::On;
		call.out.WriteLine("led on");
		return ResultStatus::ok;
	}


	static ResultStatus LedOff(CommandCall<DemoContext> call) {
		call.app.ledMode = LedMode::Off;
		call.out.WriteLine("led off");
		return ResultStatus::ok;
	}


	static ResultStatus LedBlink(CommandCall<DemoContext> call) {
		call.app.ledMode = LedMode::Blink;
		call.out.WriteLine("led blink");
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


	// The led group: led on, led off and led blink.
	using LedCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Command("on", "lights the LED", &LedOn)
			.Command("off", "turns the LED off", &LedOff)
			.Command("blink", "blinks the LED at 1 Hz", &LedBlink);
	}>;


	// The commands. help is the Help module's, listed with the console, so it is not a command here. The set has no Default(), so the
	// console prints the library's standard text for the events: the banner, unknown commands, a group without a subcommand, argument
	// errors, Ctrl+C and lost input.
	using DemoCommandSet = CommandSet<+[] {
		return CommandSetBuilder()
			.Group<LedCommandSet>("led", "the LED: led on, led off, led blink")
			.Command("uptime", "prints the milliseconds since start", &UptimeCommand)
			.Command("id", "prints the device ID and the unique ID", &IdCommand);
	}>;


	// The console: the commands and the Help module. Its input is the byte stream that Run() moves from BSP::consoleInput.
	static CommandLine<DemoCommandSet, DemoContext, Help> console(context, printer);


	// The LED follows the led command. In blink mode it toggles every BlinkHalfPeriodMs.
	static void UpdateLed(uint64 nowMs) {
		if (context.ledMode == LedMode::On) {
			BSP::SetLed(true);
			return;
		}

		if (context.ledMode == LedMode::Off) {
			BSP::SetLed(false);
			return;
		}

		if (nowMs >= nextBlinkMs) {
			blinkOn = !blinkOn;
			nextBlinkMs = nowMs + BlinkHalfPeriodMs;
		}

		BSP::SetLed(blinkOn);
	}


	// Moves the bytes the receive interrupt stored into the console. The console runs its lines in Process.
	static void ReadInput() {
		while (true) {
			Result<uint8> data = BSP::consoleInput.Pop();
			if (!data.IsOk()) {
				return;
			}

			console.Feed(data.Value());
		}
	}


	void Run() {
		// The USART has no modem line to say a terminal is open, so the console is open from the start.
		console.SetTerminalOpen(true);

		while (true) {
			ReadInput();
			console.Process();
			UpdateLed(System::GetMs());
		}
	}
}
