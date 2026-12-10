#pragma once
#include <Protocols/USB/Class/Common/BulkEndpointEngine.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <algorithm>
#include <array>
#include <span>


// The data behind a bulk engine in buffered mode: an ISR-safe TX ring the application writes, an ISR-safe RX ring the application
// reads, and the transfer buffers of the engine. The owner forwards the engine's hooks to the ProduceIn() ... ResetData() methods
// below (HasMoreIn() goes to HasQueuedIn()), and its public Write(), Read() and the counts to the ring methods (after its own
// session check). Each owner answers EndsIdleRunsWithZeroLengthPacket() with true: the host of a ring channel reads until a short packet.
//
// TxBufferSize and RxBufferSize are the ring sizes in bytes. RxBufferSize must hold one whole OUT transfer, because an OUT transfer is
// armed only when its whole buffer fits. PacketsPerTransfer is the length of each IN transfer buffer in units of 64 bytes, not in
// packets: the buffer is PacketsPerTransfer * 64 bytes, so the RAM for IN is InStageCount * PacketsPerTransfer * 64 bytes. At full
// speed a transfer is PacketsPerTransfer packets of 64 bytes. At high speed a transfer is PacketsPerTransfer / 8 packets of 512 bytes,
// so the buffer must be a multiple of 8 units for the session to open (the engine refuses it otherwise).
//
// OutPacketsPerTransfer is the length of the OUT transfer buffer in units of 64 bytes, and it defaults to one. At high speed one
// 512-byte packet is eight units, so the OUT buffer is a whole packet when it is a multiple of eight. An OUT transfer completes on a
// short packet or when its buffer is full, so a buffer of several packets holds a host write that is a whole number of packets and
// has no zero-length packet after it: the bytes stay in the buffer and never reach Read(). A channel with more than one packet per OUT
// transfer therefore needs its host to end every write with a short packet or a zero-length packet. A one-packet buffer delivers every
// write whole, with or without one: Windows' usbser.sys and WinUSB send no zero-length packet by default (measured: a 64-byte write hung
// on the four-packet OUT buffer of the vendor raw channel, and its looped counter stayed at 64).
//
// Each ring call is one critical section, and the copy inside it is at most RingCopyBytes long. The default is the full-speed packet,
// so the masked interrupts stay short on a full-speed part. A high-speed device may raise it to 512 bytes or to its stage size: fewer
// sections, each masking the interrupts for a longer copy. Critical sections nest, so the ring calls may also run inside the
// application's own section.
//
// StageAlignment is the alignment in bytes of the stage buffers, the IN buffers and the OUT buffer, and it is a power of two. It is
// 1 by default, which is the byte alignment the buffers have on their own, so nothing changes. A DMA port moves an aligned stage
// without a copy, and a port that copies otherwise runs slower. The ESP32-P4 buffer DMA family wants 64, its cache line: an OUT stage
// must start and end on one, and an IN stage must start on a 4-byte boundary, which 64 also gives. The cost is up to
// StageAlignment - 1 bytes of padding before each aligned member, plus the object's alignment.
template<
	uint16 TxBufferSize,
	uint16 RxBufferSize,
	uint8 PacketsPerTransfer = 8,
	uint8 OutPacketsPerTransfer = 1,
	uint16 RingCopyBytes = BulkEndpointEngine::FullSpeedPacketSize,
	uint16 StageAlignment = 1>
class BufferedBulkChannel {
	static_assert(PacketsPerTransfer > 0, "A transfer buffer holds at least one packet");
	static_assert(OutPacketsPerTransfer > 0, "An OUT transfer buffer holds at least one packet");
	static_assert(RingCopyBytes >= 1, "RingCopyBytes is at least 1");
	static_assert(RingCopyBytes <= TxBufferSize, "RingCopyBytes is at most the TX ring size");
	static_assert(RingCopyBytes <= RxBufferSize, "RingCopyBytes is at most the RX ring size");
	static_assert(StageAlignment != 0 && (StageAlignment & (StageAlignment - 1)) == 0, "StageAlignment is a power of two");


public:
	// The buffer sizes in bytes. They are fixed by the template units, so the RAM is the same at both speeds.
	static constexpr size_t TransferSize = static_cast<size_t>(PacketsPerTransfer) * BulkEndpointEngine::FullSpeedPacketSize;
	static constexpr size_t OutTransferSize = static_cast<size_t>(OutPacketsPerTransfer) * BulkEndpointEngine::FullSpeedPacketSize;
	static_assert(RxBufferSize >= OutTransferSize, "The RX ring must hold one whole OUT transfer");


private:
	RingBuffer<uint8, TxBufferSize, Memory::Inside, RingAccess::locked, RingMarks::transactional> txRing;
	RingBuffer<uint8, RxBufferSize> rxRing;
	alignas(StageAlignment) std::array<std::array<uint8, TransferSize>, BulkEndpointEngine::InStageCount> inBuffers{};
	alignas(StageAlignment) std::array<uint8, OutTransferSize> outBuffer{};


public:
	// The transfer buffers, for BulkEndpointEngine::SetStages(). The spans point into this object, so it must not move after that.
	std::array<std::span<uint8>, BulkEndpointEngine::InStageCount> GetInStages() {
		std::array<std::span<uint8>, BulkEndpointEngine::InStageCount> stages{};
		for (uint8 index = 0; index < BulkEndpointEngine::InStageCount; index++) {
			stages[index] = inBuffers[index];
		}

		return stages;
	}


