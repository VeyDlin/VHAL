#include "CommandLine.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <vector>


namespace RingStoreTool {


namespace {


// The largest --mb: a read's offset and length are 32-bit byte counts, so 4095 MB is the most a read can name.
constexpr std::uint64_t MaxMegabytes = 4095U;
// The largest --records: StartFill takes the count as a 32-bit value.
constexpr std::uint64_t MaxRecords = 0xFFFFFFFFU;


bool ParseDecimal(const std::string& text, std::uint64_t& value) {
	if (text.empty()) {
		return false;
	}

	const char* last = text.data() + text.size();
	std::from_chars_result result = std::from_chars(text.data(), last, value);
	return result.ec == std::errc() && result.ptr == last;
}


bool ParseCommandWord(const std::string& word, Command& command) {
	if (word == "info") {
		command = Command::Info;
		return true;
	}

	if (word == "fill") {
		command = Command::Fill;
		return true;
	}

	if (word == "download") {
		command = Command::Download;
		return true;
	}

	if (word == "abort") {
		command = Command::Abort;
		return true;
	}

	return false;
}


bool ApplyOption(const std::string& option, const std::string& value, CommandLine& line, std::string& error) {
	if (option == "--serial") {
		if (value.empty()) {
			error = "--serial needs a serial number";
			return false;
		}

		line.serial = value;
		return true;
	}

	if (option == "--out") {
		if (value.empty()) {
			error = "--out needs a path";
			return false;
		}

		line.outPath = value;
		return true;
	}

	if (option == "--csv") {
		if (value.empty()) {
			error = "--csv needs a path";
			return false;
		}

		line.csvPath = value;
		return true;
	}

	if (option == "--mb") {
		std::uint64_t megabytes = 0;
		if (!ParseDecimal(value, megabytes) || megabytes < 1U || megabytes > MaxMegabytes) {
			error = "--mb takes a whole number of MB from 1 to 4095, not '" + value + "'";
			return false;
		}

		line.megabytes = megabytes;
		return true;
	}

	if (option == "--records") {
		std::uint64_t records = 0;
		if (!ParseDecimal(value, records) || records < 1U || records > MaxRecords) {
			error = "--records takes a whole number of records from 1 to 4294967295, not '" + value + "'";
			return false;
		}

		line.records = records;
		return true;
	}

	if (option == "--from") {
		std::uint64_t position = 0;
		if (!ParseDecimal(value, position)) {
			error = "--from takes a record position, a whole number from 0, not '" + value + "'";
			return false;
		}

		line.hasFrom = true;
		line.fromPosition = position;
		return true;
	}

	error = "unknown option '" + option + "'";
	return false;
}


// Rejects the options that the command does not use, so a mistyped command never runs with a different meaning.
bool CheckOptionsForCommand(const CommandLine& line, std::string& error) {
	switch (line.command) {
		case Command::Download:
			if (line.records != 0) {
				error = "download takes no --records";
				return false;
			}

			if (line.resume && line.hasFrom) {
				error = "--from and --resume both name the start: give one of them";
				return false;
			}

			if (line.hasFrom || line.resume) {
				if (line.csvPath.empty()) {
					error = "--from and --resume write a CSV: give --csv PATH";
					return false;
				}

				if (!line.outPath.empty() || line.megabytes != 0) {
					error = "--from and --resume take no --out or --mb: --out and --mb are the raw dump of the whole region";
					return false;
				}

				return true;
			}

			if (line.outPath.empty()) {
				error = "download needs --out PATH, or --csv PATH with --from or --resume";
				return false;
			}

			return true;

		case Command::Fill:
			if (line.megabytes != 0) {
				error = "fill takes no --mb: give the count with --records N, or leave it out for the usable capacity";
				return false;
			}

			if (!line.outPath.empty() || !line.csvPath.empty() || line.hasFrom || line.resume) {
				error = "fill takes no --out, --csv, --from or --resume";
				return false;
			}

			return true;

		case Command::Info:
		case Command::Abort:
		case Command::None:
			break;
	}

	if (!line.outPath.empty() || !line.csvPath.empty() || line.megabytes != 0 || line.records != 0 || line.hasFrom || line.resume) {
		error = "this command takes only --serial";
		return false;
	}

	return true;
}


}


bool ParseCommandLine(const std::vector<std::string>& arguments, CommandLine& line, std::string& error) {
	for (const std::string& argument : arguments) {
		if (argument == "--help" || argument == "-h") {
			line.help = true;
			return true;
		}
	}

	if (arguments.empty()) {
		error = "no command given";
		return false;
	}

	if (!ParseCommandWord(arguments[0], line.command)) {
		error = "unknown command '" + arguments[0] + "'";
		return false;
	}

	for (std::size_t index = 1; index < arguments.size(); index++) {
		const std::string& option = arguments[index];
		if (option.rfind("--", 0) != 0) {
			error = "unexpected '" + option + "'";
			return false;
		}

		// --resume is a flag: it takes no value.
		if (option == "--resume") {
			line.resume = true;
			continue;
		}

		if (index + 1 >= arguments.size()) {
			error = option + " needs a value";
			return false;
		}

		index++;
		if (!ApplyOption(option, arguments[index], line, error)) {
			return false;
		}
	}

	return CheckOptionsForCommand(line, error);
}


std::string UsageText() {
	return
		"Usage: ringstore COMMAND [options]\n"
		"\n"
		"Commands:\n"
		"  info                    device info: layout, state, counts and capacity\n"
		"  fill                    fill the store to its usable capacity\n"
		"  fill --records N        append N records (N may exceed the capacity: the ring wraps)\n"
		"  download --out PATH     read the store region to PATH and decode it\n"
		"  download --from N --csv PATH    the records from position N on, to CSV\n"
		"  download --resume --csv PATH    the records after the last row of PATH, appended to it\n"
		"  abort                   stop a fill or a stream; the device returns to idle\n"
		"\n"
		"Options:\n"
		"  --serial TEXT   the device with this serial number (needed when several are attached)\n"
		"  --out PATH      download: the raw region bytes (the whole region, or the first --mb)\n"
		"  --csv PATH      download: one CSV row per good record, its first column the position\n"
		"  --mb N          download with --out: the first N MB of the region (1 MB is 1048576 bytes); default the whole region\n"
		"  --from N        download: start at record position N (a position below the oldest one starts at the oldest record)\n"
		"  --resume        download: start after the last complete row of the --csv file; a missing or empty file starts at the oldest\n"
		"  --records N     fill: the number of records to append (at least 1)\n"
		"  --help          print this text\n"
		"\n"
		"Exit codes: 0 success, 1 device or USB failure, 2 usage error, 3 data or file error.\n";
}


}
