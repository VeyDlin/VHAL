#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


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
//       return BindingBuilder<MotorDescription>()
//           .Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
//           .Source<Value::temperature>(Computed(&ReadTemperature));
//   }>;
//
// Both are the one class template RegisterMapBinding. The checks run when the map is instantiated. A write is all or nothing per
// record, and a batch is checked in full before any write.


// One record of a batch: the id, the byte offset in the value, and the bytes to store there.
struct ByteRecord {
	uint16 id;
	std::size_t byteOffset;
	std::span<const uint8> bytes;
};


// The index type of a lookup over count entries: 8 bits up to 255 entries, 16 bits above.
template<std::size_t Count>
using RegisterMapIndexOf = std::conditional_t<(Count <= 255), uint8, uint16>;


// One line of the sorted lookup: an id and the declaration index of its entry.
template<typename IndexType>
struct RegisterMapLookupItem {
	uint16 id;
	IndexType index;
};


// The lookup table of a description: its ids in ascending order, each with its declaration index.
template<typename IndexType, typename Shape>
constexpr std::array<RegisterMapLookupItem<IndexType>, Shape::count> RegisterMapBuildLookup() {
	std::array<RegisterMapLookupItem<IndexType>, Shape::count> items{};
	for (std::size_t index = 0; index < Shape::count; index++) {
		items[index] = RegisterMapLookupItem<IndexType>{ Shape::built.IdAt(index), static_cast<IndexType>(index) };
	}
	for (std::size_t index = 1; index < Shape::count; index++) {
		std::size_t position = index;
		while (position > 0 && items[position - 1].id > items[position].id) {
			RegisterMapLookupItem<IndexType> held = items[position - 1];
			items[position - 1] = items[position];
			items[position] = held;
			position--;
		}
	}
	return items;
}