	std::span<uint8> GetOutStage() {
		return outBuffer;
	}


	// Queues bytes for the host. Returns how many were queued: fewer than data.size() when the TX ring fills.
	uint16 Write(std::span<const uint8> data) {
		// One ring call per RingCopyBytes: each call is one section, and the copy inside it is at most RingCopyBytes long.
		size_t written = 0;
		while (written < data.size()) {
			size_t chunk = std::min<size_t>(RingCopyBytes, data.size() - written);
			size_t pushed = txRing.Push(data.subspan(written, chunk));
			written += pushed;
			if (pushed < chunk) {
				break;
			}
		}

		return static_cast<uint16>(written);
	}


	// Copies received bytes into data and returns how many were copied.
	uint16 Read(std::span<uint8> data) {
		// Each chunk is popped in one ring call, so the copy stays within RingCopyBytes. A reset between two chunks clears the ring, and
		// the next chunk then holds only bytes of the new session, which is what the host sent after the reset.
		size_t total = 0;
		while (total < data.size()) {
			size_t chunk = std::min<size_t>(RingCopyBytes, data.size() - total);
			size_t popped = rxRing.Pop(data.subspan(total, chunk));
			total += popped;
			if (popped < chunk) {
				break;
			}
		}

		return static_cast<uint16>(total);
	}


	uint16 GetReadableCount() const {
		return rxRing.Size();
	}


	uint16 GetWritableCount() const {
		return txRing.GetFreeSpace();
	}


	// True when bytes wait in the TX ring behind the marked ones, so the next stage would take them at once. While stages are
	// outstanding only Write() adds bytes, and a commit removes marked bytes only, so the answer cannot turn from true to false
	// except by a reset, which the engine answers by not starting a stage at all.
	bool HasQueuedIn() const {
		return txRing.Size() > txRing.GetUncommittedCount();
	}


	// The engine's hooks. The bytes of the stages still outstanding are marked already, so the next stage starts after them. Marked
	// bytes are not removed, and the peek offset skips them.
	size_t ProduceIn(std::span<uint8> packets) {
		uint16 outstanding = txRing.GetUncommittedCount();
		uint16 available = txRing.Size() - outstanding;
		size_t wanted = packets.size();
		if (wanted > available) {
			wanted = available;
		}

		// One peek per RingCopyBytes, each at its own offset past the marked bytes, so no ring call copies more than RingCopyBytes. The
		// marks are made once, after the copy, so the stage is either marked whole or not at all.
		size_t count = 0;
		while (count < wanted) {
			size_t chunk = std::min<size_t>(RingCopyBytes, wanted - count);
			uint16 peeked = txRing.PeekMultiple(packets.data() + count, static_cast<uint16>(chunk), static_cast<uint16>(outstanding + count));
			count += peeked;
			if (peeked < chunk) {
				break;
			}
		}

		if (count == 0) {
			return 0;
		}

		// Marked, not removed: the bytes leave the ring at CommitIn(). An abandoned transfer therefore loses nothing.
		if (txRing.MarkRead(static_cast<uint16>(count)) != ResultStatus::ok) {
			return 0;
		}

		return count;
	}


	// Commits the oldest count marked bytes. CommitReads() would commit every mark, including those of a stage queued behind
	// this one that is still in flight or waiting. So when more is marked than this stage holds, the marks are made again:
	// all of them come off, this stage's count is committed, and the rest is marked again. The engine calls this from the
	// interrupt only while Pump() holds no claim, and from Pump() while it holds the claim. Either way no ProduceIn() runs at
	// the same time.
	void CommitIn(size_t count) {
		uint16 marked = txRing.GetUncommittedCount();
		if (count == marked) {
			txRing.CommitReads();
			return;
		}

		txRing.RollbackReads();
		txRing.MarkRead(static_cast<uint16>(count));
		txRing.CommitReads();
		txRing.MarkRead(static_cast<uint16>(marked - count));
	}


	void RollbackIn() {
		txRing.RollbackReads();
	}


	// The OUT transfer is armed when its whole buffer fits in the RX ring, so a transfer that is stored in full always has its room.
	bool CanAcceptOut() const {
		return rxRing.GetFreeSpace() >= OutTransferSize;
	}


	// CanAcceptOut() held, so the room for the whole transfer is there. The copy goes in RingCopyBytes ring calls, as in Write().
	void StoreOut(std::span<const uint8> data) {
		for (size_t position = 0; position < data.size(); position += RingCopyBytes) {
			size_t chunk = std::min<size_t>(RingCopyBytes, data.size() - position);
			rxRing.Push(data.subspan(position, chunk));
		}
	}


	void ResetData() {
		txRing.Clear();
		rxRing.Clear();
	}
};
