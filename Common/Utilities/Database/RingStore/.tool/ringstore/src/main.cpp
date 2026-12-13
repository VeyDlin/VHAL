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

	RingStoreTool::CommandLine line;
	std::string error;
	if (!RingStoreTool::ParseCommandLine(arguments, line, error)) {
		std::fprintf(stderr, "ringstore: %s\n\n%s", error.c_str(), RingStoreTool::UsageText().c_str());
		return ExitUsage;
	}

	if (line.help) {
		std::printf("%s", RingStoreTool::UsageText().c_str());
		return ExitOk;
	}

	switch (line.command) {
		case RingStoreTool::Command::Info:
			return RingStoreTool::RunInfo(line);

		case RingStoreTool::Command::Fill:
			return RingStoreTool::RunFill(line);

		case RingStoreTool::Command::Download:
			return RingStoreTool::RunDownload(line);

		case RingStoreTool::Command::Abort:
			return RingStoreTool::RunAbort(line);

		case RingStoreTool::Command::None:
			break;
	}

	return ExitUsage;
}
