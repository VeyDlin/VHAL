#include <DemoUSBCdc/DemoUSBCdc.h>
#include <BSP.h>
#include <DemoUSBCdc/Descriptors/CdcDescriptors.h>
#include <Drivers/Interface/USB/Class/CDC/CdcAcmFunction.h>
#include <Drivers/Interface/USB/Descriptor/USBSerialNumber.h>
#include <Drivers/Interface/USB/Device/USBDevice.h>
#include <array>
#include <span>
#include <string_view>


namespace DemoUSBCdc {
	// The serial port's receive and transmit rings, in bytes, and the packets of each bulk IN transfer. Each bulk OUT transfer is one
	// packet, so a host write reaches the receive ring whole.
	using ConsolePort = CdcAcmFunction<256, 256, 2>;

	// The longest line the console keeps. A longer line is refused when its end arrives.
	constexpr std::size_t LineCapacity = 64;
	// Bytes read from the port in one main loop pass.
	constexpr uint16 ReadChunk = 64;
	// The LED changes state every half second while no terminal is open, which is a 1 Hz blink.
	constexpr uint64 BlinkHalfPeriodMs = 500;

	constexpr std::string_view HexDigits = "0123456789ABCDEF";
	constexpr std::string_view Banner = "VHAL USB console\r\ntype help for the commands\r\n";
	constexpr std::string_view HelpText =
		"commands:\r\n"
		"  help     lists the commands\r\n"
		"  led on   lights the LED\r\n"
		"  led off  turns the LED off\r\n"
		"  key      prints the key state\r\n"
		"  uptime   prints the milliseconds since start\r\n"
		"  id       prints the device ID and the unique ID\r\n"
		"the LED blinks while no terminal is open\r\n";


	struct LineBuffer {
		std::array<char, LineCapacity> text{};
		std::size_t length = 0;
		bool overflow = false;
	};


	static ConsolePort consolePort(CdcUsb::Function(0));
	static std::array<USBFunction*, 1> functions = { &consolePort };
	static USBDevice usbDevice(BSP::usbAdapter, CdcUsb::Set, functions);
	// The unique ID as the serial number. The descriptor is kept in static storage, as the device requires.
	static std::array<uint8, 2 + 4 * BSP::UniqueIdSize> serialDescriptor{};
	// The result of starting the USB device, readable over SWD.
	static volatile ResultStatus usbStartStatus = ResultStatus::notReady;

	static LineBuffer line;
	// The byte before the current one was a CR, so an LF that follows is the second half of the same line end.
	static bool lastWasCr = false;
	static bool ledCommanded = false;
	static bool blinkOn = false;
	static uint64 nextBlinkMs = 0;
	static bool terminalWasOpen = false;


	// Queues all of the text for the host. The transmit ring takes what it has room for; Process() sends the queued packets, which frees
	// room, so the rest is written as the device sends. The text is dropped when the terminal closes, so a host that has gone does not
	// hold the loop.
	static void WriteText(std::string_view text) {
		std::span<const uint8> rest(reinterpret_cast<const uint8*>(text.data()), text.size());
		while (!rest.empty()) {
			const uint16 written = consolePort.Write(rest);
			rest = rest.subspan(written);
			if (rest.empty() || !consolePort.IsTerminalOpen()) {
				return;
			}

			usbDevice.Process();
		}
	}


	static void WriteLine(std::string_view text) {
		WriteText(text);
		WriteText("\r\n");
	}


	static void WriteDecimal(uint64 value) {
		std::array<char, 20> digits{};
		std::size_t position = digits.size();
		do {
			position--;
			digits[position] = static_cast<char>('0' + value % 10);
			value /= 10;
		} while (value != 0);

		WriteText(std::string_view(digits.data() + position, digits.size() - position));
	}


	// Writes the low digits nibbles of value in hexadecimal, most significant first.
	static void WriteHex(uint32 value, uint8 digits) {
		std::array<char, 8> text{};
		for (uint8 index = 0; index < digits; index++) {
			uint8 shift = static_cast<uint8>((digits - 1 - index) * 4);
			text[index] = HexDigits[(value >> shift) & 0xF];
		}

		WriteText(std::string_view(text.data(), digits));
	}


	static void WriteIds() {
		std::array<uint8, BSP::UniqueIdSize> uniqueId{};
		BSP::ReadUniqueId(uniqueId);

		WriteText("device id 0x");
		WriteHex(DBGMCU->IDCODE & DBGMCU_IDCODE_DEV_ID, 3);
		WriteText("\r\nunique id ");
		for (uint8 byte : uniqueId) {
			WriteHex(byte, 2);
		}

		WriteText("\r\n");
	}


	static void RunCommand(std::string_view command) {
		if (command == "help") {
			WriteText(HelpText);
		} else if (command == "led on") {
			ledCommanded = true;
			WriteLine("led on");
		} else if (command == "led off") {
			ledCommanded = false;
			WriteLine("led off");
		} else if (command == "led") {
			WriteLine("usage: led on or led off");
		} else if (command == "key") {
			WriteLine(BSP::IsKeyPressed() ? "key pressed" : "key released");
		} else if (command == "uptime") {
			WriteText("uptime ");
			WriteDecimal(System::GetMs());
			WriteLine(" ms");
		} else if (command == "id") {
			WriteIds();
		} else {
			WriteText("unknown command: ");
			WriteLine(command);
		}
	}


	// Ends the line being typed: echoes it, then runs it. An empty line is ignored.
	static void EndLine() {
		if (line.overflow) {
			WriteLine("line too long");
		} else if (line.length > 0) {
			std::string_view text(line.text.data(), line.length);
			WriteLine(text);
			RunCommand(text);
		}

		line.length = 0;
		line.overflow = false;
	}


	static void HandleByte(uint8 value) {
		char character = static_cast<char>(value);

		// The LF of a CR LF pair ends no line: the CR has already ended it.
		if (character == '\n' && lastWasCr) {
			lastWasCr = false;
			return;
		}

		lastWasCr = character == '\r';
		if (character == '\r' || character == '\n') {
			EndLine();
			return;
		}

		if (line.length < LineCapacity) {
			line.text[line.length] = character;
			line.length++;
		} else {
			line.overflow = true;
		}
	}


	static void ReadInput() {
		std::array<uint8, ReadChunk> buffer{};
		uint16 count = consolePort.Read(buffer);
		for (uint16 index = 0; index < count; index++) {
			HandleByte(buffer[index]);
		}
	}


	// Prints the banner when a terminal opens (DTR goes high).
	static void CheckTerminal() {
		bool open = consolePort.IsTerminalOpen();
		if (open && !terminalWasOpen) {
			WriteText(Banner);
		}

		terminalWasOpen = open;
	}


	// With a terminal open the LED follows the led command. Without one it blinks at 1 Hz.
	static void UpdateLed(uint64 nowMs) {
		if (consolePort.IsTerminalOpen()) {
			BSP::SetLed(ledCommanded);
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


	void Run() {
		ResultStatus status = SetUniqueSerialNumber();
		if (status == ResultStatus::ok) {
			USBDeviceAdapter::Parameters parameters;
			status = usbDevice.Start(parameters);
		}

		usbStartStatus = status;

		while (true) {
			usbDevice.Process();
			CheckTerminal();
			ReadInput();
			UpdateLed(System::GetMs());
		}
	}
}
