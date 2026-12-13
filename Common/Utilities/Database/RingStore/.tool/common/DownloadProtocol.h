#pragma once
#include <cstddef>
#include <cstdint>


// Protocol between the ring store download demo of the nRF52840 (.demo/NRF52840/Application/DemoRingStoreDownload) and its PC tool (ringstore).
// Both sides include this header, so it uses only <cstdint> and <cstddef> and builds for the MCU and for the PC. The identities
// (the product ID, the interface GUID and the vendor code) are in Common/Protocols/Usb/.tool/common/DemoProducts.h.
//
// The requests are vendor requests to the interface: wIndex = InterfaceNumber, and the bulk endpoints are the ones below. Every
// multi-byte value is little-endian. The device works through one request at a time: a request that does not fit the state stalls.
struct RingStoreDownloadProtocol {
	static constexpr std::uint8_t InterfaceNumber = 0;
	static constexpr std::uint8_t BulkInAddress = 0x81;
	// 0x02, not 0x01: on fsdev the IN and OUT of one number share a register, so 0x81 and 0x01 would both stay single-buffered.
	static constexpr std::uint8_t BulkOutAddress = 0x02;
	static constexpr std::uint16_t BulkPacketSize = 64;
	// The protocol version: the GetInfo layout and the stream headers. The PC tool refuses any other GetInfo version.
	static constexpr std::uint32_t Version = 3U;


	enum class Request : std::uint8_t {
		// IN (bmRequestType 0xC1), no wValue, InfoSize bytes: the device state and the layout of the store (see InfoLayout).
		GetInfo = 0x01,
		// OUT (0x41), wValue 0, a data stage of 4 bytes: the number of records to append (uint32). Refused unless the device is idle.
		// The device formats the store, then appends MakeRecord(0..count-1) from its main loop. Progress is in GetInfo.
		StartFill = 0x02,
		// OUT (0x41), wValue 0, a data stage of 12 bytes: the region offset (uint32), the length (uint32), then the stream id (uint32) that
		// the PC picks. The device starts a stream on bulk IN: a stream header (StreamHeaderLayout), then the raw region bytes
		// [offset, offset + length). Refused unless the device is idle, or when the range leaves the region.
		StartRead = 0x03,
		// OUT (0x41), wValue 0, no data. Stops a fill or a stream and returns the device to idle. Always accepted.
		Abort = 0x04,
		// OUT (0x41), wValue 0, a data stage of 12 bytes: the position (uint64) the stream starts from, then the stream id (uint32) that the PC
		// picks. The device finds the sectors that hold the positions from fromPosition on (see State::Preparing), then streams them whole, in
		// ring order from the oldest of them to the newest, as a sector stream (SectorStreamHeaderLayout, then the sectors' bytes). Refused
		// unless the device is idle. A position below the oldest one starts at the oldest sector and sets the start-clamped flag. A position at
		// or past the end gives a stream of no sectors: the header alone.
		StartSectors = 0x05
	};


	// The state of the device, as GetInfo reports it. Filling is a fill that is accepted and not yet formatted. Formatting is the erase of
	// the region at the start of a fill. Preparing is a StartSectors that is accepted, while the device finds its sectors: no byte goes out on
	// bulk IN, and the stream starts when the state turns to Streaming, with streamSectorCount set in GetInfo. Error holds the failure until Abort.
	enum class State : std::uint32_t {
		Idle = 0,
		Filling = 1,
		Streaming = 2,
		Error = 3,
		Formatting = 4,
		Preparing = 5
	};


	static constexpr std::size_t FillRequestBytes = 4;
	static constexpr std::size_t ReadRequestBytes = 12;
	static constexpr std::size_t SectorsRequestBytes = 12;


	// The header that starts a stream of StartRead, little-endian, no padding, StreamHeaderBytes bytes. The PC skips everything before a header
	// with its own stream id, so a stream of an earlier run that is still in the pipe is discarded.
	struct StreamHeaderLayout {
		// uint16: StreamMagic.
		static constexpr std::size_t magic = 0;
		// uint16: Version.
		static constexpr std::size_t version = 2;
		// uint32: the stream id of the StartRead request.
		static constexpr std::size_t streamId = 4;
		// uint32: the region offset of the first byte after the header.
		static constexpr std::size_t offset = 8;
		// uint32: the number of region bytes after the header.
		static constexpr std::size_t length = 12;
		// The length of the header.
		static constexpr std::size_t size = 16;
	};


