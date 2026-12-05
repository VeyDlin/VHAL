#pragma once
#include <Utilities/Console/Print.h>
#include <Utilities/Result/ResultStatus.h>


namespace DemoFlash {
	// Runs the internal flash board check on sectors 5 to 7 of the F411 (0x08020000 to 0x08080000). It refuses a region that starts in
	// the code (sector 4), erases sector 5, programs a 4 KiB pattern, reads it back, and erases sector 5 again. It prints PASS or FAIL
	// with the step that failed, and returns ok so the console does not add an error of its own.
	ResultStatus Run(Print& out);
}
