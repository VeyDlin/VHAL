#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace VUB {


// The CRC-32 state of a sender, kept only when the layer has TransferCrc. CrcType is the layer's CRC-32 type (its engine). known: the source gave
// its CRC in advance, and knownValue is it. Otherwise running is the CRC of the bytes below cursor, which the sender has read in order, and the
// catch-up reads the rest after the ask that says done. finishing: a download's ask said done, so its FINAL waits until the CRC is whole.
template<typename CrcType>
struct SenderCrc {
	CrcType running{};
	uint32 cursor = 0;
	bool known = false;
	uint32 knownValue = 0;
	bool finishing = false;


	void Begin(ISource& source) {
		Result<uint32> sourceCrc = source.Crc32();
		known = sourceCrc.IsOk();
		knownValue = known ? sourceCrc.Value() : uint32{0};
		running.Reset();
		cursor = 0;
		finishing = false;
	}
};


// The empty stand-in of SenderCrc for a layer without TransferCrc.
struct NoSenderCrc {
};


// The sender of one transfer, held by a ticket of a responder (a download) or by a slot of a requester (an upload). Begin takes the source. A
// download sends its START first; an upload sends none, and the host fills the START tail of its request with TailPacket. After that, the
// parts that the receiver asks for are read from the source into the packet at each call. Asks is the queue of the ranges the receiver asked
// for, in order, and queued counts them. A failure is the code of an error final that the next Process sends. The layer's Plan gives the part
// size, the largest transfer and the ask count; the number and the tag of the request are given with each packet, so the engine holds no
// request identity.
template<typename Plan, TransferDirection direction>
struct TransferSender {
	// The bytes of one read of the CRC catch-up: a small stack buffer, read in chunks.
	static constexpr std::size_t catchUpChunk = 32;

	// What an ASK did, for the host: ignored changes nothing, done ends the download with the final, and queued arms the ticket's deadline.
	enum class AskOutcome : uint8 {
		ignored,
		done,
		queued
	};


	ISource* source = nullptr;
	uint32 size = 0;
	uint32 partBytes = 0;
	uint8 width = 0;
	uint8 status = 0;
	uint8 failure = 0;
	uint8 queued = 0;
	bool startPending = false;
	std::array<RequestWire::PartRange, Plan::askCount> asks{};
	[[no_unique_address]] std::conditional_t<Plan::transferCrc, SenderCrc<typename Plan::TransferCrcType>, NoSenderCrc> crc{};


	// Takes the source, with the status of its final. A download's START goes out with the next packet, so no part is read before it. An upload
	// has no START: its request carries the tail, which the host asks for with TailPacket.
	void Begin(ISource& newSource, uint8 finalStatus) {
		source = &newSource;
		size = newSource.Size();
		partBytes = 0;
		width = 0;
		status = finalStatus;
		failure = 0;
		queued = 0;
		startPending = direction == TransferDirection::download;
		if constexpr (Plan::transferCrc) {
			crc.Begin(newSource);
		}
	}


	// Drops the source: the sender holds nothing of the download after its final.
	void Release() {
		source = nullptr;
		queued = 0;
	}


	// Takes an ASK of the transfer. The ranges it asks for join the queue, in order; an ASK that names a part past the data, or that the queue
	// has no room for, is ignored. A data tag that is not the source's sets the failure. invalidData when the ASK does not decode. An upload
	// ignores a packet of another kind, since the layer routes its asks by kind.
	ResultStatus TakeAsk(std::span<const uint8> packet, AskOutcome& outcome) {
		outcome = AskOutcome::ignored;
		if constexpr (direction == TransferDirection::upload) {
			if (packet.empty() || packet[0] != AskKindOf(direction)) {
				return ResultStatus::ok;
			}
		}

		if (packet.size() < RequestWire::AskHeader) {
			return ResultStatus::invalidData;
		}

		if (packet[9] > Plan::askCount) {
			return ResultStatus::ok;
		}

		std::array<RequestWire::PartRange, Plan::askCount> ranges{};
		RequestWire::AskFields ask{};
		if (!RequestWire::DecodeAskOfKind(AskKindOf(direction), packet, width, ask, ranges)) {
			return ResultStatus::invalidData;
		}

		if (failure != 0) {
			return ResultStatus::ok;
		}

		if (source->Tag() != ask.dataTag) {
			failure = RequestWire::CodeDataChanged;
			return ResultStatus::ok;
		}

		// A resume ASK drops the ranges queued before it: the receiver asks again for what it does not hold, so the old ranges are stale.
		if ((ask.flags & RequestWire::AskResumeFlag) != 0) {
			queued = 0;
		}

		if ((ask.flags & RequestWire::AskDoneFlag) != 0) {
			outcome = AskOutcome::done;
			if constexpr (Plan::transferCrc) {
				crc.finishing = true;
			}

			return ResultStatus::ok;
		}

		if (partBytes == 0) {
			return ResultStatus::ok;
		}

		const uint32 parts = PartCount(size, partBytes);
		for (std::size_t index = 0; index < ask.count; index++) {
			if (ranges[index].first >= parts || ranges[index].length > parts - ranges[index].first) {
				return ResultStatus::ok;
			}
		}

		if (static_cast<std::size_t>(queued) + ask.count > Plan::askCount) {
			return ResultStatus::ok;
		}

		for (std::size_t index = 0; index < ask.count; index++) {
			asks[queued] = ranges[index];
			queued++;
		}

		outcome = AskOutcome::queued;
		return ResultStatus::ok;
	}


