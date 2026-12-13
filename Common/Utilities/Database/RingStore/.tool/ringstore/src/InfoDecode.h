#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "DownloadProtocol.h"
#include "StoreImage.h"


// The GetInfo answer of the ring store download, decoded: the fields are the ones of RingStoreDownloadProtocol::InfoLayout. The decoder is
// header-only, so the host tests of the ring store include it too.


namespace RingStoreTool {


// The GetInfo answer, decoded.
struct DeviceInfo {
	std::uint32_t version = 0;
	std::uint32_t regionStart = 0;
	std::uint32_t regionBytes = 0;
	std::uint32_t eraseUnitBytes = 0;
	std::uint32_t recordBytes = 0;
	std::uint32_t slotBytes = 0;
	RingStoreDownloadProtocol::State state = RingStoreDownloadProtocol::State::Idle;
	std::uint32_t recordsWritten = 0;
	std::uint32_t recordsRequested = 0;
	std::uint32_t errorStatus = 0;
	std::uint64_t streamBytesSent = 0;
	std::uint32_t eraseUnitsDone = 0;
	std::uint32_t eraseUnitsTotal = 0;
	// The positions of the store: the oldest record's, and the one the next record gets. The next record's is the end: every record is below it.
	std::uint64_t oldestPosition = 0;
	std::uint64_t endPosition = 0;
	std::uint32_t slotsPerSector = 0;
	std::uint32_t sectorCount = 0;
	// The sectors of the current or the last StartSectors stream.
	std::uint32_t streamSectorCount = 0;
};


// Reads a little-endian uint64 at offset of bytes.
inline std::uint64_t ReadLittleEndian64(std::span<const std::uint8_t> bytes, std::size_t offset) {
	std::uint64_t low = ReadLittleEndian32(bytes, offset);
	std::uint64_t high = ReadLittleEndian32(bytes, offset + 4U);
	return low | (high << 32U);
}


// Decodes a GetInfo answer. A short answer or another protocol version is an error, and error says which.
inline bool DecodeInfo(std::span<const std::uint8_t> bytes, DeviceInfo& info, std::string& error) {
	if (bytes.size() < RingStoreDownloadProtocol::InfoSize) {
		error = "GetInfo answered " + std::to_string(bytes.size()) + " bytes, expected " + std::to_string(RingStoreDownloadProtocol::InfoSize);
		return false;
	}

	using Layout = RingStoreDownloadProtocol::InfoLayout;
	info.version = ReadLittleEndian32(bytes, Layout::version);
	if (info.version != RingStoreDownloadProtocol::Version) {
		error = "the device speaks protocol version " + std::to_string(info.version) + ", this ringstore needs version " +
			std::to_string(RingStoreDownloadProtocol::Version) + ": update the firmware or the tool so both are the same";
		return false;
	}

	info.regionStart = ReadLittleEndian32(bytes, Layout::regionStart);
	info.regionBytes = ReadLittleEndian32(bytes, Layout::regionBytes);
	info.eraseUnitBytes = ReadLittleEndian32(bytes, Layout::eraseUnitBytes);
	info.recordBytes = ReadLittleEndian32(bytes, Layout::recordBytes);
	info.slotBytes = ReadLittleEndian32(bytes, Layout::slotBytes);
	info.state = static_cast<RingStoreDownloadProtocol::State>(ReadLittleEndian32(bytes, Layout::state));
	info.recordsWritten = ReadLittleEndian32(bytes, Layout::recordsWritten);
	info.recordsRequested = ReadLittleEndian32(bytes, Layout::recordsRequested);
	info.errorStatus = ReadLittleEndian32(bytes, Layout::errorStatus);
	info.streamBytesSent = ReadLittleEndian64(bytes, Layout::streamBytesSent);
	info.eraseUnitsDone = ReadLittleEndian32(bytes, Layout::eraseUnitsDone);
	info.eraseUnitsTotal = ReadLittleEndian32(bytes, Layout::eraseUnitsTotal);
	info.oldestPosition = ReadLittleEndian64(bytes, Layout::oldestPosition);
	info.endPosition = ReadLittleEndian64(bytes, Layout::endPosition);
	info.slotsPerSector = ReadLittleEndian32(bytes, Layout::slotsPerSector);
	info.sectorCount = ReadLittleEndian32(bytes, Layout::sectorCount);
	info.streamSectorCount = ReadLittleEndian32(bytes, Layout::streamSectorCount);
	return true;
}


}
