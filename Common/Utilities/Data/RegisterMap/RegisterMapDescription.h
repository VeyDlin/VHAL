#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/FlatList.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapShape.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>


// A description of a register map: each value's id, its type, its access, its range and its placements. It owns no sources,
// so a PC or a master compiles it:
//
//   enum class Value : uint16 {
//       setpoint = 0x0010,
//       temperature = 0x0011
//   };
//
//   using MotorDescription = RegisterMapDescription<+[] {
//       return RegisterMapBuilder()
//           .Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
//           .Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011);
//   }>;
//
// The checks run when the description is instantiated, so a wrong entry is a compile error with its message. The entries are one
// parameter pack: a step or an entry does not nest the type of the chain before it, so the depth of a constant does not grow with the
// number of entries.


// True for an id: an enum class with a uint16 underlying type.
template<typename IdType>
constexpr bool RegisterMapIsEnumId() {
	if constexpr (std::is_scoped_enum_v<IdType>) {
		return std::is_same_v<std::underlying_type_t<IdType>, uint16>;
	} else {
		return false;
	}
}


// True for a value type: an integer, a bool, or an std::array of them.
template<typename Value>
constexpr bool RegisterMapIsValueType() {
	return std::is_integral_v<typename RegisterMapShape<Value>::Element> && RegisterMapShape<Value>::count >= 1;
}


// True for the types a holding or input entry takes: an integer of 2, 4 or 8 bytes, or an array of 16-bit integers.
template<typename Value>
constexpr bool RegisterMapIsRegisterValue() {
	using Element = typename RegisterMapShape<Value>::Element;
	if constexpr (RegisterMapShape<Value>::isArray) {
		return std::is_integral_v<Element> && !std::is_same_v<Element, bool> && sizeof(Element) == 2;
	} else {
		return std::is_integral_v<Value> && !std::is_same_v<Value, bool> && (sizeof(Value) == 2 || sizeof(Value) == 4 || sizeof(Value) == 8);
	}
}


// True for the types a coil or discrete entry takes: bool, or an std::array of bool.
template<typename Value>
constexpr bool RegisterMapIsBitValue() {
	return std::is_same_v<typename RegisterMapShape<Value>::Element, bool>;
}


// The Modbus addresses a value takes at a placement: one per coil for a bit table, one per 16-bit register otherwise.
template<typename Value>
constexpr std::size_t RegisterMapAddressCount(RegisterTable table) {
	if (table == RegisterTable::Coil || table == RegisterTable::Discrete) {
		return RegisterMapShape<Value>::count;
	}
	if constexpr (RegisterMapShape<Value>::isArray) {
		return RegisterMapShape<Value>::count;
	} else {
		return sizeof(Value) / 2;
	}
}


// True when a range literal fits the element type. Only integer elements take a range.
template<typename Element, typename Literal>
constexpr bool RegisterMapRangeFits(Literal literal) {
	if constexpr (std::is_integral_v<Element> && !std::is_same_v<Element, bool> && std::is_integral_v<Literal> && !std::is_same_v<Literal, bool>) {
		return std::in_range<Element>(literal);
	} else {
		return false;
	}
}


// The source of an entry in a description, which has none. A binding gives the sources. The access of such an entry is ReadWrite.
struct RegisterMapNoSource {
	static constexpr bool kWritable = true;
	static constexpr bool kWritesThroughFunction = false;
};


// The value type of a state with no entry. Looking up an unknown id names it in its error.
struct RegisterMapNoValue {
};


// The optional steps of an entry. A step that is absent is an empty type, so the entry stores nothing for it; a step that is present
// holds its data. Each step type has the flag of the step as a constant (hasRange, hasModbus, hasI2c, isAtomic), so a constant expression
// reads it. The entry keeps the step types as [[no_unique_address]] members, so an absent step takes no bytes.
struct RegisterMapNoRange {
	static constexpr bool hasRange = false;
};


template<typename Element>
struct RegisterMapRange {
	static constexpr bool hasRange = true;

	Element min{};
	Element max{};
};


struct RegisterMapNoModbus {
	static constexpr bool hasModbus = false;
	static constexpr RegisterTable table = RegisterTable::Holding;
	static constexpr uint16 address = 0;
};


struct RegisterMapModbus {
	static constexpr bool hasModbus = true;

	RegisterTable table = RegisterTable::Holding;
	uint16 address = 0;
};