	// The part size of an upload or a download: the configured one, or, when none is configured, the room of a packet of room bytes below the
	// part header of the widest part number. Returns 0 when the room holds no part at all.
	static uint32 ChosenPartBytes(std::size_t room) {
		constexpr std::size_t headerBytes = RequestWire::PartHeader + RequestWire::MaxPartWidth;
		if (Plan::partBytes != 0) {
			return Plan::partBytes;
		}

		if (room <= headerBytes) {
			return 0;
		}

		return static_cast<uint32>(std::min<std::size_t>(room - headerBytes, 0xFFFFu));
	}


	// The START of the download. Its part size is the configured one, or the room of the packet when none is configured. The width of the part
	// number follows from the largest transfer and that part size. Returns the length of the packet; invalidParameter when out has no room.
	Result<std::size_t> StartPacket(uint16 number, uint8 tag, std::span<uint8> out) requires (direction == TransferDirection::download) {
		constexpr std::size_t headerBytes = RequestWire::PartHeader + RequestWire::MaxPartWidth;
		const uint32 newPartBytes = ChosenPartBytes(out.size());
		if (newPartBytes == 0 || static_cast<std::size_t>(newPartBytes) + headerBytes > out.size()) {
			return ResultStatus::invalidParameter;
		}

		const uint8 newWidth = RequestWire::PartWidthFor(PartCount(Plan::maxTransferBytes, newPartBytes) - 1);
		RequestWire::StartFields start{};
		start.number = number;
		start.tag = tag;
		start.size = size;
		start.partBytes = static_cast<uint16>(newPartBytes);
		start.width = newWidth;
		start.dataTag = source->Tag();
		if constexpr (Plan::transferCrc) {
			start.hasCrc = crc.known;
			start.crc = crc.knownValue;
		}

		std::size_t length = RequestWire::EncodeStart(start, out);
		if (length == 0) {
			return ResultStatus::invalidParameter;
		}

		partBytes = newPartBytes;
		width = newWidth;
		startPending = false;
		return length;
	}


	// The START tail of an upload request, filled into out: the size, the part size, the width and the data tag of the source. The part size is
	// the configured one, or the room of an UPLOAD PART of largestPacket bytes when none is configured. The request's number and tag come first,
	// so the tail carries none. Returns the length of the tail, or invalidParameter when out has no room for it.
	Result<std::size_t> TailPacket(std::span<uint8> out, std::size_t largestPacket) requires (direction == TransferDirection::upload) {
		const uint32 newPartBytes = ChosenPartBytes(largestPacket);
		if (newPartBytes == 0) {
			return ResultStatus::invalidParameter;
		}

		const uint8 newWidth = RequestWire::PartWidthFor(PartCount(Plan::maxTransferBytes, newPartBytes) - 1);
		RequestWire::StartFields start{};
		start.size = size;
		start.partBytes = static_cast<uint16>(newPartBytes);
		start.width = newWidth;
		start.dataTag = source->Tag();
		if constexpr (Plan::transferCrc) {
			start.hasCrc = crc.known;
			start.crc = crc.knownValue;
		}

		std::size_t length = RequestWire::EncodeUploadTail(start, out);
		if (length == 0) {
			return ResultStatus::invalidParameter;
		}

		partBytes = newPartBytes;
		width = newWidth;
		return length;
	}


