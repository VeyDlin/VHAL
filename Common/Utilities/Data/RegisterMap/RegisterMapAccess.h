#pragma once
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapShape.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The entry access layer of a bound map: the checks, the reads and the writes of one entry's bytes, and the critical sections of its
// Atomic() entries. The binding and the Modbus view both use it; a client, which holds no sources, does not include it.


// The access of an entry for a read and for a write.
template<typename Entry>
constexpr bool RegisterMapCanRead(const Entry& entry) {
	return entry.access != RegisterAccess::Write;
}


template<typename Entry>
constexpr bool RegisterMapCanWrite(const Entry& entry) {
	return entry.access != RegisterAccess::Read;
}


// True when the element is inside the entry's range, or the entry has no range.
template<typename Entry, typename Element>
constexpr bool RegisterMapInRange(const Entry& entry, Element element) {
	if constexpr (Entry::RangeStep::hasRange) {
		return element >= entry.range.min && element <= entry.range.max;
	} else {
		return true;
	}
}


// True when every element of the value is inside the entry's range.
template<typename Entry, typename Value>
constexpr bool RegisterMapValueInRange(const Entry& entry, const Value& value) {
	if constexpr (RegisterMapShape<Value>::isArray) {
		for (std::size_t index = 0; index < RegisterMapShape<Value>::count; index++) {
			if (!RegisterMapInRange(entry, value[index])) {
				return false;
			}
		}
		return true;
	} else {
		return RegisterMapInRange(entry, value);
	}
}


// A critical section held for one scope. Open takes it once and Close leaves it when it was taken; the destructor closes it.
struct RegisterMapSection {
	bool open = false;


	void Open() {
		if (!open) {
			System::CriticalSection(true);
			open = true;
		}
	}


	void Close() {
		if (open) {
			System::CriticalSection(false);
			open = false;
		}
	}


	~RegisterMapSection() {
		Close();
	}
};


// Calls action in the critical section of an Atomic() entry, and with none for any other entry. The section is only built for an Atomic()
// entry, so a non-Atomic entry compiles to the call alone.
template<typename Entry, typename Action>
auto RegisterMapAtomically(const Entry&, Action action) {
	if constexpr (Entry::AtomicStep::isAtomic) {
		RegisterMapSection section;
		section.Open();
		return action();
	} else {
		return action();
	}
}


// The value of a source, with the status of its read. A source whose read can fail gives the status of its getter, and value is set only
// when the read is ok. Any other source gives ok and its value.
template<typename Value, typename Source>
ResultStatus RegisterMapSourceRead(const Source& source, Value& value) {
	if constexpr (RegisterMapReadCanFail<Source>()) {
		Result<Value> read = source.Get();
		if (read.IsErr()) {
			return read.Error();
		}
		value = read.Value();
	} else {
		value = source.Get();
	}
	return ResultStatus::ok;
}


// The value of an entry's source. An Atomic() entry copies its value in a critical section, so the copy is never torn by an interrupt. A
// fallible source has no such entry (the description rejects it), so this read is never fallible.
template<typename Entry>
typename Entry::Value RegisterMapReadValue(const Entry& entry) {
	static_assert(!RegisterMapReadCanFail<typename Entry::Source>(), "RegisterMap: a fallible value is read with TryGet, which reports a failed read");
	return RegisterMapAtomically(entry, [&entry] {
		return entry.source.Get();
	});
}


