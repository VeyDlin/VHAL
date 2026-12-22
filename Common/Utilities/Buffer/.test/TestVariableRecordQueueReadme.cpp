#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/VariableRecordQueue.h>
#include <cstddef>
#include <span>


// The VariableRecordQueue examples of the Buffer wiki page, run as the page writes them. The values that the examples state in their
// comments are checked.


namespace {


struct Sender {
	uint8 address[4];
	uint16 port;
};


void QuickStart() {
	VariableRecordQueue<Sender, 256> queue; // 256 bytes of records

	const Sender sender{{192, 168, 1, 7}, 5353};
	const uint8 command[] = {0x01, 0x02, 0x03};
	VHAL_CHECK_EQ(queue.Push(sender, std::span<const uint8>(command)), ResultStatus::ok);

	Sender from{};
	std::span<const uint8> data;
	if (queue.Front(from, data) == ResultStatus::ok) {
		VHAL_CHECK_EQ(from.port, static_cast<uint16>(5353));
		VHAL_CHECK_EQ(data.size(), static_cast<std::size_t>(3));
	}

	queue.Pop();
	VHAL_CHECK(queue.Empty());
}


void ExternalMemory() {
	// A budget of 40 bytes holds one record of 32 bytes of data, after the 8-byte record header of a 6-byte header.
	uint8 memory[40];
	VariableRecordQueue<Sender, 40, Memory::External> queue{std::span<uint8>(memory)};
	VHAL_CHECK(queue.Ready());

	const Sender sender{{10, 0, 0, 2}, 7};
	const uint8 data[32] = {};
	VHAL_CHECK_EQ(queue.Push(sender, std::span<const uint8>(data)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.recordOverhead, static_cast<std::size_t>(8));
	VHAL_CHECK_EQ(queue.Push(sender, std::span<const uint8>()), ResultStatus::busy);
}


}


int main() {
	QuickStart();
	ExternalMemory();

	return VhalCheck::Finish("TestVariableRecordQueueReadme");
}
