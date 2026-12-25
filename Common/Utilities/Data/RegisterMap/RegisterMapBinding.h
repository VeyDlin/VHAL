#pragma once
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/FlatList.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/Data/RegisterMap/RegisterMapAccess.h>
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
	return FlatSortedOrder<IndexType, Chain::count>([ids](IndexType index) {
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


// The record of a source by its index, or RegisterMapNoEntry when the index is past the records. The record is named only when the
// index is in range, so an unbound value does not name a record that is not there.
template<bool Found, std::size_t Index, typename Records>
struct RegisterMapRecordIf {
	using type = RegisterMapNoEntry;
};


template<std::size_t Index, typename Records>
struct RegisterMapRecordIf<true, Index, Records> {
	using type = typename FlatNth<Index, Records>::type;
};


// The types of the merged entry of description entry I: its own id, value type and steps, and the source of its id.
template<std::size_t I, typename Shape, typename Sources>
struct RegisterMapMergedAt {
	using Desc = typename FlatNth<I, typename Shape::ListType>::type;
	static constexpr std::size_t sourceIndex = Sources::IndexOfId(static_cast<uint16>(Desc::id));
	using Record = typename RegisterMapRecordIf<(sourceIndex < Sources::count), sourceIndex, typename Sources::ListType>::type;
	using RecordAtomic = typename Record::AtomicStep;
	static constexpr bool recordAtomic = RecordAtomic::isAtomic;
	using AtomicStep = std::conditional_t<recordAtomic, RecordAtomic, typename Desc::AtomicStep>;
	using I2cStep = typename Desc::I2cStep;
	using Merged = RegisterMapEntry<Desc::id, typename Desc::Value, typename Record::Source, typename Desc::RangeStep, typename Desc::ModbusStep, AtomicStep, I2cStep>;
};


// The merged entry of description entry I. The checks of the binding run here: each value has a source, the source's value type is the
// value's, a writable value has a set function, and an input or discrete placement has no set function.
template<std::size_t I, typename Shape, typename Sources, bool Shared>
constexpr typename RegisterMapMergedAt<I, Shape, Sources>::Merged RegisterMapMergeAt(const Sources& sources) {
	using Info = RegisterMapMergedAt<I, Shape, Sources>;
	using Desc = typename Info::Desc;
	using Merged = typename Info::Merged;
	Require<"RegisterMap: a value has no source">(Info::sourceIndex < Sources::count);
	const Desc& desc = FlatNth<I, typename Shape::ListType>::Of(Shape::built.list);
	Merged merged{};
	merged.access = desc.access;
	merged.range = desc.range;
	merged.modbus = desc.modbus;
	merged.i2c = desc.i2c;
	if constexpr (Info::recordAtomic) {
		merged.atomic = FlatNth<Info::sourceIndex, typename Sources::ListType>::Of(sources.list).atomic;
	} else {
		merged.atomic = desc.atomic;
	}
	if constexpr (Info::sourceIndex < Sources::count) {
		using Record = typename Info::Record;
		const Record& record = FlatNth<Info::sourceIndex, typename Sources::ListType>::Of(sources.list);
		merged.source = record.source;
		Require<"RegisterMap: a source's value type differs from the entry's type">(std::is_same_v<typename Record::Value, typename Desc::Value>);
		Require<"RegisterMap: an Atomic() value cannot have a fallible source: its read would run in a critical section">(
			!(Info::AtomicStep::isAtomic && RegisterMapReadCanFail<typename Record::Source>()));
		Require<"RegisterMap: a writable value needs a source with a set function">(desc.access == RegisterAccess::Read || Record::Source::kWritable);
		Require<"RegisterMap: input registers and discrete inputs cannot take a set function">(
			!(desc.modbus.hasModbus && (desc.modbus.table == RegisterTable::Input || desc.modbus.table == RegisterTable::Discrete) && Record::Source::kWritesThroughFunction));
		// A shared binding's source takes no placement, range or access step: those are the description's. A device entry is
		// its own description, so its steps stand.
		if constexpr (Shared) {
			Require<"RegisterMap: a source takes no placement; put the Modbus step on the description">(!Record::ModbusStep::hasModbus);
			Require<"RegisterMap: a source takes no range; put the Range step on the description">(!Record::RangeStep::hasRange);
			Require<"RegisterMap: a source takes no I2C placement; put the I2c step on the description">(!Record::I2cStep::hasI2c);
			Require<"RegisterMap: a source takes no ReadOnly or WriteOnly step; the description gives the access">(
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
		FlatListOf(RegisterMapMergeAt<I, Shape, Sources, Shared>(sources)...)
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
template<typename Shape, auto Bind>
requires BuilderFunction<Bind>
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


	// The value with the id, with the status of its read. A fallible source reports a failed read as its status, and any other source gives
	// ok with its value. Get is the read of a value that cannot fail; a fallible value is a compile error there.
	template<auto Id>
	static Result<TypeOf<Id>> TryGet() {
		const auto& entry = bound.template Find<Id>();
		TypeOf<Id> value{};
		ResultStatus status = RegisterMapAtomically(entry, [&entry, &value] {
			return RegisterMapSourceRead(entry.source, value);
		});
		if (status != ResultStatus::ok) {
			return status;
		}
		return value;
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
template<auto Make>
requires BuilderFunction<Make>
using RegisterMap = RegisterMapBinding<RegisterMapDescription<Make>, Make>;


// The start of the shared form's sources. Each source is added with Source<Id>(source), and Atomic() follows it.
constexpr RegisterMapChain<> BindingBuilder() {
	return RegisterMapBuilder();
}
