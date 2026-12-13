#pragma once

#include "CommandLine.h"


namespace RingStoreTool {


// Reads the store region, or its first --mb megabytes, to --out, decodes it, and writes one CSV row per good record to --csv.
// Returns the exit code (the codes of usbbench's ExitCodes.h).
int RunDownload(const CommandLine& line);


}
