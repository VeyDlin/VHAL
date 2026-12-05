#pragma once
#include <Utilities/Console/Print.h>
#include <Utilities/Result/ResultStatus.h>


namespace DemoPsram {
	// Runs the PSRAM board check: Init, the ID, the capacity, a 4 KiB pattern across the page edges and the last full page. It prints
	// PASS or FAIL with the first mismatch, and returns ok so the console does not add an error of its own.
	ResultStatus Run(Print& out);
}
