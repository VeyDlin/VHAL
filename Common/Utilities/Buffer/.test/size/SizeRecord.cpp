#include <Utilities/Buffer/VariableRecordQueue.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>

// One size program of a variable record queue of 64 bytes, with a header of six bytes: the size of the header of a UDP receive queue. The
// program pushes the buffer as records of 4 bytes of data, reads each record in place with Front() and removes it with Pop(), so the image
// holds the code of Push, Front and Pop and the storage. The storage is the object itself, Memory::Inside.


struct SizeHeader {
	uint8 address[4];
	uint16 port;
};


static VariableRecordQueue<SizeHeader, 64> queue;


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	SizeHeader header{};
	for (std::size_t index = 0; index + 4 <= length; index += 4) {
		header.port = static_cast<uint16>(index);
		queue.Push(header, std::span<const uint8>(data + index, 4));
	}

	std::span<const uint8> record;
	while (queue.Front(header, record) == ResultStatus::ok) {
		sum += header.port + record[0];
		queue.Pop();
	}

	return sum;
}
