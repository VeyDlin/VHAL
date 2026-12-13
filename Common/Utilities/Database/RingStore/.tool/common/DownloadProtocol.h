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
	// The protocol version: the GetInfo layout and the stream header. The PC tool refuses any other GetInfo version.
	static constexpr std::uint32_t Version = 2U;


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
		Abort = 0x04
	};


	// The state of the device, as GetInfo reports it. Filling is a fill that is accepted and not yet formatted. Formatting is the erase of
	// the region at the start of a fill. Error holds the failure until Abort.
	enum class State : std::uint32_t {
		Idle = 0,
		Filling = 1,
		Streaming = 2,
		Error = 3,
		Formatting = 4
	};


	static constexpr std::size_t FillRequestBytes = 4;
	static constexpr std::size_t ReadRequestBytes = 12;


	// The header that starts every stream, little-endian, no padding, StreamHeaderBytes bytes. The PC skips everything before a header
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


	static constexpr std::uint16_t StreamMagic = 0x4C53;
	static constexpr std::size_t StreamHeaderBytes = StreamHeaderLayout::size;


	// One piece of a stream that the device stages: the header bytes it starts with, then flashBytes region bytes read from flashAddress.
	struct StreamPiece {
		std::size_t headerBytes = 0;
		std::uint32_t flashAddress = 0;
		std::size_t flashBytes = 0;
	};


	// The piece of the stream from stream position position, count bytes long. A stream is the header, then the region bytes from
	// regionOffset, so the stream positions below StreamHeaderBytes are header bytes and the rest are region bytes.
	static constexpr StreamPiece GetStreamPiece(std::uint32_t regionOffset, std::size_t position, std::size_t count) {
		StreamPiece piece {};
		if (position < StreamHeaderBytes) {
			piece.headerBytes = (StreamHeaderBytes - position) < count ? (StreamHeaderBytes - position) : count;
		}

		std::size_t regionPosition = position + piece.headerBytes > StreamHeaderBytes ? position + piece.headerBytes - StreamHeaderBytes : 0;
		piece.flashAddress = regionOffset + static_cast<std::uint32_t>(regionPosition);
		piece.flashBytes = count - piece.headerBytes;
		return piece;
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
		// The length of the answer.
		static constexpr std::size_t size = 56;
	};


	static constexpr std::size_t InfoSize = InfoLayout::size;
};


static_assert(RingStoreDownloadProtocol::InfoLayout::eraseUnitsTotal + 4 == RingStoreDownloadProtocol::InfoSize, "the erase unit total is the last field");
static_assert(RingStoreDownloadProtocol::StreamHeaderBytes == 16, "the stream header is 16 bytes");
