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


// The state of one download that a requester receives. Its window holds Window parts from base on: the parts below base are written to the
// sink, and each part in the window has one bit of held (it came and was written) and one bit of asked (it is in an ASK that is not answered
// yet). A part is in the window at the position of its index modulo Window, so the bits of a part that leaves the window are free for the part
// Window above it. A held part is never asked; a part that is neither held nor asked is a candidate for the next ASK.
template<std::size_t Window>
struct ReceiveTransfer {
	static constexpr std::size_t windowBytes = Window / 8;

	// The slot the entry is bound to. An entry claimed but not bound yet holds noSlot, which no request slot has.
	static constexpr uint8 noSlot = 0xFF;

	ISink* sink = nullptr;
	uint8 slot = noSlot;
	uint8 width = 0;
	uint32 size = 0;
	uint32 partBytes = 0;
	uint32 parts = 0;
	uint32 base = 0;
	uint32 dataTag = 0;
	// claimed: the requester slot of the request owns this entry. started: the START was taken and accepted. finished: the sink's Finish was
	// called, so no part is written any more. cancelPending: a CANCEL waits to be sent for the request.
	bool claimed = false;
	bool started = false;
	bool finished = false;
	bool cancelPending = false;
	// rearm: the deadline of the request is set from this Process's clock. arrived: a new part came since the last Process. paused: the sink
	// was busy since the last Process, so this Process asks for nothing. doneSent: the ASK with the done flag went out.
	bool rearm = false;
	bool arrived = false;
	bool paused = false;
	bool doneSent = false;
	// pauseRequested: the application paused the transfer, so no ASK goes out until Resume. resumeAskPending: the next ASK sent carries the
	// resume flag, so the sender drops the ranges it queued before.
	bool pauseRequested = false;
	bool resumeAskPending = false;
	// resumeRequested: the transfer starts at resumeBytes, rounded down to a part, when its START is taken. expectStart: a download resume, whose
	// START must carry expectedSize and expectedTag. dataChangedPending: such a START did not match; its CANCEL goes out, then the request ends
	// with the data-changed error.
	bool resumeRequested = false;
	bool expectStart = false;
	bool dataChangedPending = false;
	uint32 resumeBytes = 0;
	uint32 expectedSize = 0;
	uint32 expectedTag = 0;
	// progress: a part set a new bit since the last ASK check. stalled: the ASKs sent in a row with no new part; StallAsks ends the transfer
	// when it reaches the count of the layer.
	bool progress = false;
	uint32 stalled = 0;
	std::array<uint8, windowBytes> held{};
	std::array<uint8, windowBytes> asked{};


	// Takes the entry for the request of a slot, with its sink. Nothing is held or asked yet, and the START has not come.
	void Claim(ISink& target) {
		claimed = true;
		slot = noSlot;
		sink = &target;
		started = false;
		finished = false;
		cancelPending = false;
		rearm = false;
		arrived = false;
		paused = false;
		doneSent = false;
		pauseRequested = false;
		resumeAskPending = false;
		resumeRequested = false;
		expectStart = false;
		dataChangedPending = false;
		resumeBytes = 0;
		expectedSize = 0;
		expectedTag = 0;
		progress = false;
		stalled = 0;
		size = 0;
		partBytes = 0;
		parts = 0;
		base = 0;
		width = 0;
		dataTag = 0;
		held.fill(0);
		asked.fill(0);
	}


	// Frees the entry: its request has closed, so the sink is not used any more.
	void Release() {
		claimed = false;
		slot = noSlot;
		sink = nullptr;
	}


	// Binds the entry to the requester slot of its request. The bind is made before the REQUEST goes out, so a packet that comes during the
	// send finds the sink of the request.
	void Bind(uint8 slotIndex) {
		slot = slotIndex;
	}


	// Takes the binding away, when the REQUEST did not go out.
	void Unbind() {
		slot = noSlot;
	}


	// Pauses the transfer: no ASK goes out until Resume. A paused transfer is paused already, so the call changes nothing.
	void Pause() {
		pauseRequested = true;
	}


	// Resumes the transfer: the parts of the window that are not held are asked again, and the next ASK carries the resume flag. A transfer that
	// is not paused changes nothing.
	void Resume() {
		if (!pauseRequested) {
			return;
		}

		pauseRequested = false;
		resumeAskPending = true;
		LoseAll();
	}


	// Resumes from bytes: the transfer starts at that part, and its first ASK carries the resume flag. Called before the START is taken.
	void ResumeFrom(uint32 bytes) {
		resumeRequested = true;
		resumeBytes = bytes;
	}