	// The header that starts a stream of StartSectors: the same magic, version and stream id as StreamHeaderLayout, then the first sector and
	// the flags. The sectors follow it, each the whole erase unit, in ring order: the first is the sector that holds the start position (or the
	// oldest one, when the start is clamped), and the last is the newest sector of the store, sent whole with its blank tail.
	struct SectorStreamHeaderLayout {
		// uint16: StreamMagic.
		static constexpr std::size_t magic = 0;
		// uint16: Version.
		static constexpr std::size_t version = 2;
		// uint32: the stream id of the StartSectors request.
		static constexpr std::size_t streamId = 4;
		// uint32: the sequence of the first sector of the stream. The sequences of the later sectors are the ones the sector headers carry.
		static constexpr std::size_t firstSequence = 8;
		// uint16: the number of sectors after the header. The stream's region bytes are sectorCount times the erase unit bytes.
		static constexpr std::size_t sectorCount = 12;
		// uint16: SectorFlags.
		static constexpr std::size_t flags = 14;
		// The length of the header.
		static constexpr std::size_t size = 16;
	};


	static constexpr std::uint16_t StreamMagic = 0x4C53;
	static constexpr std::size_t StreamHeaderBytes = StreamHeaderLayout::size;
	static constexpr std::size_t SectorStreamHeaderBytes = SectorStreamHeaderLayout::size;
	// Bit 0 of the flags: the start position was below the oldest one, so the stream starts at the oldest sector and the positions from the start
	// position to the oldest one are gone from the store.
	static constexpr std::uint16_t SectorFlagStartClamped = 0x0001U;


	// A run of region bytes of a stream: bytes from flashAddress. The region bytes of a stream are its runs in order. A StartRead stream is one
	// run; a StartSectors stream is one run per contiguous part of the ring, so at most two (the ring wraps the region's end once).
	struct StreamRun {
		std::uint32_t flashAddress = 0;
		std::uint32_t bytes = 0;
	};


	static constexpr std::size_t MaximumStreamRuns = 2;


	// One piece of a stream that the device stages: headerBytes of the stream header, then flashBytes of region bytes read from flashAddress.
	// A piece has one of the two parts, except that a stage's header piece may be followed by a region piece in the same stage.
	struct StreamPiece {
		std::size_t headerBytes = 0;
		std::uint32_t flashAddress = 0;
		std::size_t flashBytes = 0;
	};


	// The most pieces one stage of count bytes can hold: the header piece, then one per run.
	static constexpr std::size_t MaximumStreamPieces = 1 + MaximumStreamRuns;


	// The pieces of the stream bytes [position, position + count) of a stream made of runCount runs, in stream order, written to pieces. The
	// stream is the header, then the region bytes of the runs. Returns the number of pieces, at most MaximumStreamPieces. count is at least 1,
	// and position + count is within the stream.
	static constexpr std::size_t GetStreamPieces(const StreamRun* runs, std::size_t runCount, std::size_t position, std::size_t count,
		StreamPiece* pieces)
	{
		std::size_t pieceCount = 0;
		const std::size_t end = position + count;
		if (position < StreamHeaderBytes) {
			StreamPiece header {};
			header.headerBytes = (end < StreamHeaderBytes ? end : StreamHeaderBytes) - position;
			pieces[pieceCount] = header;
			pieceCount++;
		}

		// The region bytes of the stage, as positions in the region: the stream's region starts after the header.
		const std::size_t regionStart = position > StreamHeaderBytes ? position - StreamHeaderBytes : 0;
		const std::size_t regionEnd = end > StreamHeaderBytes ? end - StreamHeaderBytes : 0;
		std::size_t runBase = 0;
		for (std::size_t index = 0; index < runCount; index++) {
			const std::size_t runEnd = runBase + runs[index].bytes;
			const std::size_t from = regionStart > runBase ? regionStart : runBase;
			const std::size_t to = regionEnd < runEnd ? regionEnd : runEnd;
			if (from < to) {
				StreamPiece piece {};
				piece.flashAddress = runs[index].flashAddress + static_cast<std::uint32_t>(from - runBase);
				piece.flashBytes = to - from;
				pieces[pieceCount] = piece;
				pieceCount++;
			}

			runBase = runEnd;
		}

		return pieceCount;
	}


