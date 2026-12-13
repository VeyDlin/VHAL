#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>


// The resume of a CSV download and the texts of a sector download's start, in one header: the RingStore tests include it, and the tool
// uses it. A CSV written by ringstore has a header line and one row per record, the first column being the record's position. A crash
// can leave a torn last row, with no newline: it is dropped and downloaded again.


namespace RingStoreTool {


// The header line of the CSV of ringstore. The writer and the resume read the same text.
inline constexpr std::string_view CsvHeaderLine = "position,unixMs,latitude,longitude,gyro_x,gyro_y,gyro_z,accel_x,accel_y,accel_z,heartRate,altitude";


// Where a resumed download starts, read from the CSV that an earlier download wrote.
struct ResumePoint {
	// True when the file holds no record (a missing or empty file, or a header only): the download starts at the oldest position.
	bool fromOldest = true;
	// The position of the last complete record line. Valid when fromOldest is false; the download starts after it.
	std::uint64_t lastPosition = 0;
	// The bytes of the file to keep: up to and including its last complete line. The bytes after it are a torn line, and they are dropped.
	std::size_t keepBytes = 0;
};


// Reads the resume point of a CSV's bytes. A line is complete when it ends in a newline. The last complete line is the header, or a record
// line whose first column is its position. Returns false, with error, when that line is neither.
inline bool ReadResumePoint(std::string_view content, ResumePoint& point, std::string& error) {
	point = ResumePoint {};
	const std::size_t lastNewline = content.rfind('\n');
	if (lastNewline == std::string_view::npos) {
		point.keepBytes = 0;
		return true;
	}

	std::size_t lineStart = 0;
	if (lastNewline > 0) {
		const std::size_t previousNewline = content.rfind('\n', lastNewline - 1);
		if (previousNewline != std::string_view::npos) {
			lineStart = previousNewline + 1;
		}
	}

	const std::string_view line = content.substr(lineStart, lastNewline - lineStart);
	point.keepBytes = lastNewline + 1;
	if (line == CsvHeaderLine) {
		point.fromOldest = true;
		return true;
	}

	const std::size_t comma = line.find(',');
	if (comma == 0 || comma == std::string_view::npos) {
		error = "the last complete line of the CSV is not a record: it has no position column";
		return false;
	}

	std::uint64_t position = 0;
	for (std::size_t index = 0; index < comma; index++) {
		const char digit = line[index];
		if (digit < '0' || digit > '9') {
			error = "the last complete line of the CSV does not start with a position number";
			return false;
		}

		const std::uint64_t value = static_cast<std::uint64_t>(digit - '0');
		if (position > (UINT64_MAX - value) / 10U) {
			error = "the last complete line of the CSV has a position that is too large";
			return false;
		}

		position = position * 10U + value;
	}

	point.fromOldest = false;
	point.lastPosition = position;
	return true;
}


// The line that tells a user the positions below the oldest one are gone: the download asked for from, and the store starts at oldest.
inline std::string OverwrittenText(std::uint64_t from, std::uint64_t oldest) {
	return "positions " + std::to_string(from) + " to " + std::to_string(oldest - 1U) + " were overwritten before this download";
}


// The line of a download with no record at or after its start: the store's next position is end.
inline std::string NothingNewText(std::uint64_t end) {
	return "nothing new: the store's next position is " + std::to_string(end);
}


}