// The I2C placement of an entry, when it has none: the empty step.
struct RegisterMapNoI2c {
	static constexpr bool hasI2c = false;
	static constexpr uint16 address = 0;
};


// The I2C placement of an entry: the address of the value's first byte on an I2C slave. The address is a member, since the builder
// gives it per entry.
struct RegisterMapI2c {
	static constexpr bool hasI2c = true;

	uint16 address = 0;
};


struct RegisterMapNoAtomic {
	static constexpr bool isAtomic = false;
};


struct RegisterMapAtomic {
	static constexpr bool isAtomic = true;
};


// An entry: its id, its value type, its source, and its steps. The steps are values, so a constant expression reads them.
// The I2C step comes after the atomic step, so the entries that name the atomic step by position keep their meaning.
template<auto IdValue, typename ValueType, typename SourceType = RegisterMapNoSource, typename RangeType = RegisterMapNoRange, typename ModbusType = RegisterMapNoModbus, typename AtomicType = RegisterMapNoAtomic, typename I2cType = RegisterMapNoI2c>
struct RegisterMapEntry {
	using IdType = decltype(IdValue);
	using Value = ValueType;
	using Element = typename RegisterMapShape<ValueType>::Element;
	using Source = SourceType;
	using RangeStep = RangeType;
	using ModbusStep = ModbusType;
	using AtomicStep = AtomicType;
	using I2cStep = I2cType;

	static constexpr bool isOpen = true;
	static constexpr IdType id = IdValue;

	[[no_unique_address]] SourceType source{};
	RegisterAccess access = RegisterAccess::ReadWrite;
	[[no_unique_address]] RangeType range{};
	[[no_unique_address]] ModbusType modbus{};
	[[no_unique_address]] I2cType i2c{};
	[[no_unique_address]] AtomicType atomic{};
};


// The entry with the id, value and source of entry, and the steps given. A step that is replaced changes the entry's type.
template<typename Entry, typename RangeType, typename ModbusType, typename I2cType, typename AtomicType>
constexpr RegisterMapEntry<Entry::id, typename Entry::Value, typename Entry::Source, RangeType, ModbusType, AtomicType, I2cType> RegisterMapRetype(const Entry& entry, RangeType range, ModbusType modbus, I2cType i2c, AtomicType atomic) {
	RegisterMapEntry<Entry::id, typename Entry::Value, typename Entry::Source, RangeType, ModbusType, AtomicType, I2cType> result{};
	result.source = entry.source;
	result.access = entry.access;
	result.range = range;
	result.modbus = modbus;
	result.i2c = i2c;
	result.atomic = atomic;
	return result;
}


// The state of a chain with no entry: the result of a lookup of an unknown id, and the last entry of an empty chain.
struct RegisterMapNoEntry {
	static constexpr bool isOpen = false;
	using Value = RegisterMapNoValue;
	using Element = RegisterMapNoValue;
	using Source = RegisterMapNoSource;
	using AtomicStep = RegisterMapNoAtomic;
};


// What a map knows of an entry.
template<typename Entry>
constexpr ValueInfo RegisterMapInfoOf(const Entry& entry) {
	return ValueInfo{ static_cast<uint16>(Entry::id), sizeof(typename Entry::Value), entry.access, Entry::ModbusStep::hasModbus };
}


// The value type of an entry, or a named error when the entry is the state with no entry.
template<typename Entry>
struct RegisterMapValueOf {
	static_assert(Entry::isOpen, "RegisterMap: no value has this id");
	using Type = typename Entry::Value;
};


// The last entry of a chain, or RegisterMapNoEntry for an empty chain.
template<typename... Entries>
struct RegisterMapLastOf {
	using type = RegisterMapNoEntry;
};


template<typename Head, typename... Tail>
struct RegisterMapLastOf<Head, Tail...> {
	using type = typename FlatNth<sizeof...(Tail), FlatList<Head, Tail...>>::type;
};


// The entries of a description, in declaration order, as one parameter pack. Each step returns a new chain of the same entries, or of
// the entries with one appended.
template<typename... Entries>
struct RegisterMapChain {
	using ListType = FlatList<Entries...>;
	using LastEntry = typename RegisterMapLastOf<Entries...>::type;

	static constexpr std::size_t count = sizeof...(Entries);

	ListType list;