	// The runs of region bytes of a StartSectors stream: the sectorCount sectors from erase unit firstIndex, in ring order. The store's sectors are
	// contiguous in the region, so they wrap at the region's last erase unit: two runs at most, written to runs. The region starts at regionStart
	// (an address of the flash). Returns the number of runs, zero for no sector. firstIndex is below eraseUnitCount, and sectorCount is at most
	// eraseUnitCount.
	static constexpr std::size_t GetSectorRuns(std::uint32_t regionStart, std::uint32_t firstIndex, std::uint32_t sectorCount, std::uint32_t eraseUnitCount,
		std::uint32_t eraseUnitBytes, StreamRun* runs)
	{
		if (sectorCount == 0) {
			return 0;
		}

		const std::uint32_t firstRunSectors = sectorCount < eraseUnitCount - firstIndex ? sectorCount : eraseUnitCount - firstIndex;
		runs[0].flashAddress = regionStart + firstIndex * eraseUnitBytes;
		runs[0].bytes = firstRunSectors * eraseUnitBytes;
		if (sectorCount == firstRunSectors) {
			return 1;
		}

		runs[1].flashAddress = regionStart;
		runs[1].bytes = (sectorCount - firstRunSectors) * eraseUnitBytes;
		return 2;
	}


	// The GetInfo answer: InfoSize bytes, little-endian, no padding. The offsets are the byte positions of the fields.
	struct InfoLayout {
		// uint32: Version.
		static constexpr std::size_t version = 0;
		// uint32: the first byte of the region, as an address of the flash.
		static constexpr std::size_t regionStart = 4;
		// uint32: the size of the region in bytes.
		static constexpr std::size_t regionBytes = 8;
		// uint32: the erase unit of the store, in bytes. The store's sectors are this size.
		static constexpr std::size_t eraseUnitBytes = 12;
		// uint32: the size of a record in bytes (SensorRecord).
		static constexpr std::size_t recordBytes = 16;
		// uint32: the size of a slot in bytes: the record and its CRC-32.
		static constexpr std::size_t slotBytes = 20;
		// uint32: the State.
		static constexpr std::size_t state = 24;
		// uint32: records appended by the current or the last fill.
		static constexpr std::size_t recordsWritten = 28;
		// uint32: records the current or the last fill was asked to append.
		static constexpr std::size_t recordsRequested = 32;
		// uint32: the ResultStatus of the failure that put the device in Error, 0 (ok) when there is none.
		static constexpr std::size_t errorStatus = 36;
		// uint64: region bytes (without the stream header) of the current or the last stream that the host has received, counted when each IN
		// transfer completes.
		static constexpr std::size_t streamBytesSent = 40;
		// uint32: erase units erased by the current format. Zero outside a format.
		static constexpr std::size_t eraseUnitsDone = 48;
		// uint32: erase units of the region, the total a format erases.
		static constexpr std::size_t eraseUnitsTotal = 52;
		// uint64: the position of the oldest record the store holds (GetOldestPosition). An empty store gives the end position.
		static constexpr std::size_t oldestPosition = 56;
		// uint64: the position the next record gets (GetEndPosition). Every record the store holds has a position below it.
		static constexpr std::size_t endPosition = 64;
		// uint32: the slots of a sector, the records one sector holds (GetSlotsPerSector). Zero before the store is mounted.
		static constexpr std::size_t slotsPerSector = 72;
		// uint32: the sectors of the store, from the oldest to the newest (SectorCount). Zero before the store is mounted.
		static constexpr std::size_t sectorCount = 76;
		// uint32: the sectors of the current or the last StartSectors stream, zero outside one. A Preparing request has none yet, so the host
		// reads it once the state is Streaming.
		static constexpr std::size_t streamSectorCount = 80;
		// The length of the answer.
		static constexpr std::size_t size = 84;
	};


	static constexpr std::size_t InfoSize = InfoLayout::size;
};


static_assert(RingStoreDownloadProtocol::InfoLayout::streamSectorCount + 4 == RingStoreDownloadProtocol::InfoSize, "the stream sector count is the last field");
static_assert(RingStoreDownloadProtocol::StreamHeaderBytes == 16, "the stream header is 16 bytes");
static_assert(RingStoreDownloadProtocol::SectorStreamHeaderBytes == 16, "the sector stream header is 16 bytes");
