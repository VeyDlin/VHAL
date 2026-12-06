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


// The sender of one download, held by a ticket of a responder. Begin takes the source; the START goes out first, then the parts that the
// receiver asks for, read from the source into the packet at each call. Asks is the queue of the ranges the receiver asked for, in order, and
// queued counts them. A failure is the code of an error final that the next Process sends. The layer's Plan gives the part size, the largest
// transfer and the ask count; the number and the tag of the request are given with each packet, so the engine holds no request identity.
template<typename Plan>
struct TransferSender {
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


	// Takes the source of a download, with the status of its final. The START goes out with the next packet, so no part is read before it.
	void Begin(ISource& newSource, uint8 finalStatus) {
		source = &newSource;
		size = newSource.Size();
		partBytes = 0;
		width = 0;
		status = finalStatus;
		failure = 0;
		queued = 0;
		startPending = true;
	}


	// Drops the source: the sender holds nothing of the download after its final.
	void Release() {
		source = nullptr;
		queued = 0;
	}


	// Takes an ASK of the download. The ranges it asks for join the queue, in order; an ASK that names a part past the data, or that the queue
	// has no room for, is ignored. A data tag that is not the source's sets the failure. invalidData when the ASK does not decode.
	ResultStatus TakeAsk(std::span<const uint8> packet, AskOutcome& outcome) {
		outcome = AskOutcome::ignored;
		if (packet[9] > Plan::askCount) {
			return ResultStatus::ok;
		}

		std::array<RequestWire::PartRange, Plan::askCount> ranges{};
		RequestWire::AskFields ask{};
		if (!RequestWire::DecodeAsk(packet, width, ask, ranges)) {
			return ResultStatus::invalidData;
		}

		if (failure != 0) {
			return ResultStatus::ok;
		}

		if (source->Tag() != ask.dataTag) {
			failure = RequestWire::CodeDataChanged;
			return ResultStatus::ok;
		}

		if ((ask.flags & RequestWire::AskDoneFlag) != 0) {
			outcome = AskOutcome::done;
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


	// The START of the download. Its part size is the configured one, or the room of the packet when none is configured. The width of the part
	// number follows from the largest transfer and that part size. Returns the length of the packet; invalidParameter when out has no room.
	Result<std::size_t> StartPacket(uint16 number, uint8 tag, std::span<uint8> out) {
		constexpr std::size_t headerBytes = RequestWire::PartHeader + RequestWire::MaxPartWidth;
		uint32 newPartBytes = Plan::partBytes;
		if (newPartBytes == 0) {
			if (out.size() <= headerBytes) {
				return ResultStatus::invalidParameter;
			}

			newPartBytes = static_cast<uint32>(std::min<std::size_t>(out.size() - headerBytes, 0xFFFFu));
		}

		if (static_cast<std::size_t>(newPartBytes) + headerBytes > out.size()) {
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
		std::size_t length = RequestWire::EncodeStart(start, out);
		if (length == 0) {
			return ResultStatus::invalidParameter;
		}

		partBytes = newPartBytes;
		width = newWidth;
		startPending = false;
		return length;
	}


	// The part at the head of the queue, read from the source into the packet. A busy source keeps the range for the next call. Another read
	// error ends the download at the next Process. The host marks the packet as not acknowledged.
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

		RequestWire::PartFields part{};
		part.number = number;
		part.tag = tag;
		part.index = first;
		std::size_t length = RequestWire::EncodePart(part, out.subspan(header, bytes), width, out);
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


	// The number of parts of a size: the last one may be shorter. partBytes is not 0 where this is called.
	static uint32 PartCount(uint32 size, uint32 partBytes) {
		return static_cast<uint32>((static_cast<uint64>(size) + partBytes - 1) / partBytes);
	}
};


}
