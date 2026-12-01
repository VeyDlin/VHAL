#pragma once
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapList.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/Data/RegisterMap/RegisterMapShape.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>
#include <utility>


// A bound map: a description with the sources of its values. The device form declares the sources inline, and is the short alias
// RegisterMap<Make>:
//
//   using Motor = RegisterMap<+[] {
//       return RegisterMapBuilder()
//           .Entry<Value::setpoint>(Variable(&setpoint, &CheckSetpoint)).Modbus(RegisterTable::Holding, 0x0010)
//           .Entry<Value::temperature>(Computed(&ReadTemperature)).Modbus(RegisterTable::Input, 0x0011);
//   }>;
//
// The shared form binds the sources of a description that a PC compiles:
//
//   using Motor = RegisterMapBinding<MotorDescription, +[] {
//       return BindingBuilder()
//           .Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
//           .Source<Value::temperature>(Computed(&ReadTemperature));
//   }>;
//
// Both are the one class template RegisterMapBinding. The binding merges each description entry with the source of its id, once, when
// the map is instantiated; the checks run in the merge. The operations then visit the merged entries, each visit once. A write is all or
// nothing per record, and a batch is checked in full before any write.


// One record of a batch: the id, the byte offset in the value, and the bytes to store there.
struct ByteRecord {
	uint16 id;
	std::size_t byteOffset;
	std::span<const uint8> bytes;
};


// The index type of a lookup over count entries: 8 bits up to 255 entries, 16 bits above.
template<std::size_t Count>
using RegisterMapIndexOf = std::conditional_t<(Count <= 255), uint8, uint16>;


// The declaration indexes of a chain's entries in ascending order of their ids. The lookup keeps the ids and these indexes in two arrays,
// so an entry takes two bytes of id and one byte of index, with no padding between them.
template<typename IndexType, typename Chain>
constexpr std::array<IndexType, Chain::count> RegisterMapBuildOrder() {
	constexpr std::array<uint16, Chain::count> ids = Chain::Ids();
	return RegisterMapSortedOrder<IndexType, Chain::count>([ids](IndexType index) {
		return ids[index];
	});
}


// The ids of a chain in ascending order, the ids that RegisterMapBuildOrder sorts.
template<typename IndexType, typename Chain>
constexpr std::array<uint16, Chain::count> RegisterMapBuildSortedIds() {
	constexpr std::array<uint16, Chain::count> ids = Chain::Ids();
	constexpr std::array<IndexType, Chain::count> order = RegisterMapBuildOrder<IndexType, Chain>();
	std::array<uint16, Chain::count> sorted{};
	for (std::size_t index = 0; index < Chain::count; index++) {
		sorted[index] = ids[order[index]];
	}
	return sorted;
}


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


// The value of an entry's source. An Atomic() entry copies its value in a critical section, so the copy is never torn by an interrupt.
template<typename Entry>
typename Entry::Value RegisterMapReadValue(const Entry& entry) {
	return RegisterMapAtomically(entry, [&entry] {
		return entry.source.Get();
	});
}


