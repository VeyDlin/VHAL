#include <cstdio>
#include <string>
#include <vector>

#include "CommandLine.h"
#include "Commands.h"
#include "Download.h"
#include "ExitCodes.h"


int main(int argc, char* argv[]) {
	std::vector<std::string> arguments;
	for (int index = 1; index < argc; index++) {
		arguments.emplace_back(argv[index]);
	}

	LogDump::CommandLine line;
	std::string error;
	if (!LogDump::ParseCommandLine(arguments, line, error)) {
		std::fprintf(stderr, "logdump: %s\n\n%s", error.c_str(), LogDump::UsageText().c_str());
		return ExitUsage;
	}

	if (line.help) {
		std::printf("%s", LogDump::UsageText().c_str());
		return ExitOk;
	}

	switch (line.command) {
		case LogDump::Command::Info:
			return LogDump::RunInfo(line);

		case LogDump::Command::Fill:
			return LogDump::RunFill(line);

		case LogDump::Command::Download:
			return LogDump::RunDownload(line);

		case LogDump::Command::Abort:
			return LogDump::RunAbort(line);

		case LogDump::Command::None:
			break;
	}

	return ExitUsage;
}