// Reads the bytes of an entry from byteOffset into out. The entry is read once, in its critical section when it is Atomic(). A failed read
// of a fallible source gives its status, and out is not written past it.
template<ByteOrder order, typename Entry>
ResultStatus RegisterMapReadEntry(const Entry& entry, std::size_t byteOffset, std::span<uint8> out) {
	using Value = typename Entry::Value;
	if (!RegisterMapCanRead(entry)) {
		return ResultStatus::accessError;
	}
	if (byteOffset > sizeof(Value) || out.size() > sizeof(Value) - byteOffset) {
		return ResultStatus::badAddress;
	}
	Value value{};
	ResultStatus read = RegisterMapAtomically(entry, [&entry, &value] {
		return RegisterMapSourceRead(entry.source, value);
	});
	if (read != ResultStatus::ok) {
		return read;
	}
	std::array<uint8, sizeof(Value)> bytes = ToBytes<order>(value);
	for (std::size_t index = 0; index < out.size(); index++) {
		out[index] = bytes[byteOffset + index];
	}
	return ResultStatus::ok;
}


// Merges bytes into the destination of size bytes, at offset: the bytes of a part of an array over its current bytes. The bounds are
// checked here, in the one place the merge writes.
inline ResultStatus RegisterMapMergeBytes(uint8* destination, std::size_t size, std::size_t offset, std::span<const uint8> bytes) {
	if (offset > size || bytes.size() > size - offset) {
		return ResultStatus::badAddress;
	}
	for (std::size_t index = 0; index < bytes.size(); index++) {
		destination[offset + index] = bytes[index];
	}
	return ResultStatus::ok;
}


// The checks of a write of bytes to an entry, in the order of the rules: access, cover, range, the check function. merged receives
// the value the write stores. A scalar takes a write of all its bytes only; an array takes a write of part of it, merged with its
// current value.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapCheckWrite(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<const uint8> bytes, typename Entry::Value& merged) {
	using Value = typename Entry::Value;
	if (!RegisterMapCanWrite(entry) || !Source::kWritable) {
		return ResultStatus::accessError;
	}
	if (byteOffset > sizeof(Value) || bytes.size() > sizeof(Value) - byteOffset) {
		return ResultStatus::badAddress;
	}
	if (bytes.empty()) {
		return ResultStatus::badAddress;
	}
	if constexpr (RegisterMapShape<Value>::isArray) {
		if (byteOffset == 0 && bytes.size() == sizeof(Value)) {
			merged = FromBytes<order, Value>(bytes);
		} else {
			Value live{};
			ResultStatus read = RegisterMapSourceRead(source, live);
			if (read != ResultStatus::ok) {
				return read;
			}
			std::array<uint8, sizeof(Value)> current = ToBytes<order>(live);
			ResultStatus merge = RegisterMapMergeBytes(current.data(), current.size(), byteOffset, bytes);
			if (merge != ResultStatus::ok) {
				return merge;
			}
			merged = FromBytes<order, Value>(current);
		}
	} else {
		if (byteOffset != 0 || bytes.size() != sizeof(Value)) {
			return ResultStatus::badAddress;
		}
		merged = FromBytes<order, Value>(bytes);
	}
	if (!RegisterMapValueInRange(entry, merged)) {
		return ResultStatus::invalidData;
	}
	if (!source.Accepts(merged)) {
		return ResultStatus::invalidData;
	}
	return ResultStatus::ok;
}


// The check of a write, for a batch's check pass: nothing is stored.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapCheckOnly(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<const uint8> bytes) {
	typename Entry::Value merged{};
	return RegisterMapCheckWrite<order>(entry, source, byteOffset, bytes, merged);
}


// The status of a write pass: a set function that does not return ok fails the pass, and the neutral API reports error.
constexpr ResultStatus RegisterMapWritePassStatus(ResultStatus status) {
	return status == ResultStatus::ok ? ResultStatus::ok : ResultStatus::error;
}


// True when a write of byteCount bytes at byteOffset does not cover the whole value. Such a write of an array is merged with the
// value's current bytes, which the source is read for, once.
template<typename Value>
constexpr bool RegisterMapIsPart(std::size_t byteOffset, std::size_t byteCount) {
	return byteOffset != 0 || byteCount != sizeof(Value);
}


