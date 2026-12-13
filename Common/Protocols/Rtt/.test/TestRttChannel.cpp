#include <VhalCheck.h>
#include <Protocols/Rtt/RttChannel.h>
#include <Utilities/DataTypes.h>
#include <atomic>
#include <cstddef>
#include <string>
#include <string_view>


// The RTT channel of the target against a simulated host. The host reads the up buffer from readOffset up to writeOffset and advances
// readOffset, and it writes the down buffer at writeOffset and advances writeOffset, as a debugger does on a real board. The expected
// bytes are the literal texts of each test, not values read back from the code under test.


// The host reader: takes every byte the target has written since the last read, and advances readOffset to writeOffset.
template<typename Channel>
static std::string HostReadUp(Channel& channel) {
	RttBufferDescriptor& descriptor = channel.UpDescriptor();
	std::atomic_thread_fence(std::memory_order_acquire);
	uint32 readOffset = descriptor.readOffset;
	const uint32 writeOffset = descriptor.writeOffset;

	std::string taken;
	while (readOffset != writeOffset) {
		taken.push_back(channel.UpBuffer()[readOffset]);
		readOffset = (readOffset + 1) % descriptor.size;
	}

	std::atomic_thread_fence(std::memory_order_release);
	descriptor.readOffset = readOffset;
	return taken;
}


// The host writer: stores the bytes at writeOffset, wrapping at the size, and then advances writeOffset after a release fence.
template<typename Channel>
static void HostWriteDown(Channel& channel, std::string_view bytes) {
	RttBufferDescriptor& descriptor = channel.DownDescriptor();
	uint32 writeOffset = descriptor.writeOffset;
	for (char value : bytes) {
		channel.DownBuffer()[writeOffset] = value;
		writeOffset = (writeOffset + 1) % descriptor.size;
	}

	std::atomic_thread_fence(std::memory_order_release);
	descriptor.writeOffset = writeOffset;
}


// The id is written only by PublishControlBlock, after the descriptors. Before it, the id is all zeros and the descriptors are complete: a
// host that finds the block at any point sees either no id or a complete block.
static void IdIsWrittenAfterTheDescriptors() {
	RttChannel<16, 8> channel;

	VHAL_CHECK_EQ(channel.Block().id[0], '\0');
	VHAL_CHECK_EQ(channel.Block().maxUpBuffers, 0);

	channel.BuildControlBlock();
	VHAL_CHECK_EQ(channel.Block().id[0], '\0');
	VHAL_CHECK_EQ(channel.Block().id[9], '\0');
	VHAL_CHECK_EQ(channel.Block().maxUpBuffers, 1);
	VHAL_CHECK_EQ(channel.Block().maxDownBuffers, 1);
	VHAL_CHECK_EQ(channel.Block().up[0].size, 16);
	VHAL_CHECK_EQ(channel.Block().down[0].size, 8);

	channel.PublishControlBlock();
	const std::string_view id(channel.Block().id, sizeof(channel.Block().id));
	VHAL_CHECK_EQ(id.substr(0, 10), "SEGGER RTT");
	for (std::size_t index = 10; index < id.size(); index++) {
		VHAL_CHECK_EQ(id[index], '\0');
	}
}


// Before Start the buffers have no size: a Write does nothing, and a Read returns -1. Nothing is stored at the buffer.
static void WritesAndReadsBeforeStartDoNothing() {
	RttChannel<16, 16> channel;

	channel.Write("abc", 3);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 0);
	VHAL_CHECK_EQ(channel.Read(), -1);
	VHAL_CHECK_EQ(channel.Block().up[0].size, 0);
}


// The descriptors of Start: the names, the buffers, the sizes, the flags of trim (1) and of the down buffer (0), and the counts.
static void StartBuildsTheDescriptors() {
	RttChannel<32, 16> channel;
	channel.Start();

	VHAL_CHECK_EQ(channel.Block().up[0].name, "Terminal");
	VHAL_CHECK(channel.Block().up[0].buffer == channel.UpBuffer());
	VHAL_CHECK_EQ(channel.Block().up[0].size, 32);
	VHAL_CHECK_EQ(channel.Block().up[0].flags, 1);
	VHAL_CHECK_EQ(channel.Block().down[0].name, "Terminal");
	VHAL_CHECK(channel.Block().down[0].buffer == channel.DownBuffer());
	VHAL_CHECK_EQ(channel.Block().down[0].size, 16);
	VHAL_CHECK_EQ(channel.Block().down[0].flags, 0);
	VHAL_CHECK_EQ(channel.Block().maxUpBuffers, 1);
	VHAL_CHECK_EQ(channel.Block().maxDownBuffers, 1);
}


// The up buffer wraps: ten bytes are read by the host, then ten more are written from offset 10 across the end of the 16-byte buffer.
static void UpWritesWrapAroundTheBuffer() {
	RttChannel<16, 8> channel;
	channel.Start();

	channel.Write("0123456789", 10);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 10);
	VHAL_CHECK_EQ(HostReadUp(channel), "0123456789");
	VHAL_CHECK_EQ(channel.UpDescriptor().readOffset, 10);

	channel.Write("abcdefghij", 10);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 4);
	VHAL_CHECK_EQ(HostReadUp(channel), "abcdefghij");
	VHAL_CHECK_EQ(channel.UpDescriptor().readOffset, 4);
}