	// The part at the head of the queue, read from the source into the packet. A busy source keeps the range for the next call. Another read
	// error ends the transfer at the next Process. The host marks the packet as not acknowledged.
	Result<std::size_t> PartPacket(uint16 number, uint8 tag, std::span<uint8> out) {
		const std::size_t header = RequestWire::PartHeader + width;
		const uint32 first = asks[0].first;
		const uint64 offset = static_cast<uint64>(first) * partBytes;
		const uint32 bytes = static_cast<uint32>(std::min<uint64>(partBytes, static_cast<uint64>(size) - offset));
		if (header + bytes > out.size()) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus read = source->Read(static_cast<uint32>(offset), out.subspan(header, bytes));
		if (read == ResultStatus::busy) {
			return ResultStatus::noDataAvailable;
		}

		if (read != ResultStatus::ok) {
			failure = RequestWire::CodeInvalidData;
			return ResultStatus::noDataAvailable;
		}

		if constexpr (Plan::transferCrc) {
			// The bytes read in order extend the running CRC; a part read out of order is added by the catch-up instead.
			if (!crc.known && static_cast<uint64>(crc.cursor) == offset) {
				crc.running.Add(out.subspan(header, bytes));
				crc.cursor += bytes;
			}
		}

		RequestWire::PartFields part{};
		part.number = number;
		part.tag = tag;
		part.index = first;
		std::size_t length = RequestWire::EncodePartOfKind(PartKindOf(direction), part, out.subspan(header, bytes), width, out);
		if (length == 0) {
			return ResultStatus::invalidParameter;
		}

		RequestWire::PartRange& head = asks[0];
		head.first++;
		head.length--;
		if (head.length == 0) {
			for (std::size_t index = 1; index < queued; index++) {
				asks[index - 1] = asks[index];
			}

			queued--;
		}

		return length;
	}


	// The data is whole for the CRC: the source gave its CRC, or the sender has read every byte in order. Always true without TransferCrc.
	bool CrcReady() const {
		if constexpr (Plan::transferCrc) {
			return crc.known || crc.cursor == size;
		} else {
			return true;
		}
	}


	// The CRC-32 of the whole data, for the FINAL or the END: the source's, or the running one once the data is whole.
	uint32 CrcValue() const {
		if constexpr (Plan::transferCrc) {
			return crc.known ? crc.knownValue : static_cast<uint32>(crc.running.Get());
		} else {
			return 0;
		}
	}


	// True when a download's ask said done and its FINAL waits for the CRC. Always false without TransferCrc.
	bool Finishing() const {
		if constexpr (Plan::transferCrc) {
			return crc.finishing;
		} else {
			return false;
		}
	}


	// The catch-up of the CRC: reads the data from the cursor to its end, in chunks of catchUpChunk bytes, and at most one part's length per call.
	// A busy source waits for the next call; another error ends the transfer through failure. Called after the ask that says done.
	void CatchUp() {
		if constexpr (Plan::transferCrc) {
			std::size_t budget = partBytes;
			while (failure == 0 && !crc.known && crc.cursor < size && budget > 0) {
				const std::size_t left = static_cast<std::size_t>(size - crc.cursor);
				const std::size_t length = std::min<std::size_t>(std::min<std::size_t>(catchUpChunk, left), budget);
				std::array<uint8, catchUpChunk> chunk{};
				const ResultStatus read = source->Read(crc.cursor, std::span<uint8>(chunk.data(), length));
				if (read == ResultStatus::busy) {
					return;
				}

				if (read != ResultStatus::ok) {
					failure = RequestWire::CodeInvalidData;
					return;
				}

				crc.running.Add(std::span<const uint8>(chunk.data(), length));
				crc.cursor += static_cast<uint32>(length);
				budget -= length;
			}
		}
	}


	// The number of parts of a size: the last one may be shorter. partBytes is not 0 where this is called. The division is in 32 bits, which a
	// 64-bit division would link as a runtime call.
	static uint32 PartCount(uint32 size, uint32 partBytes) {
		return size / partBytes + (size % partBytes != 0 ? 1U : 0U);
	}
};


// The entry of an upload of a requester: the sender of one transfer, kept by the layer for each transfer it runs. A claimed entry is bound to
// the slot of its request once the request is open, and it is freed when the request closes. ending is set by the ask that says done; the END
// goes out once after it, and endSent records that it went.
template<typename Plan>
struct UploadEntry {
	// The slot the entry is bound to. A claimed entry whose request is not bound yet holds noSlot, which no request slot has.
	static constexpr uint8 noSlot = 0xFF;

	TransferSender<Plan, TransferDirection::upload> sender{};
	// The START tail of the request of the upload, filled when the upload is claimed: the request's send copies it after the user body.
	std::array<uint8, Plan::transferCrc ? RequestWire::UploadTailCrcSize : RequestWire::UploadTailSize> tail{};
	std::size_t tailLength = 0;
	uint8 slot = noSlot;
	bool claimed = false;
	bool ending = false;
	bool endSent = false;


	// Takes the entry for an upload of source. Nothing is bound until the request's slot is.
	void Claim(ISource& source) {
		claimed = true;
		slot = noSlot;
		ending = false;
		endSent = false;
		sender.Begin(source, RequestWire::CodeOk);
	}


	// Binds the entry to the slot of its request, and takes the binding back when the request cannot be sent.
	void Bind(uint8 slotIndex) {
		slot = slotIndex;
	}


	void Unbind() {
		slot = noSlot;
	}


	// Frees the entry: its request has closed, so its source is not read any more.
	void Release() {
		claimed = false;
		slot = noSlot;
		ending = false;
		endSent = false;
		sender.Release();
	}
};


}
