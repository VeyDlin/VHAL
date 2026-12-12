#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/TextNumber/Digits.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>


// The names of the files of a segment store. Every name is 8.3 and upper case; the sequence of a segment is written in seven
// base-36 digits, with the digit characters from TextNumber. The names are built in place, so no heap is used.


namespace EBDB::Storage {


// Longest 8.3 name the store creates: "S0000000.EBD" and "ANCHOR0.EBD" (11 characters) both fit.
inline constexpr std::size_t FileNameCapacity = 12;

// Longest directory the store accepts. The store copies the directory into its own fixed buffer, because the file system takes a path
// for the length of one call only.
inline constexpr std::size_t MaximumDirectoryBytes = 64;

// Largest segment sequence that fits seven base-36 digits: 36^7 - 1.
inline constexpr uint64 MaximumSegmentSequence = 78364164095ULL;

// Radix of the segment sequence in its file name.
inline constexpr uint8 SequenceRadix = 36U;

// Digits of the segment sequence in its file name.
inline constexpr std::size_t SequenceDigits = 7;


// An upper-case 8.3 file name held in place, so it can be built without heap memory.
struct FileName {
	std::array<char, FileNameCapacity> characters {};
	std::size_t length = 0;


	std::string_view Text() const {
		return std::string_view(characters.data(), length);
	}
};


// A path of the file system: a directory, a '/' and a file name. The longest one is the longest directory and the longest name.
struct StorePath {
	std::array<char, MaximumDirectoryBytes + 1 + FileNameCapacity> characters {};
	std::size_t length = 0;


	std::string_view Text() const {
		return std::string_view(characters.data(), length);
	}
};


// Segment file Sxxxxxxx.EBD: the sequence in seven base-36 digits (0-9, then A-Z). Empty when the sequence is too large.
inline std::optional<FileName> SegmentFileName(uint64 sequence) {
	if (sequence > MaximumSegmentSequence) {
		return std::nullopt;
	}

	FileName name;
	name.characters[0] = 'S';
	uint64 remaining = sequence;
	// Digits are written from the least significant one, which goes at the end of the seven-character field.
	for (std::size_t offset = 0; offset < SequenceDigits; offset++) {
		name.characters[SequenceDigits - offset] = DigitCharacter(static_cast<uint8>(remaining % SequenceRadix), true, SequenceRadix);
		remaining /= SequenceRadix;
	}

	constexpr std::string_view extension = ".EBD";
	std::ranges::copy(extension, name.characters.begin() + 1 + static_cast<std::ptrdiff_t>(SequenceDigits));
	name.length = 1 + SequenceDigits + extension.size();
	return name;
}


// Anchor file ANCHOR0.EBD (index 0) or ANCHOR1.EBD (index 1).
inline FileName AnchorFileName(std::size_t index) {
	constexpr std::array<std::string_view, 2> anchorNames = {"ANCHOR0.EBD", "ANCHOR1.EBD"};
	FileName name;
	const std::string_view text = anchorNames[index % anchorNames.size()];
	std::ranges::copy(text, name.characters.begin());
	name.length = text.size();
	return name;
}


// Reverses SegmentFileName. Empty when the name is not a well-formed segment name. Only upper-case letters are digits here, so a
// name in lower case is not a segment, even though TextNumber reads both cases.
inline std::optional<uint64> ParseSegmentFileName(std::string_view name) {
	constexpr std::string_view extension = ".EBD";
	const std::size_t expectedLength = 1 + SequenceDigits + extension.size();
	if (name.size() != expectedLength || name[0] != 'S' || name.substr(1 + SequenceDigits) != extension) {
		return std::nullopt;
	}

	uint64 sequence = 0;
	for (std::size_t position = 1; position <= SequenceDigits; position++) {
		const char character = name[position];
		if (!((character >= '0' && character <= '9') || (character >= 'A' && character <= 'Z'))) {
			return std::nullopt;
		}

		sequence = sequence * SequenceRadix + static_cast<uint64>(DigitValue(character, SequenceRadix));
	}
	return sequence;
}


// Joins a directory and a file name with '/'. An empty directory is the root, and the name follows with no separator. The directory
// must fit MaximumDirectoryBytes; the store checks that when it is given.
inline StorePath JoinPath(std::string_view directory, std::string_view fileName) {
	StorePath path;
	const std::size_t separator = directory.empty() ? 0 : 1;
	std::ranges::copy(directory, path.characters.begin());
	if (separator != 0) {
		path.characters[directory.size()] = '/';
	}
	std::ranges::copy(fileName, path.characters.begin() + static_cast<std::ptrdiff_t>(directory.size() + separator));
	path.length = directory.size() + separator + fileName.size();
	return path;
}


}  // namespace EBDB::Storage
