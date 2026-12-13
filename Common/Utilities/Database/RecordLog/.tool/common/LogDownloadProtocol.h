#pragma once
#include <cstddef>
#include <cstdint>


// Protocol between the log download demo of the nRF52840 (.demo/NRF52840/Application/DemoLogDownload) and its PC tool (logdump).
// Both sides include this header, so it uses only <cstdint> and <cstddef> and builds for the MCU and for the PC. The identities
// (the product ID, the interface GUID and the vendor code) are in Common/Protocols/Usb/.tool/common/DemoProducts.h.
//
// The requests are vendor requests to the interface: wIndex = InterfaceNumber, and the bulk endpoints are the ones below. Every
// multi-byte value is little-endian. The device works through one request at a time: a request that does not fit the state stalls.
struct LogDownloadProtocol {
	static constexpr std::uint8_t InterfaceNumber = 0;
	static constexpr std::uint8_t BulkInAddress = 0x81;
	// 0x02, not 0x01: on fsdev the IN and OUT of one number share a register, so 0x81 and 0x01 would both stay single-buffered.
	static constexpr std::uint8_t BulkOutAddress = 0x02;
	static constexpr std::uint16_t BulkPacketSize = 64;
	// The layout version of GetInfo. The PC tool refuses any other value.
	static constexpr std::uint32_t Version = 1U;


	enum class Request : std::uint8_t {
		// IN (bmRequestType 0xC1), no wValue, InfoSize bytes: the device state and the layout of the log (see InfoLayout).
		GetInfo = 0x01,
		// OUT (0x41), wValue 0, a data stage of 4 bytes: the number of records to append (uint32). Refused unless the device is idle.
		// The device formats the log, then appends MakeRecord(0..count-1) from its main loop. Progress is in GetInfo.
		StartFill = 0x02,
		// OUT (0x41), wValue 0, a data stage of 8 bytes: the region offset (uint32), then the length (uint32). The device streams the
		// raw region bytes [offset, offset + length) on bulk IN. Refused unless the device is idle, or when the range leaves the region.
		StartRead = 0x03,
		// OUT (0x41), wValue 0, no data. Stops a fill or a stream and returns the device to idle. Always accepted.
		Abort = 0x04
	};


	// The state of the device, as GetInfo reports it. Error holds the failure until Abort.
	enum class State : std::uint32_t {
		Idle = 0,
		Filling = 1,
		Streaming = 2,
		Error = 3
	};


	static constexpr std::size_t FillRequestBytes = 4;
	static constexpr std::size_t ReadRequestBytes = 8;


	// The GetInfo answer: InfoSize bytes, little-endian, no padding. The offsets are the byte positions of the fields.
	struct InfoLayout {
		// uint32: Version.
		static constexpr std::size_t version = 0;
		// uint32: the first byte of the region, as an address of the flash.
		static constexpr std::size_t regionStart = 4;
		// uint32: the size of the region in bytes.
		static constexpr std::size_t regionBytes = 8;
		// uint32: the erase unit of the log, in bytes. The log's sectors are this size.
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
		// uint64: bytes of the current or the last stream that the host has received, counted when each IN transfer completes.
		static constexpr std::size_t streamBytesSent = 40;
		// The length of the answer.
		static constexpr std::size_t size = 48;
	};


	static constexpr std::size_t InfoSize = InfoLayout::size;
};


static_assert(LogDownloadProtocol::InfoLayout::streamBytesSent + 8 == LogDownloadProtocol::InfoSize, "the stream counter is the last field");