	// The ids of the entries, in declaration order.
	static constexpr std::array<uint16, count> Ids() {
		return std::array<uint16, count>{ static_cast<uint16>(Entries::id)... };
	}


	// The declaration index of the entry with the id given, or the count when no entry has it.
	static constexpr std::size_t IndexOfId(uint16 id) {
		constexpr std::array<uint16, count> ids = Ids();
		return TypeList::IndexWhereItem(ids, [id](uint16 value) {
			return value == id;
		});
	}


	// The number of entries. Reading it as a value evaluates the chain, so its checks run.
	constexpr std::size_t Size() const {
		return count;
	}


	// True when an entry of the chain has the id given.
	template<auto Id>
	static constexpr bool Contains() {
		return IndexOfId(static_cast<uint16>(Id)) < count;
	}


	// True when an entry of the chain has the id given, at run time.
	constexpr bool HasId(uint16 id) const {
		return IndexOfId(id) < count;
	}


	// True when every id of this chain is an id of other. Other is a chain with HasId.
	template<typename Other>
	constexpr bool IdsIn(const Other& other) const {
		return (true && ... && other.HasId(static_cast<uint16>(Entries::id)));
	}


	// The entry with the id given, or RegisterMapNoEntry when none has it.
	template<auto Id>
	constexpr auto Find() const {
		if constexpr (Contains<Id>()) {
			return FlatNth<IndexOfId(static_cast<uint16>(Id)), ListType>::Of(list);
		} else {
			return RegisterMapNoEntry{};
		}
	}


	// What the map knows of the entry at the declaration index given.
	constexpr ValueInfo InfoAt(std::size_t index) const {
		return FlatListVisit<ValueInfo>(list, index, [](auto& entry) {
			return RegisterMapInfoOf(entry);
		}, ValueInfo{});
	}


	// Calls action with the entry at the declaration index given, and returns its status. An index the chain does not have is a bad address.
	template<typename Action>
	constexpr ResultStatus VisitIndex(std::size_t index, Action action) const {
		return FlatListVisit<ResultStatus>(list, index, action, ResultStatus::badAddress);
	}




	// Adds an entry after the chain.
	template<typename NewEntry>
	constexpr RegisterMapChain<Entries..., NewEntry> Append(const NewEntry& entry) const {
		return RegisterMapChain<Entries..., NewEntry>{ FlatListAppend(list, entry) };
	}


	// Opens an entry of a value type, with no source: a description.
	template<auto IdValue, typename ValueType>
	constexpr RegisterMapChain<Entries..., RegisterMapEntry<IdValue, ValueType>> Entry() const {
		Require<"RegisterMap: value ids are an enum class with a uint16 underlying type">(RegisterMapIsEnumId<decltype(IdValue)>());
		Require<"RegisterMap: a value type is an integer, bool, or an array of them">(RegisterMapIsValueType<ValueType>());
		Require<"RegisterMap: two entries share one id">(!Contains<IdValue>());
		return Append(RegisterMapEntry<IdValue, ValueType>{});
	}


	// Opens an entry with its source. The value type is the source's, and the access is the source's: ReadWrite when the source
	// is writable, Read when it is not.
	template<auto IdValue, typename SourceType>
	constexpr auto Entry(SourceType source) const {
		using ValueType = typename SourceType::Value;
		using NewEntry = RegisterMapEntry<IdValue, ValueType, SourceType>;
		Require<"RegisterMap: value ids are an enum class with a uint16 underlying type">(RegisterMapIsEnumId<decltype(IdValue)>());
		Require<"RegisterMap: a value type is an integer, bool, or an array of them">(RegisterMapIsValueType<ValueType>());
		Require<"RegisterMap: two entries share one id">(!Contains<IdValue>());
		NewEntry entry{};
		entry.source = source;
		entry.access = SourceType::kWritable ? RegisterAccess::ReadWrite : RegisterAccess::Read;
		return Append(entry);
	}


	// Opens the source of a bound value, in a binding. Each id has one source.
	template<auto IdValue, typename SourceType>
	constexpr auto Source(SourceType source) const {
		Require<"RegisterMap: two sources are bound to one id">(!Contains<IdValue>());
		return Entry<IdValue>(source);
	}


