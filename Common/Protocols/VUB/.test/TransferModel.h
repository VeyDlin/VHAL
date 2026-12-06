#pragma once
#include "LinkFaults.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Protocols/VUB/TestKit/Random.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The parts of the transfer models that a download and an upload share: the generated data, the sink that keeps what it is given, and the
// packet line between two requests layers. Each model file includes it once.


// The byte of the transfer's data at an offset.
inline uint8 ModelByte(uint32 offset) {
	return static_cast<uint8>((offset * 167u + (offset >> 5)) & 0xFFu);
}


// The data of a transfer: generated, so a megabyte is no buffer. A download's source is the device's; an upload's is the requester's.
class ModelSource : public VUB::ISource {
public:
	ModelSource(uint32 sizeBytes, uint32 tagValue) : size(sizeBytes), tag(tagValue) {
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = ModelByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}


private:
	uint32 size = 0;
	uint32 tag = 0;
};


// The sink of a transfer: it keeps the data, counts the writes at each offset, and can answer busy with a chance in percent, from its own seed,
// or nine times in ten. Its Finish is called once; more than one call is kept, so the model sees it.
class ModelSink : public VUB::ISink {
public:
	std::array<uint8, 1048576> data{};
	std::array<uint8, 1048576> writes{};
	std::size_t calls = 0;
	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
	uint32 busyPercent = 0;
	bool busyNinePerTen = false;
	VUB::Random busyRandom{1};
	// When armed, the first write at busyOnceOffset is busy, and the rest of the writes follow the rule above.
	bool busyOnceArmed = false;
	uint32 busyOnceOffset = 0;


	// Clears the first size bytes of the data and the writes, and sets the busy rule of the run.
	void Reset(uint32 size, uint32 busyChance, bool ninePerTen, uint32 seed) {
		std::fill(data.begin(), data.begin() + size, uint8{0});
		std::fill(writes.begin(), writes.begin() + size, uint8{0});
		calls = 0;
		finishes = 0;
		finalResult = ResultStatus::notAvailable;
		finalSize = 0;
		busyPercent = busyChance;
		busyNinePerTen = ninePerTen;
		busyOnceArmed = false;
		busyRandom = VUB::Random(seed);
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		const std::size_t call = calls;
		calls++;
		const bool onceBusy = busyOnceArmed && offset == busyOnceOffset;
		if (onceBusy) {
			busyOnceArmed = false;
		}

		const bool busy = onceBusy || (busyNinePerTen ? (call % 10 != 9) : busyRandom.Chance(busyPercent));
		if (busy) {
			return ResultStatus::busy;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writes[offset]++;
		return ResultStatus::ok;
	}


	// The bytes stored at an offset, for the CRC check of a transfer with TransferCrc.
	ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) override {
		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = data[offset + index];
		}

		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishes++;
		finalResult = result;
		finalSize = size;
	}
};


// The one sink of the runs: a megabyte of data is too much for the stack of a run.
inline ModelSink& SharedSink() {
	static ModelSink sink;
	return sink;
}


// A packet of the line: its bytes, and the time it is due. A line that keeps order gives the packets due times that never fall.
struct LinePacket {
	std::array<uint8, 64> bytes{};
	std::size_t length = 0;
	uint32 due = 0;
};


// One direction of the packet line. It drops by LinkFaults, duplicates by a chance, and delays each copy by up to maxDelayMs. On a line that
// keeps order, a copy is never due before the one sent before it. The ASK packets it carries are counted, for the pacing bound.
class ModelLine {
public:
	ModelLine(uint32 seed, uint32 dropPercent, uint32 dupPercent, uint32 maxDelayMs, bool reorders) :
		faults(LinkFaultPlan{seed, dropPercent, 0, 0, 0}),
		random(seed ^ 0x5BD1E995u),
		dupPercent(dupPercent),
		maxDelayMs(maxDelayMs),
		reorders(reorders)
	{
	}


	ResultStatus Send(std::span<const uint8> packet) {
		if (packet.size() > 64) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 64> copy{};
		std::copy(packet.begin(), packet.end(), copy.begin());
		if (faults.Item(std::span<uint8>(copy.data(), packet.size())) == LinkFaults::Fate::drop) {
			return ResultStatus::ok;
		}

		if (packet.size() > 0 && (packet[0] == VUB::RequestWire::KindAsk || packet[0] == VUB::RequestWire::KindUploadAsk)) {
			asks++;
		}

		const uint32 copies = random.Chance(dupPercent) ? 2 : 1;
		for (uint32 index = 0; index < copies; index++) {
			LinePacket entry{};
			entry.length = packet.size();
			std::copy(packet.begin(), packet.end(), entry.bytes.begin());
			entry.due = now + random.Below(maxDelayMs + 1);
			if (!reorders) {
				entry.due = std::max(entry.due, lastDue);
				lastDue = entry.due;
			}

			queue.push_back(entry);
		}

		return ResultStatus::ok;
	}


	// Hands each packet that is due at now to the sink of the line, earliest first, and removes it from the line.
	template<typename Fn>
	void Deliver(uint32 nowMs, Fn&& deliver) {
		now = nowMs;
		while (true) {
			std::size_t best = queue.size();
			for (std::size_t index = 0; index < queue.size(); index++) {
				if (queue[index].due <= nowMs && (best == queue.size() || queue[index].due < queue[best].due)) {
					best = index;
				}
			}

			if (best == queue.size()) {
				return;
			}

			LinePacket entry = queue[best];
			queue.erase(queue.begin() + static_cast<std::ptrdiff_t>(best));
			deliver(std::span<const uint8>(entry.bytes.data(), entry.length));
		}
	}


	std::size_t asks = 0;


private:
	LinkFaults faults;
	VUB::Random random;
	uint32 dupPercent = 0;
	uint32 maxDelayMs = 0;
	bool reorders = false;
	uint32 now = 0;
	uint32 lastDue = 0;
	std::vector<LinePacket> queue;
};


// An outbox sends into its line: the owner is the ModelLine.
inline ResultStatus SendIntoLine(void* owner, std::span<const uint8> packet, const VUB::Meta&) {
	ModelLine* line = static_cast<ModelLine*>(owner);
	return line->Send(packet);
}
