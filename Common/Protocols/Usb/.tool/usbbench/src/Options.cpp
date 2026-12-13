#include "Options.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "BenchProtocol.h"

namespace {

// What the word after the command means. Commands take no word, a byte count, a time in ms or a source name.
enum class ArgumentKind : std::uint8_t {
	None,
	Bytes,
	FlashBytes,
	Milliseconds,
	SourceName
};

// Largest FillFlash length: the whole flash, in bytes.
const std::uint64_t flashMaximumBytes = static_cast<std::uint64_t>(BenchProtocol::FlashMaximumBlocks) * BenchProtocol::FlashBlockBytes;


// Parses a decimal number with an optional k, m or g suffix (binary multiples).
bool ParseNumber(const std::string& text, std::uint64_t& value) {
	const std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max();
	std::size_t position = 0;
	std::uint64_t number = 0;
	while (position < text.size() && std::isdigit(static_cast<unsigned char>(text[position])) != 0) {
		std::uint64_t digit = static_cast<std::uint64_t>(text[position] - '0');
		if (number > (maximum - digit) / 10) {
			return false;
		}

		number = number * 10 + digit;
		position++;
	}

	if (position == 0) {
		return false;
	}

	std::uint64_t multiplier = 1;
	if (position < text.size()) {
		if (position + 1 != text.size()) {
			return false;
		}

		int suffix = std::tolower(static_cast<unsigned char>(text[position]));
		if (suffix == 'k') {
			multiplier = 1024;
		} else if (suffix == 'm') {
			multiplier = 1024 * 1024;
		} else if (suffix == 'g') {
			multiplier = 1024ULL * 1024 * 1024;
		} else {
			return false;
		}
	}

	if (number > maximum / multiplier) {
		return false;
	}

	value = number * multiplier;
	return true;
}


bool ParseBackend(const std::string& text, BackendKind& kind) {
	if (text == "libusb") {
		kind = BackendKind::LibUsb;
		return true;
	}

	if (text == "winusb") {
		kind = BackendKind::WinUsb;
		return true;
	}

	return false;
}


bool ParseSourceName(const std::string& text, BenchProtocol::Source& source) {
	if (text == "ram") {
		source = BenchProtocol::Source::Ram;
		return true;
	}

	if (text == "flash") {
		source = BenchProtocol::Source::Flash;
		return true;
	}

	return false;
}


// Sizes of bulk data must be whole packets, so that the device and both backends see the same transfer boundaries.
bool CheckBulkBytes(std::uint64_t bytes, std::string& error) {
	if (bytes == 0) {
		error = "the byte count must be greater than 0";
		return false;
	}

	if (bytes % BenchProtocol::BulkPacketSize != 0) {
		error = "the byte count must be a multiple of " + std::to_string(BenchProtocol::BulkPacketSize);
		return false;
	}

	return true;
}


// FillFlash works in whole flash blocks, and the flash has a fixed size, so the length is checked against both.
bool CheckFlashBytes(std::uint64_t bytes, std::string& error) {
	if (bytes == 0) {
		error = "the byte count must be greater than 0";
		return false;
	}

	if (bytes % BenchProtocol::FlashBlockBytes != 0) {
		error = "the byte count must be a multiple of " + std::to_string(BenchProtocol::FlashBlockBytes);
		return false;
	}

	if (bytes > flashMaximumBytes) {
		error = "the byte count must be at most " + std::to_string(flashMaximumBytes) + " (the whole flash)";
		return false;
	}

	return true;
}


// The --serial and --all rules. They can only be checked once the command is known.
bool CheckDeviceChoice(const Options& options, std::string& error) {
	if (options.allDevices && !options.serial.empty()) {
		error = "--all and --serial cannot be used together: --all already takes every device";
		return false;
	}

	if (options.command == Command::List && (options.allDevices || !options.serial.empty())) {
		error = "list takes no --serial or --all: it shows every attached device";
		return false;
	}

	bool measuring = options.command == Command::In
		|| options.command == Command::Out
		|| options.command == Command::Loopback
		|| options.command == Command::SourceSink;
	if (options.allDevices && !measuring) {
		error = "--all works with in, out, loopback and sourcesink; info, counters, reconnect, fillflash and source act on one device";
		return false;
	}

	return true;
}


bool ParseCommandName(const std::string& name, Command& command, ArgumentKind& argument) {
	argument = ArgumentKind::None;
	if (name == "list") {
		command = Command::List;
		return true;
	}

	if (name == "info") {
		command = Command::Info;
		return true;
	}

	if (name == "counters") {
		command = Command::Counters;
		return true;
	}

	if (name == "in") {
		command = Command::In;
		argument = ArgumentKind::Bytes;
		return true;
	}

	if (name == "out") {
		command = Command::Out;
		argument = ArgumentKind::Bytes;
		return true;
	}

	if (name == "loopback") {
		command = Command::Loopback;
		argument = ArgumentKind::Bytes;
		return true;
	}

	if (name == "sourcesink") {
		command = Command::SourceSink;
		argument = ArgumentKind::Bytes;
		return true;
	}

	if (name == "reconnect") {
		command = Command::Reconnect;
		argument = ArgumentKind::Milliseconds;
		return true;
	}

	if (name == "fillflash") {
		command = Command::FillFlash;
		argument = ArgumentKind::FlashBytes;
		return true;
	}

	if (name == "source") {
		command = Command::SelectSource;
		argument = ArgumentKind::SourceName;
		return true;
	}

	return false;
}

}


