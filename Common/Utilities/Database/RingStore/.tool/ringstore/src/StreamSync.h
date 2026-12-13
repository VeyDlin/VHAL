#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "DownloadProtocol.h"


// The PC side of the stream header of DownloadProtocol.h. A stream is a header of StreamHeaderBytes bytes, then the region bytes. The
// bytes that reach the PC before the header are stale data of an earlier stream and are skipped. The header may start at any byte and may
// be split between two Feed calls. It is header-only, so the host tests include it.


namespace RingStoreTool {


class StreamSynchronizer {
private:
	std::uint32_t expectedStreamId = 0;
	std::uint32_t expectedOffset = 0;
	std::uint32_t expectedLength = 0;
	// A StartRead stream checks the region offset and length of its header; a StartSectors stream's header has the sectors instead, which the
	// caller reads from GetHeader().
	bool checkRegion = true;
	std::size_t maxSkipBytes = 0;
	std::size_t skippedBytes = 0;
	bool synchronized = false;
	bool failed = false;
	std::string error;
	// The bytes not decided yet: fewer than a header, or the start of a header that the next Feed may complete.
	std::vector<std::uint8_t> pending;
	// The header the stream started with, once synchronized.
	std::array<std::uint8_t, RingStoreDownloadProtocol::StreamHeaderBytes> header {};


public:
	// A StartRead stream: the header must carry the region offset and length the PC asked for.
	StreamSynchronizer(
		std::uint32_t streamIdentifier,
		std::uint32_t regionOffset,
		std::uint32_t regionLength,
		std::size_t maxSkip = 65536U)
	{
		expectedStreamId = streamIdentifier;
		expectedOffset = regionOffset;
		expectedLength = regionLength;
		maxSkipBytes = maxSkip;
	}


	// A StartSectors stream: the header must carry the magic, the version and the stream id. The sectors in it are the caller's to check.
	StreamSynchronizer(std::uint32_t streamIdentifier, std::size_t maxSkip)
	{
		expectedStreamId = streamIdentifier;
		checkRegion = false;
		maxSkipBytes = maxSkip;
	}


	// Takes the next bytes of the stream. Before the header they are searched for it; from the header on, every byte goes to out. Returns
	// false when more than maxSkipBytes stale bytes came before the header, and GetError says so.
	bool Feed(std::span<const std::uint8_t> data, std::vector<std::uint8_t>& out)
	{
		if (failed) {
			return false;
		}

		if (synchronized) {
			out.insert(out.end(), data.begin(), data.end());
			return true;
		}

		pending.insert(pending.end(), data.begin(), data.end());
		std::size_t position = 0;
		while (position + RingStoreDownloadProtocol::StreamHeaderBytes <= pending.size()) {
			if (IsHeaderAt(position)) {
				if (!Skip(position)) {
					return false;
				}

				// Skip dropped the stale bytes, so the header is now the first of pending.
				std::copy_n(pending.begin(), RingStoreDownloadProtocol::StreamHeaderBytes, header.begin());
				out.insert(
					out.end(),
					pending.begin() + static_cast<std::ptrdiff_t>(RingStoreDownloadProtocol::StreamHeaderBytes),
					pending.end());
				pending.clear();
				synchronized = true;
				return true;
			}

			position++;
		}

		// No header starts before position, so those bytes are stale. The rest may be the start of a header.
		return Skip(position);
	}


	bool IsSynchronized() const
	{
		return synchronized;
	}


	bool Failed() const
	{
		return failed;
	}


	// The stream header the stream started with. Valid once IsSynchronized() is true.
	const std::array<std::uint8_t, RingStoreDownloadProtocol::StreamHeaderBytes>& GetHeader() const
	{
		return header;
	}


	std::size_t GetSkippedBytes() const
	{
		return skippedBytes;
	}


	const std::string& GetError() const
	{
		return error;
	}


private:
	// Reads a little-endian uint16 at offset of bytes.
	static std::uint16_t ReadLittleEndian16(const std::uint8_t* bytes, std::size_t offset)
	{
		return static_cast<std::uint16_t>(
			static_cast<std::uint32_t>(bytes[offset]) |
			(static_cast<std::uint32_t>(bytes[offset + 1]) << 8U));
	}


	// Reads a little-endian uint32 at offset of bytes.
	static std::uint32_t ReadLittleEndian32(const std::uint8_t* bytes, std::size_t offset)
	{
		return static_cast<std::uint32_t>(bytes[offset]) |
			(static_cast<std::uint32_t>(bytes[offset + 1]) << 8U) |
			(static_cast<std::uint32_t>(bytes[offset + 2]) << 16U) |
			(static_cast<std::uint32_t>(bytes[offset + 3]) << 24U);
	}


	// True when a stream header of this stream starts at position of pending: the magic, the version, the stream id, and for a StartRead
	// stream the offset and the length.
	bool IsHeaderAt(std::size_t position) const
	{
		using Layout = RingStoreDownloadProtocol::StreamHeaderLayout;
		const std::uint8_t* header = pending.data() + position;
		if (ReadLittleEndian16(header, Layout::magic) != RingStoreDownloadProtocol::StreamMagic ||
			ReadLittleEndian16(header, Layout::version) != static_cast<std::uint16_t>(RingStoreDownloadProtocol::Version) ||
			ReadLittleEndian32(header, Layout::streamId) != expectedStreamId)
		{
			return false;
		}

		return !checkRegion || (ReadLittleEndian32(header, Layout::offset) == expectedOffset && ReadLittleEndian32(header, Layout::length) == expectedLength);
	}


	// Drops count bytes from the front of pending as stale data. Fails when more than maxSkipBytes have been dropped.
	bool Skip(std::size_t count)
	{
		pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(count));
		skippedBytes += count;
		if (skippedBytes > maxSkipBytes) {
			failed = true;
			error = "more than " + std::to_string(maxSkipBytes) + " bytes of stale data before the stream header";
			return false;
		}

		return true;
	}
};


}
