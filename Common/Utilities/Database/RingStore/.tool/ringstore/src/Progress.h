#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>


// The text of the progress lines of ringstore: the bar, the sizes in MB, the percentage, the rate in Mbit/s and the ETA. It is header-only,
// so the host test includes it. A megabyte is 1,048,576 bytes; a megabit is 10^6 bits, the way internet speeds are counted.


namespace RingStoreTool {


inline constexpr std::uint64_t BytesPerMb = 1048576U;
inline constexpr std::uint64_t MicrosecondsPerSecond = 1000000U;
inline constexpr std::size_t ProgressBarWidth = 20;


// The bytes as megabytes with one decimal, rounded to the nearest tenth: 7760000 bytes is "7.4".
inline std::string FormatMegabytes(std::uint64_t bytes) {
	std::uint64_t tenths = (bytes * 10U + BytesPerMb / 2U) / BytesPerMb;
	char text[32] {};
	std::snprintf(
		text,
		sizeof(text),
		"%llu.%llu",
		static_cast<unsigned long long>(tenths / 10U),
		static_cast<unsigned long long>(tenths % 10U));
	return text;
}


// The percentage of done in total, rounded down, and 100 only when done has reached total.
inline std::uint64_t ProgressPercent(std::uint64_t done, std::uint64_t total) {
	if (total == 0 || done >= total) {
		return 100U;
	}

	return done * 100U / total;
}


// The bar of ProgressBarWidth characters: '#' for the part done, rounded to the nearest character, and '-' for the rest.
inline std::string FormatProgressBar(std::uint64_t done, std::uint64_t total) {
	std::uint64_t filled = ProgressBarWidth;
	if (total != 0 && done < total) {
		filled = (done * ProgressBarWidth + total / 2U) / total;
	}

	std::string bar = "[";
	for (std::size_t position = 0; position < ProgressBarWidth; position++) {
		bar += position < filled ? '#' : '-';
	}

	bar += "]";
	return bar;
}


// The rate in Mbit/s with one decimal: bits over the time in microseconds, since 10^6 bits per second is one bit per microsecond.
// No time gives "0.0".
inline std::string FormatMbitPerSecond(std::uint64_t bytes, std::uint64_t elapsedUs) {
	if (elapsedUs == 0) {
		return "0.0";
	}

	std::uint64_t tenths = (bytes * 80U + elapsedUs / 2U) / elapsedUs;
	char text[32] {};
	std::snprintf(
		text,
		sizeof(text),
		"%llu.%llu",
		static_cast<unsigned long long>(tenths / 10U),
		static_cast<unsigned long long>(tenths % 10U));
	return text;
}


// The time left in whole seconds: the remaining amount at the average rate so far, done over elapsedUs. With no done amount or no
// elapsed time the rate is zero and the ETA is "--".
inline std::string FormatEta(std::uint64_t remaining, std::uint64_t done, std::uint64_t elapsedUs) {
	if (done == 0 || elapsedUs == 0) {
		return "--";
	}

	std::uint64_t microseconds = remaining * elapsedUs / done;
	std::uint64_t seconds = (microseconds + MicrosecondsPerSecond / 2U) / MicrosecondsPerSecond;
	return std::to_string(seconds) + " s";
}


// The download line: "[bar] done / total MB  NN%  R Mbit/s  ETA N s". The bytes are the stream's, and elapsedUs the time since it began.
inline std::string FormatDownloadLine(std::uint64_t doneBytes, std::uint64_t totalBytes, std::uint64_t elapsedUs) {
	std::uint64_t remaining = doneBytes >= totalBytes ? 0U : totalBytes - doneBytes;
	std::string line = FormatProgressBar(doneBytes, totalBytes);
	line += " " + FormatMegabytes(doneBytes) + " / " + FormatMegabytes(totalBytes) + " MB";
	line += "  " + std::to_string(ProgressPercent(doneBytes, totalBytes)) + "%";
	line += "  " + FormatMbitPerSecond(doneBytes, elapsedUs) + " Mbit/s";
	line += "  ETA " + FormatEta(remaining, doneBytes, elapsedUs);
	return line;
}


// The fill line: "[bar] written / requested records  NN%  ETA N s". The counts are records, and elapsedUs is the time since the first
// record was written, so the erase phase before it does not count toward the rate. With no record written the ETA is "--".
inline std::string FormatFillLine(std::uint64_t writtenRecords, std::uint64_t requestedRecords, std::uint64_t elapsedUs) {
	std::uint64_t remaining = writtenRecords >= requestedRecords ? 0U : requestedRecords - writtenRecords;
	std::string line = FormatProgressBar(writtenRecords, requestedRecords);
	line += " " + std::to_string(writtenRecords) + " / " + std::to_string(requestedRecords) + " records";
	line += "  " + std::to_string(ProgressPercent(writtenRecords, requestedRecords)) + "%";
	line += "  ETA " + FormatEta(remaining, writtenRecords, elapsedUs);
	return line;
}


// The time left of the erase phase in whole seconds, at the rate of the units erased so far: done units in elapsedUs. No unit erased, or no
// elapsed time, has no rate, so there is no ETA and the result is empty.
inline std::optional<std::uint64_t> EraseEtaSeconds(std::uint64_t doneUnits, std::uint64_t totalUnits, std::uint64_t elapsedUs) {
	if (doneUnits == 0 || elapsedUs == 0) {
		return std::nullopt;
	}

	std::uint64_t remaining = doneUnits >= totalUnits ? 0U : totalUnits - doneUnits;
	std::uint64_t microseconds = remaining * elapsedUs / doneUnits;
	return (microseconds + MicrosecondsPerSecond / 2U) / MicrosecondsPerSecond;
}


// The erase line of a fill's format: "erasing [bar] done / total blocks ETA N s". The bar is the one of the record line. An empty ETA
// (no unit erased yet) prints "--".
inline std::string FormatEraseLine(std::uint64_t doneUnits, std::uint64_t totalUnits, std::optional<std::uint64_t> etaSeconds) {
	std::string line = "erasing " + FormatProgressBar(doneUnits, totalUnits);
	line += " " + std::to_string(doneUnits) + " / " + std::to_string(totalUnits) + " blocks";
	line += " ETA " + (etaSeconds.has_value() ? std::to_string(etaSeconds.value()) + " s" : std::string("--"));
	return line;
}


}