ParseResult ParseOptions(int argc, char** argv, Options& options, std::string& error) {
	std::vector<std::string> positional;
	// --source is checked against the command after the loop, because the command may come after the option.
	bool sourceOptionGiven = false;
	for (int index = 1; index < argc; index++) {
		std::string argument = argv[index];
		if (argument == "--help" || argument == "-h") {
			return ParseResult::Help;
		}

		// A switch takes no value, so it is handled before the name=value split.
		if (argument == "--all") {
			options.allDevices = true;
			continue;
		}

		if (argument.rfind("--", 0) != 0) {
			positional.push_back(argument);
			continue;
		}

		std::string name = argument;
		std::string value;
		std::size_t equals = argument.find('=');
		if (equals != std::string::npos) {
			name = argument.substr(0, equals);
			value = argument.substr(equals + 1);
		} else {
			if (index + 1 >= argc) {
				error = name + " needs a value";
				return ParseResult::Error;
			}

			index++;
			value = argv[index];
		}

		if (name == "--backend") {
			if (!ParseBackend(value, options.backend)) {
				error = "unknown backend '" + value + "' (use libusb or winusb)";
				return ParseResult::Error;
			}
		} else if (name == "--inflight") {
			std::uint64_t inflight = 0;
			if (!ParseNumber(value, inflight) || inflight < 1 || inflight > MaxInflight) {
				error = "--inflight must be a number from 1 to " + std::to_string(MaxInflight);
				return ParseResult::Error;
			}

			options.inflight = static_cast<std::uint32_t>(inflight);
		} else if (name == "--transfer") {
			std::uint64_t transfer = 0;
			if (!ParseNumber(value, transfer) || transfer > MaxTransferBytes) {
				error = "--transfer must be at most " + std::to_string(MaxTransferBytes) + " bytes";
				return ParseResult::Error;
			}

			if (transfer == 0 || transfer % BenchProtocol::BulkPacketSize != 0) {
				error = "--transfer must be a multiple of " + std::to_string(BenchProtocol::BulkPacketSize);
				return ParseResult::Error;
			}

			options.transferSize = static_cast<std::size_t>(transfer);
		} else if (name == "--serial") {
			if (value.empty()) {
				error = "--serial needs a serial number";
				return ParseResult::Error;
			}

			// "--serial --all" leaves the serial out, so the switch after it must not be taken as the serial.
			if (value.starts_with("--")) {
				error = "--serial needs a value: '" + value + "' is an option, not a serial number";
				return ParseResult::Error;
			}

			options.serial = value;
		} else if (name == "--source") {
			BenchProtocol::Source source = BenchProtocol::Source::Ram;
			if (!ParseSourceName(value, source)) {
				error = "unknown source '" + value + "' (use ram or flash)";
				return ParseResult::Error;
			}

			options.source = source;
			sourceOptionGiven = true;
		} else {
			error = "unknown option " + name;
			return ParseResult::Error;
		}
	}

	if (positional.empty()) {
		error = "no command given";
		return ParseResult::Error;
	}

	ArgumentKind argument = ArgumentKind::None;
	if (!ParseCommandName(positional[0], options.command, argument)) {
		error = "unknown command '" + positional[0] + "'";
		return ParseResult::Error;
	}

	std::size_t expectedPositional = 1;
	if (argument != ArgumentKind::None) {
		expectedPositional = 2;
	}

	if (positional.size() != expectedPositional) {
		const char* expected = "no argument";
		if (argument == ArgumentKind::Bytes || argument == ArgumentKind::FlashBytes) {
			expected = "a byte count";
		} else if (argument == ArgumentKind::Milliseconds) {
			expected = "a time in ms";
		} else if (argument == ArgumentKind::SourceName) {
			expected = "ram or flash";
		}

		error = "'" + positional[0] + "' takes " + expected;
		return ParseResult::Error;
	}

	if (argument == ArgumentKind::Bytes) {
		if (!ParseNumber(positional[1], options.bytes)) {
			error = "'" + positional[1] + "' is not a byte count";
			return ParseResult::Error;
		}

		if (!CheckBulkBytes(options.bytes, error)) {
			return ParseResult::Error;
		}
	}

	if (argument == ArgumentKind::FlashBytes) {
		if (!ParseNumber(positional[1], options.bytes)) {
			error = "'" + positional[1] + "' is not a byte count";
			return ParseResult::Error;
		}

		if (!CheckFlashBytes(options.bytes, error)) {
			return ParseResult::Error;
		}
	}

	if (argument == ArgumentKind::Milliseconds) {
		if (!ParseNumber(positional[1], options.reconnectMs) || options.reconnectMs > MaxReconnectMs) {
			error = "reconnect time must be a number of ms from 0 to " + std::to_string(MaxReconnectMs);
			return ParseResult::Error;
		}
	}

	if (argument == ArgumentKind::SourceName) {
		BenchProtocol::Source source = BenchProtocol::Source::Ram;
		if (!ParseSourceName(positional[1], source)) {
			error = "'" + positional[1] + "' is not a source (use ram or flash)";
			return ParseResult::Error;
		}

		options.source = source;
	}

	if (sourceOptionGiven && options.command != Command::In) {
		error = "--source works with in only: it selects the source that the in run reads from";
		return ParseResult::Error;
	}

	if (!CheckDeviceChoice(options, error)) {
		return ParseResult::Error;
	}

	return ParseResult::Ok;
}