	// Applies a step to the last entry. A step with no entry is a compile error.
	template<typename Step>
	constexpr auto Edit(Step step) const {
		if constexpr (count == 0) {
			Require<"RegisterMap: a step follows an entry: start one with Entry<Id, Type>()">(false);
			return RegisterMapChain<Entries...>{ list };
		} else {
			LastEntry edited = FlatNth<count - 1, ListType>::Of(list);
			step(edited);
			return RegisterMapChain<Entries...>{ FlatListReplaceLast(list, edited) };
		}
	}


	// Replaces the last entry with the entry the step returns. The step may return an entry of another step type, and the chain's type
	// follows it: a step that adds a placement or a range changes the last entry's type, so an absent step stays out of the entry.
	template<typename Step>
	constexpr auto Replace(Step step) const {
		if constexpr (count == 0) {
			Require<"RegisterMap: a step follows an entry: start one with Entry<Id, Type>()">(false);
			return RegisterMapChain<Entries...>{ list };
		} else {
			using Edited = decltype(step(FlatNth<count - 1, ListType>::Of(list)));
			Edited edited = step(FlatNth<count - 1, ListType>::Of(list));
			return ReplacedLast(edited, std::make_index_sequence<count - 1>{});
		}
	}


	// The chain with the last entry replaced by edited, whose type may differ. The entries before it keep their types.
	template<typename Edited, std::size_t... Prefix>
	constexpr RegisterMapChain<typename FlatNth<Prefix, ListType>::type..., Edited> ReplacedLast(const Edited& edited, std::index_sequence<Prefix...>) const {
		using NewList = FlatList<typename FlatNth<Prefix, ListType>::type..., Edited>;
		return RegisterMapChain<typename FlatNth<Prefix, ListType>::type..., Edited>{
			NewList{ { FlatLeaf<Prefix, typename FlatNth<Prefix, ListType>::type>{ FlatLeafOf<Prefix>(list) }..., FlatLeaf<count - 1, Edited>{ edited } } }
		};
	}


	// The access is Read.
	constexpr auto ReadOnly() const {
		return Edit([](auto& entry) {
			entry.access = RegisterAccess::Read;
		});
	}


	// The access is Write: a value a master may write and never read, such as a key or a command. The value is read by firmware with
	// Get. A source with no set function cannot take a write, so the entry is a compile error.
	constexpr auto WriteOnly() const {
		using Source = typename LastEntry::Source;
		Require<"RegisterMap: a write-only value needs a source with a set function">(Source::kWritable);
		return Edit([](auto& entry) {
			entry.access = RegisterAccess::Write;
		});
	}


	// The values from min to max are accepted by a write, each element of the value. The literals must fit the value's element type.
	template<typename Low, typename High>
	constexpr auto Range(Low low, High high) const {
		using Element = typename LastEntry::Element;
		Require<"RegisterMap: a range's literal does not fit the entry's type">(RegisterMapRangeFits<Element>(low) && RegisterMapRangeFits<Element>(high));
		Require<"RegisterMap: a range's minimum is above its maximum">(static_cast<Element>(low) <= static_cast<Element>(high));
		return Replace([low, high](const auto& entry) {
			RegisterMapRange<Element> range{ static_cast<Element>(low), static_cast<Element>(high) };
			return RegisterMapRetype(entry, range, entry.modbus, entry.i2c, entry.atomic);
		});
	}


	// A Modbus placement: a holding or input register table, or a coil or discrete table, at the address given.
	constexpr auto Modbus(RegisterTable table, uint16 address) const {
		using Value = typename LastEntry::Value;
		if (table == RegisterTable::Coil || table == RegisterTable::Discrete) {
			Require<"RegisterMap: a coil or discrete input is a bool or an array of bool">(RegisterMapIsBitValue<Value>());
		} else {
			Require<"RegisterMap: a register value is an integer of 2, 4 or 8 bytes, or an array of 16-bit integers">(RegisterMapIsRegisterValue<Value>());
		}
		Require<"RegisterMap: a block runs past Modbus address 0xFFFF">(static_cast<std::size_t>(address) + RegisterMapAddressCount<Value>(table) - 1 <= 0xFFFFU);
		return Replace([table, address](const auto& entry) {
			RegisterMapModbus modbus{ table, address };
			return RegisterMapRetype(entry, entry.range, modbus, entry.i2c, entry.atomic);
		});
	}