// Reads the bytes of an entry from byteOffset into out. The entry is read once.
template<ByteOrder order, typename Entry>
ResultStatus RegisterMapReadEntry(const Entry& entry, std::size_t byteOffset, std::span<uint8> out) {
	using Value = typename Entry::Value;
	if (!RegisterMapCanRead(entry)) {
		return ResultStatus::accessError;
	}
	if (byteOffset > sizeof(Value) || out.size() > sizeof(Value) - byteOffset) {
		return ResultStatus::badAddress;
	}
	std::array<uint8, sizeof(Value)> bytes = ToBytes<order>(RegisterMapReadValue(entry));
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
			std::array<uint8, sizeof(Value)> current = ToBytes<order>(source.Get());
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
// only the snapshot merge.
template<ByteOrder order, typename Entry>
ResultStatus RegisterMapStorePart(const Entry& entry, std::size_t byteOffset, std::span<const uint8> bytes) {
	using Value = typename Entry::Value;
	std::array<uint8, sizeof(Value)> current = ToBytes<order>(entry.source.Get());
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


// The record of a source by its index, or RegisterMapNoEntry when the index is past the records. The record is named only when the
// index is in range, so an unbound value does not name a record that is not there.
template<bool Found, std::size_t Index, typename Records>
struct RegisterMapRecordIf {
	using type = RegisterMapNoEntry;
};


template<std::size_t Index, typename Records>
struct RegisterMapRecordIf<true, Index, Records> {
	using type = typename RegisterMapNth<Index, Records>::type;
};


// The types of the merged entry of description entry I: its own id, value type and steps, and the source of its id.
template<std::size_t I, typename Shape, typename Sources>
struct RegisterMapMergedAt {
	using Desc = typename RegisterMapNth<I, typename Shape::ListType>::type;
	static constexpr std::size_t sourceIndex = Sources::IndexOfId(static_cast<uint16>(Desc::id));
	using Record = typename RegisterMapRecordIf<(sourceIndex < Sources::count), sourceIndex, typename Sources::ListType>::type;
	using RecordAtomic = typename Record::AtomicStep;
	static constexpr bool recordAtomic = RecordAtomic::isAtomic;
	using AtomicStep = std::conditional_t<recordAtomic, RecordAtomic, typename Desc::AtomicStep>;
	using Merged = RegisterMapEntry<Desc::id, typename Desc::Value, typename Record::Source, typename Desc::RangeStep, typename Desc::ModbusStep, AtomicStep>;
};


// The merged entry of description entry I. The checks of the binding run here: each value has a source, the source's value type is the
// value's, a writable value has a set function, and an input or discrete placement has no set function.
template<std::size_t I, typename Shape, typename Sources, bool Shared>
constexpr typename RegisterMapMergedAt<I, Shape, Sources>::Merged RegisterMapMergeAt(const Sources& sources) {
	using Info = RegisterMapMergedAt<I, Shape, Sources>;
	using Desc = typename Info::Desc;
	using Merged = typename Info::Merged;
	Require<"RegisterMap: a value has no source">(Info::sourceIndex < Sources::count);
	const Desc& desc = RegisterMapNth<I, typename Shape::ListType>::Of(Shape::built.list);
	Merged merged{};
	merged.access = desc.access;
	merged.range = desc.range;
	merged.modbus = desc.modbus;
	if constexpr (Info::recordAtomic) {
		merged.atomic = RegisterMapNth<Info::sourceIndex, typename Sources::ListType>::Of(sources.list).atomic;
	} else {
		merged.atomic = desc.atomic;
	}
	if constexpr (Info::sourceIndex < Sources::count) {
		using Record = typename Info::Record;
		const Record& record = RegisterMapNth<Info::sourceIndex, typename Sources::ListType>::Of(sources.list);
		merged.source = record.source;
		Require<"RegisterMap: a source's value type differs from the entry's type">(std::is_same_v<typename Record::Value, typename Desc::Value>);
		Require<"RegisterMap: a writable value needs a source with a set function">(desc.access == RegisterAccess::Read || Record::Source::kWritable);
		Require<"RegisterMap: input registers and discrete inputs cannot take a set function">(
			!(desc.modbus.hasModbus && (desc.modbus.table == RegisterTable::Input || desc.modbus.table == RegisterTable::Discrete) && Record::Source::kWritesThroughFunction));
		// A shared binding's source takes no placement, range or read-only step: those are the description's. A device entry is
		// its own description, so its steps stand.
		if constexpr (Shared) {
			Require<"RegisterMap: a source takes no placement; put the Modbus step on the description">(!Record::ModbusStep::hasModbus);
			Require<"RegisterMap: a source takes no range; put the Range step on the description">(!Record::RangeStep::hasRange);
			Require<"RegisterMap: a source takes no read-only step; the description gives the access">(
				record.access == (Record::Source::kWritable ? RegisterAccess::ReadWrite : RegisterAccess::Read));
		}
	}
	return merged;
}


// The merged chain of the description Shape and the sources of a binding. Every source must be for a value of the description.
template<typename Shape, typename Sources, bool Shared, std::size_t... I>
constexpr RegisterMapChain<typename RegisterMapMergedAt<I, Shape, Sources>::Merged...> RegisterMapMergeIndices(const Sources& sources, std::index_sequence<I...>) {
	Require<"RegisterMap: a source is bound to an id the description does not have">(sources.IdsIn(Shape::built));
	return RegisterMapChain<typename RegisterMapMergedAt<I, Shape, Sources>::Merged...>{
		RegisterMapListOf(RegisterMapMergeAt<I, Shape, Sources, Shared>(sources)...)
	};
}


// True when a value of the description is Atomic() after its source's flag. A map with none compiles its batch and its views to the plain
// passes alone.
template<typename Shape, typename Sources, std::size_t... I>
constexpr bool RegisterMapAnyAtomicIn(std::index_sequence<I...>) {
	return (false || ... || RegisterMapMergedAt<I, Shape, Sources>::AtomicStep::isAtomic);
}


template<typename Shape, typename Sources>
constexpr bool RegisterMapAnyAtomic() {
	return RegisterMapAnyAtomicIn<Shape, Sources>(std::make_index_sequence<Shape::count>{});
}


template<typename Shape, bool Shared, typename Sources>
constexpr auto RegisterMapMerge(const Sources& sources) {
	return RegisterMapMergeIndices<Shape, Sources, Shared>(sources, std::make_index_sequence<Shape::count>{});
}


// A bound map: the values of Shape, each with the source that Bind gives. Shape is a description; Bind returns the sources as a chain
// of entries, one per value, built with BindingBuilder (shared form) or with the device entries (RegisterMap).
template<typename Shape, auto (*Bind)()>
struct RegisterMapBinding {
	using Description = Shape;
	using Sources = decltype(Bind());
	// A device form's sources are its description's own entries, so its steps stand. A shared binding's sources are checked for steps.
	static constexpr bool sharedSources = !std::is_same_v<Shape, RegisterMapDescription<Bind>>;
	using Merged = decltype(RegisterMapMerge<Shape, sharedSources>(Bind()));
	using IndexType = RegisterMapIndexOf<Shape::count>;

	static constexpr Merged bound = RegisterMapMerge<Shape, sharedSources>(Bind());
	static constexpr bool isDescribed = true;
	static constexpr bool isBound = true;
	static constexpr std::size_t count = bound.Size();
	static constexpr bool hasAtomic = RegisterMapAnyAtomic<Shape, Sources>();

	template<auto Id>
	using TypeOf = typename Shape::template TypeOf<Id>;


	// The value with the id: its source's current value. The access mode does not restrict a read: access modes govern the protocol
	// placements (the Modbus master's reads and writes), not the firmware's own. Firmware must read a value a master wrote, such as a
	// write-only key.
	template<auto Id>
	static TypeOf<Id> Get() {
		return RegisterMapReadValue(bound.template Find<Id>());
	}


	// Stores a value, in the order of the rules: the writable source, range, check, then the set function. A value with no writable source
	// is refused with accessError. The access mode of the entry does not restrict Set: the protocol placements apply it to the master's
	// reads and writes, and firmware writes and reads a value with Set and Get, which are not restricted.
	template<auto Id>
	static ResultStatus Set(TypeOf<Id> value) {
		const auto& entry = bound.template Find<Id>();
		return RegisterMapAtomically(entry, [&entry, &value] {
			return RegisterMapSetValue(entry, entry.source, value);
		});
	}


	// Reads the bytes of the value with the id, from byteOffset.
	template<ByteOrder order>
	static ResultStatus ReadBytes(uint16 id, std::size_t byteOffset, std::span<uint8> out) {
		return VisitSorted(id, [&byteOffset, &out](auto& entry) {
			return RegisterMapReadEntry<order>(entry, byteOffset, out);
		});
	}


	// Writes bytes to the value with the id, at byteOffset. A write is all or nothing for the value.
	template<ByteOrder order>
	static ResultStatus WriteBytes(uint16 id, std::size_t byteOffset, std::span<const uint8> bytes) {
		return VisitSorted(id, [&byteOffset, &bytes](auto& entry) {
			return RegisterMapApplyWrite<order>(entry, entry.source, byteOffset, bytes);
		});
	}


	// Writes a batch. Two records for one id are refused before any check. The passes are those of a request (see ModbusView::WritePasses):
	// the checks of the plain records, then the checks of the Atomic() records in one section, then the stores of the Atomic() records in
	// that section, then the stores of the plain records. A map with no Atomic() value has the two plain passes alone. A failing check
	// writes nothing; a set function that fails in the last pass stops it, and the records before it stay written.
	template<ByteOrder order>
	static ResultStatus WriteBatch(std::span<const ByteRecord> records) {
		for (std::size_t first = 0; first < records.size(); first++) {
			for (std::size_t second = first + 1; second < records.size(); second++) {
				if (records[first].id == records[second].id) {
					return ResultStatus::invalidParameter;
				}
			}
		}
		if constexpr (!hasAtomic) {
			ResultStatus status = BatchPass<order, false, false>(records, nullptr);
			if (status != ResultStatus::ok) {
				return status;
			}
			return BatchPass<order, false, true>(records, nullptr);
		} else {
			RegisterMapSection section;
			ResultStatus status = BatchPass<order, false, false>(records, nullptr);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = BatchPass<order, true, false>(records, &section);
			if (status != ResultStatus::ok) {
				section.Close();
				return status;
			}

			status = BatchPass<order, true, true>(records, &section);
			section.Close();
			if (status != ResultStatus::ok) {
				return status;
			}

			return BatchPass<order, false, true>(records, nullptr);
		}
	}


	// Calls action with the value of the id, found by the sorted lookup of IndexOf. An id the map does not have is a bad address.
	template<typename Action>
	static ResultStatus VisitSorted(uint16 id, Action action) {
		return bound.VisitIndex(IndexOf(id), action);
	}


	// The declaration index of the value with the id, or the count when the map has no such value.
	static std::size_t IndexOf(uint16 id) {
		constexpr std::array<uint16, Merged::count> ids = RegisterMapBuildSortedIds<IndexType, Merged>();
		constexpr std::array<IndexType, Merged::count> order = RegisterMapBuildOrder<IndexType, Merged>();
		std::size_t low = 0;
		std::size_t high = Merged::count;
		while (low < high) {
			std::size_t middle = low + (high - low) / 2;
			if (ids[middle] == id) {
				return static_cast<std::size_t>(order[middle]);
			}
			if (ids[middle] < id) {
				low = middle + 1;
			} else {
				high = middle;
			}
		}
		return Merged::count;
	}


	// What the map knows of the value at the declaration index given.
	static ValueInfo InfoAt(std::size_t index) {
		return bound.InfoAt(index);
	}


private:
	// One pass over the records: the records whose entry is Atomic() when atomic is true, the others when it is false. apply selects the
	// check (false) or the store (true). The first Atomic() record of an atomic pass opens section, which the caller holds open and closes.
	// A record is a whole value: a part of an array is refused in the check pass with badAddress, so a batch never reads a source for a
	// merge. The store writes the bytes' value, which the check pass has checked, and runs no check again.
	template<ByteOrder order, bool atomic, bool apply>
	static ResultStatus BatchPass(std::span<const ByteRecord> records, RegisterMapSection* section) {
		for (std::size_t index = 0; index < records.size(); index++) {
			const ByteRecord& record = records[index];
			ResultStatus status = VisitSorted(record.id, [&record, &section](auto& entry) {
				using Entry = std::remove_cvref_t<decltype(entry)>;
				using Value = typename Entry::Value;
				if constexpr (Entry::AtomicStep::isAtomic != atomic) {
					return ResultStatus::ok;
				} else if constexpr (apply) {
					return RegisterMapStoreWhole<order, Value>(entry.source, record.bytes);
				} else {
					if constexpr (atomic) {
						section->Open();
					}
					if (RegisterMapIsPart<Value>(record.byteOffset, record.bytes.size())) {
						return ResultStatus::badAddress;
					}
					return RegisterMapCheckOnly<order>(entry, entry.source, record.byteOffset, record.bytes);
				}
			});
			if (status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}
};


// The bound form of a map: the description's interface, with the sources. The concepts take the bound form too, so the two forms are
// one template.
template<typename Map>
concept BoundRegisterMap = DescribedRegisterMap<Map> && Map::isBound && requires(uint16 id, std::size_t offset, std::span<uint8> out, std::span<const uint8> bytes, std::span<const ByteRecord> records) {
	{ Map::template ReadBytes<ByteOrder::big>(id, offset, out) } -> std::same_as<ResultStatus>;
	{ Map::template WriteBytes<ByteOrder::big>(id, offset, bytes) } -> std::same_as<ResultStatus>;
	{ Map::template WriteBatch<ByteOrder::big>(records) } -> std::same_as<ResultStatus>;
	{ Map::IndexOf(id) } -> std::convertible_to<std::size_t>;
};


// The device form: the sources are declared inline, and the description is the same entries with the sources kept out of its shared part.
template<auto (*Make)()>
using RegisterMap = RegisterMapBinding<RegisterMapDescription<Make>, Make>;


// The start of the shared form's sources. Each source is added with Source<Id>(source), and Atomic() follows it.
constexpr RegisterMapChain<> BindingBuilder() {
	return RegisterMapBuilder();
}
