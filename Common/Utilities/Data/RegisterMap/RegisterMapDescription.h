#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <array>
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
// The checks run when the description is instantiated, so a wrong entry is a compile error with its message.


// True for an id: an enum class with a uint16 underlying type.
template<typename IdType>
constexpr bool RegisterMapIsEnumId() {
	if constexpr (std::is_enum_v<IdType>) {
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


// An entry being built: its id, its value type, and the steps applied to it. The steps are values, so a constant expression
// reads them. An absent step has its default value and its flag off.
template<auto IdValue, typename ValueType>
struct RegisterMapEntry {
	using IdType = decltype(IdValue);
	using Value = ValueType;
	using Element = typename RegisterMapShape<ValueType>::Element;

	static constexpr bool isOpen = true;
	static constexpr IdType id = IdValue;

	RegisterAccess access = RegisterAccess::ReadWrite;
	bool hasRange = false;
	Element rangeMin{};
	Element rangeMax{};
	bool hasModbus = false;
	RegisterTable table = RegisterTable::Holding;
	uint16 address = 0;
	bool atomic = false;
};


// The state with no entry open: at the start of a description, or after a step that opened none.
struct RegisterMapNoEntry {
	static constexpr bool isOpen = false;
};


// The chain before the first entry. It holds no entry.
struct RegisterMapStart {
	static constexpr std::size_t count = 0;


	template<auto Id>
	constexpr bool Contains() const {
		return false;
	}


	template<auto Id>
	constexpr RegisterMapNoEntry Find() const {
		return RegisterMapNoEntry{};
	}
};


// True when the entry is open and has the id given.
template<typename Entry, auto Id>
constexpr bool RegisterMapIdIs() {
	if constexpr (Entry::isOpen) {
		return Entry::id == Id;
	} else {
		return false;
	}
}


// The entries of a description, in declaration order. Previous holds the entries before Open, and Open is the entry being built
// or RegisterMapNoEntry. Each step returns a new chain.
template<typename Previous, typename Open>
struct RegisterMapChain {
	static constexpr std::size_t count = Previous::count + (Open::isOpen ? std::size_t{ 1 } : std::size_t{ 0 });

	Previous previous;
	Open open;


	// The number of entries. Reading it as a value evaluates the chain, so its checks run.
	constexpr std::size_t Size() const {
		return count;
	}


	// True when an entry of the chain has the id given.
	template<auto Id>
	constexpr bool Contains() const {
		return RegisterMapIdIs<Open, Id>() || previous.template Contains<Id>();
	}


	// The entry with the id given, or RegisterMapNoEntry when none has it.
	template<auto Id>
	constexpr auto Find() const {
		if constexpr (RegisterMapIdIs<Open, Id>()) {
			return open;
		} else {
			return previous.template Find<Id>();
		}
	}


	// Opens an entry: the open one, if any, is closed into the chain first.
	template<auto IdValue, typename ValueType>
	constexpr auto Entry() const {
		using NewEntry = RegisterMapEntry<IdValue, ValueType>;
		Require<"RegisterMap: value ids are an enum class with a uint16 underlying type">(RegisterMapIsEnumId<decltype(IdValue)>());
		Require<"RegisterMap: a value type is an integer, bool, or an array of them">(RegisterMapIsValueType<ValueType>());
		Require<"RegisterMap: two entries share one id">(!Contains<IdValue>());
		if constexpr (Open::isOpen) {
			return RegisterMapChain<RegisterMapChain<Previous, Open>, NewEntry>{ *this, NewEntry{} };
		} else {
			return RegisterMapChain<Previous, NewEntry>{ previous, NewEntry{} };
		}
	}


	// The access is Read.
	constexpr RegisterMapChain<Previous, Open> ReadOnly() const {
		return Edit([](auto& entry) {
			entry.access = RegisterAccess::Read;
		});
	}


	// The values from min to max are accepted by a write, each element of the value. The literals must fit the value's element type.
	template<typename Low, typename High>
	constexpr RegisterMapChain<Previous, Open> Range(Low low, High high) const {
		using Element = typename Open::Element;
		Require<"RegisterMap: a range's literal does not fit the entry's type">(RegisterMapRangeFits<Element>(low) && RegisterMapRangeFits<Element>(high));
		Require<"RegisterMap: a range's minimum is above its maximum">(static_cast<Element>(low) <= static_cast<Element>(high));
		return Edit([low, high](auto& entry) {
			entry.hasRange = true;
			entry.rangeMin = static_cast<Element>(low);
			entry.rangeMax = static_cast<Element>(high);
		});
	}


	// A Modbus placement: a holding or input register table, or a coil or discrete table, at the address given.
	constexpr RegisterMapChain<Previous, Open> Modbus(RegisterTable table, uint16 address) const {
		using Value = typename Open::Value;
		if (table == RegisterTable::Coil || table == RegisterTable::Discrete) {
			Require<"RegisterMap: a coil or discrete input is a bool or an array of bool">(RegisterMapIsBitValue<Value>());
		} else {
			Require<"RegisterMap: a register value is an integer of 2, 4 or 8 bytes, or an array of 16-bit integers">(RegisterMapIsRegisterValue<Value>());
		}
		Require<"RegisterMap: a block runs past Modbus address 0xFFFF">(static_cast<std::size_t>(address) + RegisterMapAddressCount<Value>(table) - 1 <= 0xFFFF);
		return Edit([table, address](auto& entry) {
			entry.hasModbus = true;
			entry.table = table;
			entry.address = address;
		});
	}


	// The VUB rule: the value is copied in a critical section.
	constexpr RegisterMapChain<Previous, Open> Atomic() const {
		return Edit([](auto& entry) {
			entry.atomic = true;
		});
	}


	// Applies a step to the open entry. A step with no open entry is a compile error.
	template<typename Step>
	constexpr RegisterMapChain<Previous, Open> Edit(Step step) const {
		if constexpr (Open::isOpen) {
			Open edited = open;
			step(edited);
			return RegisterMapChain<Previous, Open>{ previous, edited };
		} else {
			Require<"RegisterMap: a step follows an entry: start one with Entry<Id, Type>()">(false);
			return *this;
		}
	}
};


// The start of a description. Each entry opens with Entry<Id, Type>().
constexpr RegisterMapChain<RegisterMapStart, RegisterMapNoEntry> RegisterMapBuilder() {
	return RegisterMapChain<RegisterMapStart, RegisterMapNoEntry>{ RegisterMapStart{}, RegisterMapNoEntry{} };
}


// The description built by Make. Its values are the entries of the builder, and its type is a fixed list of them.
template<auto (*Make)()>
struct RegisterMapDescription {
	using Chain = decltype(Make());

	static constexpr Chain built = Make();
	static constexpr bool isDescribed = true;
	static constexpr bool isBound = false;
	static constexpr std::size_t count = built.Size();

	using Description = RegisterMapDescription;

	template<auto Id>
	using EntryOf = decltype(built.template Find<Id>());

	template<auto Id>
	using TypeOf = typename EntryOf<Id>::Value;


	// The entry with the id given: its access, its range and its placements.
	template<auto Id>
	static constexpr EntryOf<Id> Find() {
		return built.template Find<Id>();
	}
};
