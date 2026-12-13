#pragma once
#include <Utilities/DataTypes.h>
#include <atomic>
#include <cstddef>


// What an up write does when the buffer has no room for all of it.
enum class RttFullBehaviour : uint32 {
	skip = 0,       // The whole write is dropped, and none of it is stored.
	trim = 1        // The bytes that fit are stored, and the rest of the write is dropped.
};


// One buffer descriptor, in the order the host reads it from the control block: name, buffer, size, writeOffset, readOffset, flags.
// The two offsets are volatile, because the host writes one of them while the target runs.
struct RttBufferDescriptor {
	const char* name;
	char* buffer;
	uint32 size;
	volatile uint32 writeOffset;
	volatile uint32 readOffset;
	uint32 flags;
};


// Channel 0 of an RTT control block: one up buffer (target to host) and one down buffer (host to target). The up direction is written
// by the target and read by the host; the down direction is written by the host and read by the target. A buffer keeps one byte free,
// so writeOffset equal to readOffset means empty.
//
// The control block is in RAM, 4-byte aligned, and holds the id "SEGGER RTT" padded with zeros, then the buffer counts, then the up
// descriptors and the down descriptors. Start builds the descriptors and then writes the id, so a host that finds the id finds a
// complete block. The sizes are template parameters: nothing is allocated.
//
//   RttChannel<1024, 64> rtt;
//   rtt.Start();
//   rtt.Write("hello\n", 6);
//   int value = rtt.Read();         // -1 when the host has sent nothing
template<std::size_t upSize, std::size_t downSize, RttFullBehaviour upBehaviour = RttFullBehaviour::trim>
class RttChannel {
	static_assert(upSize >= 2 && upSize <= 0x7FFFFFFFU, "RttChannel: the up buffer needs 2 to 2^31 - 1 bytes");
	static_assert(downSize >= 2 && downSize <= 0x7FFFFFFFU, "RttChannel: the down buffer needs 2 to 2^31 - 1 bytes");


public:
	// The control block as the host reads it. The id is the last field the target writes.
	struct ControlBlock {
		char id[16];
		int32 maxUpBuffers;
		int32 maxDownBuffers;
		RttBufferDescriptor up[1];
		RttBufferDescriptor down[1];
	};


private:
	static constexpr const char* channelName = "Terminal";
	static constexpr char idText[sizeof(ControlBlock::id)] = "SEGGER RTT";

	alignas(4) ControlBlock block{};
	char upBuffer[upSize]{};
	char downBuffer[downSize]{};


public:
	// Builds the descriptors, then publishes the id. Call it once, at run time, before the host attaches.
	void Start() {
		BuildControlBlock();
		PublishControlBlock();
	}


	// Sets the buffer counts and the descriptors. The id is not written, so a host does not find the block yet. A Write before this
	// call does nothing, and a Read before it returns -1.
	void BuildControlBlock() {
		block.maxUpBuffers = 1;
		block.maxDownBuffers = 1;

		block.up[0].name = channelName;
		block.up[0].buffer = upBuffer;
		block.up[0].size = static_cast<uint32>(upSize);
		block.up[0].writeOffset = 0;
		block.up[0].readOffset = 0;
		block.up[0].flags = static_cast<uint32>(upBehaviour);

		block.down[0].name = channelName;
		block.down[0].buffer = downBuffer;
		block.down[0].size = static_cast<uint32>(downSize);
		block.down[0].writeOffset = 0;
		block.down[0].readOffset = 0;
		block.down[0].flags = 0;
	}


	// Writes the id, after the descriptors are complete. The release fence keeps the descriptor stores before the id stores.
	void PublishControlBlock() {
		std::atomic_thread_fence(std::memory_order_release);

		for (std::size_t index = 0; index < sizeof(block.id); index++) {
			block.id[index] = idText[index];
		}
	}


	// Sends length bytes to the host. The bytes go into the up buffer at writeOffset, and writeOffset advances after a release fence, so
	// the host never reads a byte before it is stored. When the bytes do not fit, the behaviour of upBehaviour applies: skip drops the
	// whole write, trim stores what fits.
	void Write(const char* text, std::size_t length) {
		RttBufferDescriptor& descriptor = block.up[0];
		if (descriptor.size == 0 || text == nullptr) {
			return;
		}

		const uint32 size = descriptor.size;
		const uint32 writeOffset = descriptor.writeOffset;
		const uint32 readOffset = descriptor.readOffset;

		const uint32 used = writeOffset >= readOffset ? writeOffset - readOffset : writeOffset + size - readOffset;
		const std::size_t freeBytes = static_cast<std::size_t>(size - 1 - used);

		std::size_t count = length;
		if (count > freeBytes) {
			if constexpr (upBehaviour == RttFullBehaviour::skip) {
				return;
			} else {
				count = freeBytes;
			}
		}

		if (count == 0) {
			return;
		}

		const std::size_t toEnd = static_cast<std::size_t>(size - writeOffset);
		const std::size_t firstPart = count < toEnd ? count : toEnd;
		CopyIn(&upBuffer[writeOffset], text, firstPart);
		CopyIn(upBuffer, text + firstPart, count - firstPart);

		std::atomic_thread_fence(std::memory_order_release);
		descriptor.writeOffset = static_cast<uint32>((writeOffset + count) % size);
	}


	// Takes the next byte the host sent, or -1 when the down buffer is empty. The target advances readOffset after it has read the byte.
	int Read() {
		RttBufferDescriptor& descriptor = block.down[0];
		if (descriptor.size == 0) {
			return -1;
		}

		const uint32 readOffset = descriptor.readOffset;
		const uint32 writeOffset = descriptor.writeOffset;
		if (readOffset == writeOffset) {
			return -1;
		}

		// The write offset was read before the byte, so the byte is read after the host stored it.
		std::atomic_thread_fence(std::memory_order_acquire);
		const uint8 value = static_cast<uint8>(downBuffer[readOffset]);

		std::atomic_thread_fence(std::memory_order_release);
		descriptor.readOffset = (readOffset + 1) % descriptor.size;
		return static_cast<int>(value);
	}


	// The control block, for a debugger or a host-side reader.
	const ControlBlock& Block() const {
		return block;
	}


	// The up descriptor and buffer, for the host side of a test: the host reads the buffer from readOffset and advances readOffset.
	RttBufferDescriptor& UpDescriptor() {
		return block.up[0];
	}


	char* UpBuffer() {
		return upBuffer;
	}


	// The down descriptor and buffer, for the host side of a test: the host writes the buffer at writeOffset and advances writeOffset.
	RttBufferDescriptor& DownDescriptor() {
		return block.down[0];
	}


	char* DownBuffer() {
		return downBuffer;
	}


private:
	static void CopyIn(char* destination, const char* source, std::size_t count) {
		for (std::size_t index = 0; index < count; index++) {
			destination[index] = source[index];
		}
	}
};