// A trim write at a full buffer stores what fits. A 8-byte buffer keeps one byte free, so it holds 7 bytes: the first seven of the write
// are stored and the rest are dropped.
static void TrimStoresWhatFitsAtAFullBuffer() {
	RttChannel<8, 8, RttFullBehaviour::trim> channel;
	channel.Start();

	channel.Write("ABCDEFGHIJ", 10);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 7);
	VHAL_CHECK_EQ(HostReadUp(channel), "ABCDEFG");

	channel.Write("xy", 2);
	VHAL_CHECK_EQ(HostReadUp(channel), "xy");
}


// A skip write that does not fit is dropped whole. After five bytes in an 8-byte buffer, two bytes are free, so a three-byte write is
// dropped with no byte stored, and writeOffset stays where it was.
static void SkipDropsTheWholeWriteThatDoesNotFit() {
	RttChannel<8, 8, RttFullBehaviour::skip> channel;
	channel.Start();

	channel.Write("ABCDE", 5);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 5);

	channel.Write("FGH", 3);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 5);
	VHAL_CHECK_EQ(HostReadUp(channel), "ABCDE");

	channel.Write("FGH", 3);
	VHAL_CHECK_EQ(HostReadUp(channel), "FGH");
}


// A buffer full to its usable size takes no more: a skip write of one byte is dropped, and the host reads exactly the seven bytes.
static void FullBufferAcceptsNothingMore() {
	RttChannel<8, 8, RttFullBehaviour::skip> channel;
	channel.Start();

	channel.Write("1234567", 7);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 7);
	channel.Write("8", 1);
	VHAL_CHECK_EQ(channel.UpDescriptor().writeOffset, 7);
	VHAL_CHECK_EQ(HostReadUp(channel), "1234567");
}


// The down buffer is read by the target: an empty buffer gives -1, the bytes come in order, and the byte after the last one is -1 again.
static void DownReadsReturnTheHostBytesInOrder() {
	RttChannel<8, 8> channel;
	channel.Start();

	VHAL_CHECK_EQ(channel.Read(), -1);

	HostWriteDown(channel, "ok");
	VHAL_CHECK_EQ(channel.Read(), 'o');
	VHAL_CHECK_EQ(channel.Read(), 'k');
	VHAL_CHECK_EQ(channel.Read(), -1);
	VHAL_CHECK_EQ(channel.DownDescriptor().readOffset, 2);
}


// The down buffer wraps. The host and the target first move both offsets to 6 in an 8-byte buffer, then the host writes four bytes that
// cross the end: positions 6, 7, 0 and 1. The target reads them in order and its readOffset ends at 2.
static void DownReadsWrapAroundTheBuffer() {
	RttChannel<8, 8> channel;
	channel.Start();

	HostWriteDown(channel, "......");
	for (int index = 0; index < 6; index++) {
		channel.Read();
	}
	VHAL_CHECK_EQ(channel.DownDescriptor().readOffset, 6);

	HostWriteDown(channel, "pqrs");
	VHAL_CHECK_EQ(channel.DownDescriptor().writeOffset, 2);
	VHAL_CHECK_EQ(channel.Read(), 'p');
	VHAL_CHECK_EQ(channel.Read(), 'q');
	VHAL_CHECK_EQ(channel.Read(), 'r');
	VHAL_CHECK_EQ(channel.Read(), 's');
	VHAL_CHECK_EQ(channel.Read(), -1);
	VHAL_CHECK_EQ(channel.DownDescriptor().readOffset, 2);
}


// A host that reads as it goes: the target writes three chunks, and the host takes each one before the next, so the offsets wrap several
// times and every byte comes out once.
static void HostReaderAdvancesReadOffsetAcrossWraps() {
	RttChannel<16, 8> channel;
	channel.Start();

	std::string received;
	const char* chunks[] = { "0123456789", "abcdefghij", "KLMNOPQRST" };
	for (const char* chunk : chunks) {
		channel.Write(chunk, 10);
		received += HostReadUp(channel);
	}

	VHAL_CHECK_EQ(received, "0123456789abcdefghijKLMNOPQRST");
	VHAL_CHECK_EQ(channel.UpDescriptor().readOffset, channel.UpDescriptor().writeOffset);
}


int main() {
	IdIsWrittenAfterTheDescriptors();
	WritesAndReadsBeforeStartDoNothing();
	StartBuildsTheDescriptors();
	UpWritesWrapAroundTheBuffer();
	TrimStoresWhatFitsAtAFullBuffer();
	SkipDropsTheWholeWriteThatDoesNotFit();
	FullBufferAcceptsNothingMore();
	DownReadsReturnTheHostBytesInOrder();
	DownReadsWrapAroundTheBuffer();
	HostReaderAdvancesReadOffsetAcrossWraps();
	return VhalCheck::Finish("TestRttChannel");
}
