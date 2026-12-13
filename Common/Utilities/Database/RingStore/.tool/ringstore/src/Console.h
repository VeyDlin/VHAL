#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>


namespace RingStoreTool {


// The width a progress line is padded to, so a shorter line does not leave the tail of the one before it on the screen.
inline constexpr std::size_t ConsoleLineWidth = 79;
// How often a progress line is redrawn.
inline constexpr std::uint32_t RedrawMs = 250;


// Redraws the progress line in place: a carriage return, the line, and blanks to ConsoleLineWidth. No colour codes.
inline void RedrawLine(const std::string& line) {
	std::string padded = line;
	if (padded.size() < ConsoleLineWidth) {
		padded.append(ConsoleLineWidth - padded.size(), ' ');
	}

	std::printf("\r%s", padded.c_str());
	std::fflush(stdout);
}


// Ends the progress line, so the next text starts below it.
inline void EndLine() {
	std::printf("\n");
	std::fflush(stdout);
}


// Prints an error on the error stream, after the progress line has been ended.
inline void PrintError(const std::string& text) {
	std::fprintf(stderr, "ringstore: %s\n", text.c_str());
}


// Microseconds as seconds with one decimal: "12.3 s".
inline std::string FormatSeconds(std::uint64_t microseconds) {
	std::uint64_t tenths = (microseconds + 50000U) / 100000U;
	return std::to_string(tenths / 10U) + "." + std::to_string(tenths % 10U) + " s";
}


}
