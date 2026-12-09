#pragma once
#include <Protocols/VUB/Requests/Body.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <string_view>


// The body of a file command: the path of a file or a directory of the device's volume, as its bytes. The path is the body's Tail, so the
// request carries the bytes of the path and no length prefix. A path is at most FilePathBytes bytes; size is its length.
//
// The path is not validated here beyond what FileService checks: it is UTF-8 by convention, with a leading "/" for the root.


namespace VUB {


constexpr std::size_t FilePathBytes = 128;


struct FilePathBody {
	std::array<uint8, FilePathBytes> path{};
	uint8 size = 0;
};


// The status of a file command's final. done is the final of a request that ran to its end: a get that sent the file, or a list that sent the
// listing. The other values are refusals and failures, as the wiki gives them (Files/FileService).
enum class FileStatus : uint8 {
	done = 0,
	notFound = 1,
	notDirectory = 2,
	isDirectory = 3,
	tooLarge = 4,
	busy = 5,
	noVolume = 6,
	ioError = 7,
	badPath = 8
};


template<>
struct BodyOf<FilePathBody> {
	static consteval auto Layout() {
		return Fields<FilePathBody>()
			.Tail<&FilePathBody::path, &FilePathBody::size>();
	}
};


// Sets the path of the body. False, and the body is not changed, when the path is longer than FilePathBytes.
inline bool SetFilePath(FilePathBody& body, std::string_view path) {
	if (path.size() > FilePathBytes) {
		return false;
	}

	for (std::size_t index = 0; index < path.size(); index++) {
		body.path[index] = static_cast<uint8>(path[index]);
	}

	body.size = static_cast<uint8>(path.size());
	return true;
}


// The path of the body as a view of its bytes. The view is valid while the body is.
inline std::string_view FilePathView(const FilePathBody& body) {
	std::size_t length = body.size;
	if (length > FilePathBytes) {
		length = FilePathBytes;
	}

	return std::string_view(reinterpret_cast<const char*>(body.path.data()), length);
}


}