std::uint16_t FlashBlocksValue(std::uint64_t bytes) {
	return static_cast<std::uint16_t>(bytes / BenchProtocol::FlashBlockBytes);
}


std::uint16_t SourceValue(BenchProtocol::Source source) {
	return static_cast<std::uint16_t>(source);
}


std::string UsageText() {
	return
		"usbbench - throughput and data-check benchmark for the VHAL USB benchmark firmware\n"
		"\n"
		"Usage: usbbench <command> [argument] [options]\n"
		"\n"
		"Commands:\n"
		"  list                 every attached benchmark device with its serial number\n"
		"  info                 descriptors of the benchmark device\n"
		"  counters             counters kept by the device\n"
		"  in <bytes>           device sends the pattern, host checks it\n"
		"  out <bytes>          host sends the pattern, device checks it (see device counters)\n"
		"  loopback <bytes>     device returns the host data, host checks it\n"
		"  sourcesink <bytes>   both directions at once, each checked\n"
		"  reconnect <ms>       pull-up off for <ms>; prints the time until the device is back\n"
		"  fillflash <bytes>    device writes the pattern to its flash; prints the progress until done\n"
		"  source ram|flash     where the next in run reads its stream from\n"
		"\n"
		"Options:\n"
		"  --backend libusb|winusb   libusb (default, all platforms) or native WinUSB (Windows)\n"
		"  --inflight N              transfers in flight per direction, 1 to 32 (default 8)\n"
		"  --transfer bytes          bytes per transfer, a multiple of 64, up to 1M (default 64k)\n"
		"  --serial text             the device with this serial number (see list)\n"
		"  --source ram|flash        in only: select this source before the run (default: none sent)\n"
		"  --all                     in, out, loopback or sourcesink on every attached device at once;\n"
		"                            refused for info, counters, reconnect, fillflash and source (they act on one device)\n"
		"  --help                    this text\n"
		"\n"
		"Sizes accept k, m and g suffixes (binary). <bytes> must be a multiple of 64; fillflash takes a multiple of 4k,\n"
		"up to 16m (the whole flash).\n"
		"With several devices attached, a command needs --serial or --all; without either it stops and lists them.\n"
		"Exit codes: 0 pass, 1 device or transport failure, 2 usage error, 3 data error.\n";
}
