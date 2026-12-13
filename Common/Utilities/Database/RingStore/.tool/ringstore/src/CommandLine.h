#pragma once

#include <cstdint>
#include <string>
#include <vector>


namespace RingStoreTool {


enum class Command : std::uint8_t {
	None,
	Info,
	Fill,
	Download,
	Abort
};


// The parsed command line. A zero count or size means the option was not given: --mb and --records must be at least 1.
struct CommandLine {
	Command command = Command::None;
	bool help = false;
	std::string serial;
	std::string outPath;
	std::string csvPath;
	std::uint64_t megabytes = 0;
	std::uint64_t records = 0;
};


// Reads the arguments after the program name: the command first, then the options in any order. --help or -h anywhere prints the
// usage and nothing else is checked. On a usage error the result is false and error says what is wrong.
bool ParseCommandLine(const std::vector<std::string>& arguments, CommandLine& line, std::string& error);


// The usage text, printed by --help and after a usage error.
std::string UsageText();


}