// True when the two entries have the same id. A visitor instantiates its operation only for a pair with the same id, so an operation is
// never built with the types of two different values.
template<typename Entry, typename Record>
constexpr bool RegisterMapSameId() {
	return static_cast<uint16>(Entry::id) == static_cast<uint16>(Record::id);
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
	return !entry.hasRange || (element >= entry.rangeMin && element <= entry.rangeMax);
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


// Reads the bytes of an entry from byteOffset into out. The entry is read once.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapReadEntry(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<uint8> out) {
	using Value = typename Entry::Value;
	if (!RegisterMapCanRead(entry)) {
		return ResultStatus::accessError;
	}
	if (byteOffset > sizeof(Value) || out.size() > sizeof(Value) - byteOffset) {
		return ResultStatus::badAddress;
	}
	std::array<uint8, sizeof(Value)> bytes = ToBytes<order>(source.Get());
	for (std::size_t index = 0; index < out.size(); index++) {
		out[index] = bytes[byteOffset + index];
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
	if constexpr (RegisterMapShape<Value>::isArray) {
		std::array<uint8, sizeof(Value)> current = ToBytes<order>(source.Get());
		for (std::size_t index = 0; index < bytes.size(); index++) {
			current[byteOffset + index] = bytes[index];
		}
		merged = FromBytes<order, Value>(current);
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


// The write of bytes to an entry: the checks, then the set function.
template<ByteOrder order, typename Entry, typename Source>
ResultStatus RegisterMapApplyWrite(const Entry& entry, const Source& source, std::size_t byteOffset, std::span<const uint8> bytes) {
	typename Entry::Value merged{};
	ResultStatus status = RegisterMapCheckWrite<order>(entry, source, byteOffset, bytes, merged);
	if (status != ResultStatus::ok) {
		return status;
	}
	return source.Set(merged);
}


// The typed write of a value: access, range, the check function, then the set function.
template<typename Entry, typename Source, typename Value>
ResultStatus RegisterMapSetValue(const Entry& entry, const Source& source, Value value) {
	if (!RegisterMapCanWrite(entry) || !Source::kWritable) {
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


// The checks of a binding, which run when the map is instantiated. Every value has one source, each source is for a value of the
// description, the source's value type is the entry's, and a writable value has a set function. Returns the number of values.
template<typename Shape, typename Sources>
constexpr std::size_t RegisterMapCheckBinding(const Sources& sources) {
	for (std::size_t index = 0; index < Shape::count; index++) {
		Shape::built.VisitIndex(index, [&sources](auto& entry) {
			using EntryType = std::remove_cvref_t<decltype(entry)>;
			using Value = typename EntryType::Value;
			uint16 id = static_cast<uint16>(EntryType::id);
			Require<"RegisterMap: a value has no source">(sources.HasId(id));
			sources.VisitId(id, [&entry](auto& record) {
				using SourceType = std::remove_cvref_t<decltype(record.source)>;
				Require<"RegisterMap: a source's value type differs from the entry's type">(std::is_same_v<typename SourceType::Value, Value>);
				Require<"RegisterMap: a writable value needs a source with a set function">(entry.access == RegisterAccess::Read || SourceType::kWritable);
				Require<"RegisterMap: input registers and discrete inputs cannot take a set function">(
					!(entry.hasModbus && (entry.table == RegisterTable::Input || entry.table == RegisterTable::Discrete) && SourceType::kWritesThroughFunction));
				return ResultStatus::ok;
			});
			return ResultStatus::ok;
		});
	}
	for (std::size_t index = 0; index < Sources::count; index++) {
		sources.VisitIndex(index, [](auto& record) {
			uint16 id = static_cast<uint16>(std::remove_cvref_t<decltype(record)>::id);
			Require<"RegisterMap: a source is bound to an id the description does not have">(Shape::built.HasId(id));
			return ResultStatus::ok;
		});
	}
	return Shape::count;
}


// A bound map: the values of Shape, each with the source that Bind gives. Shape is a description; Bind returns the sources as a chain
// of entries, one per value, built with BindingBuilder (shared form) or with the device entries (RegisterMap).
template<typename Shape, auto (*Bind)()>
struct RegisterMapBinding {
	using Description = Shape;
	using Sources = decltype(Bind());
	using IndexType = RegisterMapIndexOf<Shape::count>;

	static constexpr Sources bound = Bind();
	static constexpr bool isDescribed = true;
	static constexpr bool isBound = true;
	static constexpr std::size_t count = RegisterMapCheckBinding<Shape>(bound);

	template<auto Id>
	using TypeOf = typename Shape::template TypeOf<Id>;


	// The value with the id: its source's current value.
	template<auto Id>
	static TypeOf<Id> Get() {
		return bound.template Find<Id>().source.Get();
	}


	// Stores a value, in the order of the rules: access, range, check, then the set function.
	template<auto Id>
	static ResultStatus Set(TypeOf<Id> value) {
		return RegisterMapSetValue(Shape::template Find<Id>(), bound.template Find<Id>().source, value);
	}


	// Reads the bytes of the value with the id, from byteOffset.
	template<ByteOrder order>
	static ResultStatus ReadBytes(uint16 id, std::size_t byteOffset, std::span<uint8> out) {
		return Shape::built.VisitId(id, [&id, &byteOffset, &out](auto& entry) {
			return bound.VisitId(id, [&entry, &byteOffset, &out](auto& record) {
				if constexpr (RegisterMapSameId<std::remove_cvref_t<decltype(entry)>, std::remove_cvref_t<decltype(record)>>()) {
					return RegisterMapReadEntry<order>(entry, record.source, byteOffset, out);
				} else {
					return ResultStatus::badAddress;
				}
			});
		});
	}


	// Writes bytes to the value with the id, at byteOffset. A write is all or nothing for the value.
	template<ByteOrder order>
	static ResultStatus WriteBytes(uint16 id, std::size_t byteOffset, std::span<const uint8> bytes) {
		return Shape::built.VisitId(id, [&id, &byteOffset, &bytes](auto& entry) {
			return bound.VisitId(id, [&entry, &byteOffset, &bytes](auto& record) {
				if constexpr (RegisterMapSameId<std::remove_cvref_t<decltype(entry)>, std::remove_cvref_t<decltype(record)>>()) {
					return RegisterMapApplyWrite<order>(entry, record.source, byteOffset, bytes);
				} else {
					return ResultStatus::badAddress;
				}
			});
		});
	}


	// Writes a batch. Two records for one id are refused before any check. The check pass covers every record before the write
	// pass; a set function that fails in the write pass stops it, and the records before it stay written.
	template<ByteOrder order>
	static ResultStatus WriteBatch(std::span<const ByteRecord> records) {
		for (std::size_t first = 0; first < records.size(); first++) {
			for (std::size_t second = first + 1; second < records.size(); second++) {
				if (records[first].id == records[second].id) {
					return ResultStatus::invalidParameter;
				}
			}
		}
		for (std::size_t index = 0; index < records.size(); index++) {
			ResultStatus status = RecordStatus<order, false>(records[index]);
			if (status != ResultStatus::ok) {
				return status;
			}
		}
		for (std::size_t index = 0; index < records.size(); index++) {
			ResultStatus status = RecordStatus<order, true>(records[index]);
			if (status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}


	// The declaration index of the value with the id, or the count when the map has no such value.
	static std::size_t IndexOf(uint16 id) {
		constexpr std::array<RegisterMapLookupItem<IndexType>, Shape::count> table = RegisterMapBuildLookup<IndexType, Shape>();
		std::size_t low = 0;
		std::size_t high = Shape::count;
		while (low < high) {
			std::size_t middle = low + (high - low) / 2;
			if (table[middle].id == id) {
				return static_cast<std::size_t>(table[middle].index);
			}
			if (table[middle].id < id) {
				low = middle + 1;
			} else {
				high = middle;
			}
		}
		return Shape::count;
	}


	// What the map knows of the value at the declaration index given.
	static ValueInfo InfoAt(std::size_t index) {
		return Shape::InfoAt(index);
	}


private:
	// The check of a record (apply false) or its write (apply true).
	template<ByteOrder order, bool apply>
	static ResultStatus RecordStatus(const ByteRecord& record) {
		return Shape::built.VisitId(record.id, [&record](auto& entry) {
			return bound.VisitId(record.id, [&entry, &record](auto& source) {
				if constexpr (RegisterMapSameId<std::remove_cvref_t<decltype(entry)>, std::remove_cvref_t<decltype(source)>>()) {
					if constexpr (apply) {
						return RegisterMapApplyWrite<order>(entry, source.source, record.byteOffset, record.bytes);
					} else {
						return RegisterMapCheckOnly<order>(entry, source.source, record.byteOffset, record.bytes);
					}
				} else {
					return ResultStatus::badAddress;
				}
			});
		});
	}
};


// The bound interface of an interface map, for a consumer that needs a description only (a client). The concepts take the bound
// form too, so the two forms are one template.
template<typename Map>
concept DescribedRegisterMap = Map::isDescribed && requires {
	typename Map::Description;
	{ Map::count } -> std::convertible_to<std::size_t>;
	{ Map::InfoAt(std::size_t{}) } -> std::same_as<ValueInfo>;
};


template<typename Map>
concept BoundRegisterMap = DescribedRegisterMap<Map> && Map::isBound && requires(uint16 id, std::size_t offset, std::span<uint8> out, std::span<const uint8> bytes, std::span<const ByteRecord> records) {
	{ Map::template ReadBytes<ByteOrder::big>(id, offset, out) } -> std::same_as<ResultStatus>;
	{ Map::template WriteBytes<ByteOrder::big>(id, offset, bytes) } -> std::same_as<ResultStatus>;
	{ Map::template WriteBatch<ByteOrder::big>(records) } -> std::same_as<ResultStatus>;
	{ Map::IndexOf(id) } -> std::convertible_to<std::size_t>;
};


// The device form: the sources are declared inline, and the description is the same chain with the sources kept out of the shared part.
template<auto (*Make)()>
using RegisterMap = RegisterMapBinding<RegisterMapDescription<Make>, Make>;


// The start of the shared form's sources. Each source is added with Source<Id>(source), and Atomic() follows it.
template<typename Description>
constexpr RegisterMapChain<RegisterMapStart, RegisterMapNoEntry> BindingBuilder() {
	return RegisterMapBuilder();
}
