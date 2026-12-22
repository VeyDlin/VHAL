#pragma once
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>


// A queue of whole records in one budget of Bytes bytes. A record is a Header, the 16-bit length of its data, and the data, one after
// the other in the storage: the header and the length are copied with memcpy, so a record may start at any address. Header must be
// trivially copyable. A record takes recordOverhead bytes before its data, and its data is at most 65535 bytes.
//
// Push adds a record at the back and refuses it when it does not fit in the bytes that are left: busy, and the queue keeps the records it
// holds. messageTooLong is the data of more than 65535 bytes, and notReady is a storage that has no memory. Front reads the oldest record in
// place: its header is copied out, and its data is a span of the storage. That span stays valid until Pop or Clear, and Push does not move it: a Push after Clear writes at the start of the storage and may overwrite the bytes of the span. Pop
// removes the oldest record and moves the records behind it down, so the records always start at the beginning of the storage.
//
// The queue is not thread-safe. The caller serializes every access: no two calls may run at the same time, and a call from an interrupt
// needs the caller to hold a critical section across it. A queue that is not ready refuses its writes and holds no records.
//
// The storage is chosen by Policy, as for PacketQueue: Memory::Inside (the default) keeps the bytes in the object, and Memory::External
// takes a span of Bytes bytes from the caller, which must outlive the queue. A span that is shorter than Bytes leaves the queue not ready.
template <typename Header, std::size_t Bytes, typename Policy = Memory::Inside>
class VariableRecordQueue {
	static_assert(std::is_trivially_copyable_v<Header>, "VariableRecordQueue copies its headers with memcpy: the header must be trivially copyable");
	static_assert(Bytes > 0, "VariableRecordQueue with a budget of 0 bytes is forbidden");


public:
	// The bytes of a record before its data: the header, and the 16-bit length of the data.
	static constexpr std::size_t recordOverhead = sizeof(Header) + sizeof(uint16);


private:
	using ByteStorage = typename Policy::template Storage<uint8, Bytes>;

	static constexpr std::size_t maximumDataSize = 65535U;

	ByteStorage bytes;
	std::size_t used = 0U;


public:
	// The storage is value-initialized here, as PacketQueue's is, so a static queue is constant-initialized and needs no start-up code.
	constexpr VariableRecordQueue()
		: bytes() {
	}


	// The memory of the budget, for Memory::External: a span of at least Bytes bytes.
	template <typename MemoryArgument>
	requires std::constructible_from<ByteStorage, MemoryArgument>
	explicit VariableRecordQueue(MemoryArgument&& memory)
		: bytes(std::forward<MemoryArgument>(memory)) {
	}


	// Whether the storage has its memory. A queue that is not ready refuses Push and holds no records.
	bool Ready() const {
		return bytes.Ready();
	}


	// Producer: adds a record at the back. messageTooLong when the data is longer than 65535 bytes, notReady when the storage has no memory,
	// and busy when the record does not fit in the bytes that are left.
	ResultStatus Push(const Header& header, std::span<const uint8> data) {
		if (data.size() > maximumDataSize) {
			return ResultStatus::messageTooLong;
		}

		if (!Ready()) {
			return ResultStatus::notReady;
		}

		std::size_t recordSize = recordOverhead + data.size();
		if (recordSize > Bytes - used) {
			return ResultStatus::busy;
		}

		uint8* record = bytes.Data() + used;
		uint16 length = static_cast<uint16>(data.size());
		std::memcpy(record, &header, sizeof(Header));
		std::memcpy(record + sizeof(Header), &length, sizeof(uint16));
		CopyBytes(record + recordOverhead, data.data(), data.size());
		used = used + recordSize;

		return ResultStatus::ok;
	}


	// The oldest record: its header is copied into header, and data is its data in place. The span is valid until Pop or Clear. empty when the queue
	// holds no record.
	ResultStatus Front(Header& header, std::span<const uint8>& data) const {
		if (used == 0U) {
			return ResultStatus::empty;
		}

		const uint8* record = bytes.Data();
		std::memcpy(&header, record, sizeof(Header));
		data = std::span<const uint8>(record + recordOverhead, LengthOf(record));
		return ResultStatus::ok;
	}


	// Removes the oldest record and moves the records behind it down to the start of the storage. It does nothing when the queue is empty.
	void Pop() {
		if (used == 0U) {
			return;
		}

		uint8* first = bytes.Data();
		std::size_t recordSize = recordOverhead + LengthOf(first);
		std::copy(first + recordSize, first + used, first);
		used = used - recordSize;
	}


	bool Empty() const {
		return used == 0U;
	}


	// Removes every record. The bytes stay in the storage and are not zeroed: nothing reads a byte the queue does not hold.
	void Clear() {
		used = 0U;
	}


private:
	// The length of the data of the record at record, read with memcpy.
	static std::size_t LengthOf(const uint8* record) {
		uint16 length = 0U;
		std::memcpy(&length, record + sizeof(Header), sizeof(uint16));
		return length;
	}
};