	// A download resume: the START must carry this size and data tag, or the transfer ends with the data-changed error. Called before the START.
	void ExpectStart(uint32 sizeBytes, uint32 tag) {
		expectStart = true;
		expectedSize = sizeBytes;
		expectedTag = tag;
	}


	// Starts the transfer with the fields of an accepted START. The first ASK goes out at the next Process.
	void Begin(uint32 sizeBytes, uint32 partSize, uint8 partWidth, uint32 tag) {
		size = sizeBytes;
		partBytes = partSize;
		width = partWidth;
		dataTag = tag;
		// The ceiling of the division in 32 bits: the quotient is at most sizeBytes, and partSize is not 0 (the START was refused otherwise).
		parts = sizeBytes / partSize + (sizeBytes % partSize != 0 ? 1U : 0U);
		started = true;
		rearm = true;
		// A resume starts at the part that holds its bytes, rounded down, and asks again with the resume flag. A part past the data is not in it.
		if (resumeRequested) {
			base = std::min<uint32>(resumeBytes / partSize, parts);
			resumeAskPending = true;
		}
	}


	// True when the part is in the window: from base on, Window parts.
	bool InWindow(uint32 index) const {
		return index >= base && static_cast<uint64>(index) - base < Window;
	}


	bool Held(uint32 index) const {
		return Bit(held, index);
	}


	bool Asked(uint32 index) const {
		return Bit(asked, index);
	}


	// The part came and is written: it is held, and it is no longer asked.
	void Hold(uint32 index) {
		SetBit(held, index, true);
		SetBit(asked, index, false);
	}


	void SetAsked(uint32 index, bool value) {
		SetBit(asked, index, value);
	}


	// The end of the window: the first index above it, or the count of parts when that is nearer.
	uint32 End() const {
		const uint64 window = static_cast<uint64>(base) + Window;
		return static_cast<uint32>(std::min<uint64>(window, parts));
	}


	// The parts of the window that are asked and not held.
	std::size_t Outstanding() const {
		std::size_t count = 0;
		const uint32 end = End();
		for (uint32 index = base; index < end; index++) {
			if (Asked(index)) {
				count++;
			}
		}

		return count;
	}


	// A part that a link which keeps order has passed is lost: each asked part below index that is not held is no longer asked.
	void LoseBelow(uint32 index) {
		for (uint32 earlier = base; earlier < index; earlier++) {
			if (Asked(earlier) && !Held(earlier)) {
				SetBit(asked, earlier, false);
			}
		}
	}


	// The reply timeout passed with no part: every asked part that is not held counts as lost.
	void LoseAll() {
		const uint32 end = End();
		for (uint32 index = base; index < end; index++) {
			SetBit(asked, index, false);
		}
	}


	// Moves base over the parts that are held, so the window moves up and its positions are free again.
	void Advance() {
		while (base < parts && Held(base)) {
			SetBit(held, base, false);
			base++;
		}
	}


	// The bytes of a part: partBytes, and the rest of the data for the last part.
	std::size_t PartLength(uint32 index) const {
		const uint64 offset = static_cast<uint64>(index) * partBytes;
		const uint64 left = static_cast<uint64>(size) - offset;
		return static_cast<std::size_t>(std::min<uint64>(partBytes, left));
	}


	// The parts of the window that are neither held nor asked, as ranges in order, at most ranges.size() of them. Returns the count.
	std::size_t Candidates(std::span<RequestWire::PartRange> ranges) const {
		std::size_t count = 0;
		const uint32 end = End();
		uint32 index = base;
		while (index < end && count < ranges.size()) {
			if (Held(index) || Asked(index)) {
				index++;
				continue;
			}

			const uint32 first = index;
			while (index < end && index - first < 0xFFFFu && !Held(index) && !Asked(index)) {
				index++;
			}

			ranges[count].first = first;
			ranges[count].length = static_cast<uint16>(index - first);
			count++;
		}

		return count;
	}


private:
	static bool Bit(const std::array<uint8, windowBytes>& bits, uint32 index) {
		const std::size_t position = index % Window;
		return ((bits[position / 8] >> (position % 8)) & 1u) != 0;
	}


	static void SetBit(std::array<uint8, windowBytes>& bits, uint32 index, bool value) {
		const std::size_t position = index % Window;
		const uint8 mask = static_cast<uint8>(1u << (position % 8));
		if (value) {
			bits[position / 8] = static_cast<uint8>(bits[position / 8] | mask);
		} else {
			bits[position / 8] = static_cast<uint8>(bits[position / 8] & ~mask);
		}
	}
};


}