// The write pass of a whole value: stores the value of its bytes. No check runs here and the source is not read.
template<ByteOrder order, typename Value, typename Source>
ResultStatus RegisterMapStoreWhole(const Source& source, std::span<const uint8> bytes) {
	return RegisterMapWritePassStatus(source.Set(FromBytes<order, Value>(bytes)));
}


// The write pass of a part of an array: reads the live value, merges the bytes into it and stores the result. The bounds were checked in
// the check pass. The elements the request does not cover keep their live value, which this pass does not check: the check pass checked
// only the snapshot merge. A failed live read of a fallible source fails the pass, as a failing set does.
template<ByteOrder order, typename Entry>
ResultStatus RegisterMapStorePart(const Entry& entry, std::size_t byteOffset, std::span<const uint8> bytes) {
	using Value = typename Entry::Value;
	Value live{};
	ResultStatus read = RegisterMapSourceRead(entry.source, live);
	if (read != ResultStatus::ok) {
		return RegisterMapWritePassStatus(read);
	}
	std::array<uint8, sizeof(Value)> current = ToBytes<order>(live);
	RegisterMapMergeBytes(current.data(), current.size(), byteOffset, bytes);
	return RegisterMapWritePassStatus(entry.source.Set(FromBytes<order, Value>(current)));
}


// The write pass of an entry, after its check pass. A scalar and a whole array store the value of their bytes. A part of an array reads
// the live value and stores the merge; a Variable part runs that read, merge and store in one short critical section, and a computed part
// takes none. An Atomic() entry is already in the section its write passes hold (ModbusView's WritePasses), so its part takes none here either.
template<ByteOrder order, typename Entry>
ResultStatus RegisterMapStoreEntry(const Entry& entry, std::size_t byteOffset, std::span<const uint8> bytes) {
	using Value = typename Entry::Value;
	if constexpr (!RegisterMapShape<Value>::isArray) {
		return RegisterMapStoreWhole<order, Value>(entry.source, bytes);
	} else {
		if (!RegisterMapIsPart<Value>(byteOffset, bytes.size())) {
			return RegisterMapStoreWhole<order, Value>(entry.source, bytes);
		}
		if constexpr (!Entry::AtomicStep::isAtomic && !Entry::Source::kWritesThroughFunction) {
			RegisterMapSection section;
			section.Open();
			return RegisterMapStorePart<order>(entry, byteOffset, bytes);
		} else {
			return RegisterMapStorePart<order>(entry, byteOffset, bytes);
		}
	}
}


// The two passes of a write, once its Atomic() section (if any) is held: the check pass merges the bytes with the snapshot of the value and
// runs the checks, then the write pass stores.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapApplyUnlocked(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<const uint8> bytes) {
	typename Entry::Value merged{};
	ResultStatus status = RegisterMapCheckWrite<order>(entry, source, byteOffset, bytes, merged);
	if (status != ResultStatus::ok) {
		return status;
	}
	return RegisterMapStoreEntry<order>(entry, byteOffset, bytes);
}


// The write of bytes to an entry. An Atomic() entry holds one critical section across both passes.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapApplyWrite(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<const uint8> bytes) {
	if constexpr (Entry::AtomicStep::isAtomic) {
		RegisterMapSection section;
		section.Open();
		return RegisterMapApplyUnlocked<order>(entry, source, byteOffset, bytes);
	} else {
		return RegisterMapApplyUnlocked<order>(entry, source, byteOffset, bytes);
	}
}


// The typed write of a value: the writable source, range, the check function, then the set function. The entry's access is not
// checked here: the protocol placements apply it.
template<typename Entry, typename Source, typename Value>
ResultStatus RegisterMapSetValue(const Entry& entry, const Source& source, Value value) {
	if (!Source::kWritable) {
		return ResultStatus::accessError;
	}
	if (!RegisterMapValueInRange(entry, value)) {
		return ResultStatus::invalidData;
	}
	if (!source.Accepts(value)) {
		return ResultStatus::invalidData;
	}
	return source.Set(value);
}
