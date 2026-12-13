#pragma once

#include "CommandLine.h"


namespace RingStoreTool {


// Each command opens the device, runs, and returns its exit code (the codes of usbbench's ExitCodes.h).
int RunInfo(const CommandLine& line);
int RunFill(const CommandLine& line);
int RunAbort(const CommandLine& line);


}