	// An I2C placement: the value's first byte is at the I2C slave address given, and the value's bytes take the addresses above it, one
	// each. The last byte must stay within 0xFFFF, so a value that runs past it is a compile error.
	constexpr auto I2c(uint16 address) const {
		using Value = typename LastEntry::Value;
		Require<"RegisterMap: a value runs past I2C address 0xFFFF">(static_cast<std::size_t>(address) + sizeof(Value) - 1 <= 0xFFFFU);
		return Replace([address](const auto& entry) {
			RegisterMapI2c i2c{ address };
			return RegisterMapRetype(entry, entry.range, entry.modbus, i2c, entry.atomic);
		});
	}


	// The VUB rule: the value is copied in a critical section. A fallible source cannot be copied there, since its read is a bus read.
	constexpr auto Atomic() const {
		return Replace([](const auto& entry) {
			Require<"RegisterMap: an Atomic() value cannot have a fallible source: its read would run in a critical section">(
				!RegisterMapReadCanFail<typename std::remove_cvref_t<decltype(entry)>::Source>());
			return RegisterMapRetype(entry, entry.range, entry.modbus, entry.i2c, RegisterMapAtomic{});
		});
	}
};


// The start of a description. Each entry opens with Entry<Id, Type>().
constexpr RegisterMapChain<> RegisterMapBuilder() {
	return RegisterMapChain<>{ FlatList<>{} };
}


// The entry with its source removed: the id, value, access and steps of entry. A description keeps no source, so a client that takes
// one names no source type.
template<typename Entry>
constexpr RegisterMapEntry<Entry::id, typename Entry::Value, RegisterMapNoSource, typename Entry::RangeStep, typename Entry::ModbusStep, typename Entry::AtomicStep, typename Entry::I2cStep> RegisterMapDropSource(const Entry& entry) {
	RegisterMapEntry<Entry::id, typename Entry::Value, RegisterMapNoSource, typename Entry::RangeStep, typename Entry::ModbusStep, typename Entry::AtomicStep, typename Entry::I2cStep> result{};
	result.access = entry.access;
	result.range = entry.range;
	result.modbus = entry.modbus;
	result.i2c = entry.i2c;
	result.atomic = entry.atomic;
	return result;
}


template<typename Chain, std::size_t... I>
constexpr auto RegisterMapDropSourcesAt(const Chain& chain, std::index_sequence<I...>) {
	return RegisterMapChain<decltype(RegisterMapDropSource(FlatNth<I, typename Chain::ListType>::Of(chain.list)))...>{
		FlatListOf(RegisterMapDropSource(FlatNth<I, typename Chain::ListType>::Of(chain.list))...)
	};
}


// The chain of a builder's entries with each source removed. The steps stay.
template<typename Chain>
constexpr auto RegisterMapDropSources(const Chain& chain) {
	return RegisterMapDropSourcesAt(chain, std::make_index_sequence<Chain::count>{});
}


// The description built by Make. Its values are the entries of the builder, and its type is the list of them, with no sources.
template<auto Make>
requires BuilderFunction<Make>
struct RegisterMapDescription {
	using Chain = decltype(RegisterMapDropSources(Make()));
	using ListType = typename Chain::ListType;

	static constexpr Chain built = RegisterMapDropSources(Make());
	static constexpr bool isDescribed = true;
	static constexpr bool isBound = false;
	static constexpr std::size_t count = built.Size();

	using Description = RegisterMapDescription;

	template<auto Id>
	using EntryOf = decltype(built.template Find<Id>());

	template<auto Id>
	using TypeOf = typename RegisterMapValueOf<EntryOf<Id>>::Type;


	// The entry with the id given: its access, its range and its placements.
	template<auto Id>
	static constexpr EntryOf<Id> Find() {
		static_assert(EntryOf<Id>::isOpen, "RegisterMap: no value has this id");
		return built.template Find<Id>();
	}


	// What the map knows of the value at the declaration index given.
	static constexpr ValueInfo InfoAt(std::size_t index) {
		return built.InfoAt(index);
	}
};


// The interface of a described map that a consumer needs with no sources (a client): a description, or the bound form of a binding. The
// concepts take the bound form too, so the two forms are one template. This header is System-free, so a client includes it alone.
template<typename Map>
concept DescribedRegisterMap = Map::isDescribed && requires {
	typename Map::Description;
	{ Map::count } -> std::convertible_to<std::size_t>;
	{ Map::InfoAt(std::size_t{}) } -> std::same_as<ValueInfo>;
};
