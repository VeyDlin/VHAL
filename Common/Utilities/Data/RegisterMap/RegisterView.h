#pragma once
#include <Protocols/Modbus/ModbusView.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <cstddef>


// A view of user data as Modbus tables: the Modbus projection of a RegisterMap whose entries are placed by table and address. The
// view owns no storage: each entry points at a user variable, or at functions that read and write a value. The view is built by a
// captureless lambda:
//
//   extern uint16 setpoint;
//   bool CheckSetpoint(uint16 value);
//   uint16 ReadChipTemperature();
//
//   using Table = RegisterView<+[] {
//       return RegisterViewBuilder()
//           .HoldingRegisters(0x0000, Variable(&setpoint, &CheckSetpoint))
//           .InputRegisters(0x0010, Computed(&ReadChipTemperature))
//           .Coils(0x0000, Variable(&relayState));
//   }>;
//
// RegisterView<Make> is ModbusView over RegisterMap<Make>. Each entry gets an id from its position, which no caller sees. The entry
// rules are those of RegisterMapDescription (a register value is an integer of 2, 4 or 8 bytes or an array of 16-bit integers; a coil or
// discrete input is a bool or an array of bool) and of ModbusView (no two entries share a Modbus address, no block runs past 0xFFFF).
// Input registers and discrete inputs are read only.


// The id of an entry of a RegisterView. The entries are numbered by their position in the builder.
enum class RegisterViewId : uint16 {
};


// The chain of a RegisterView builder: a RegisterMapChain whose four table steps place an entry in a Modbus table.
template<typename... Entries>
struct RegisterViewChain;


// Wraps a chain of a RegisterMapChain type in a RegisterViewChain of the same entries.
template<typename... Entries>
constexpr RegisterViewChain<Entries...> RegisterViewWrap(const RegisterMapChain<Entries...>& chain);


template<typename... Entries>
struct RegisterViewChain : RegisterMapChain<Entries...> {
	using Base = RegisterMapChain<Entries...>;


	constexpr RegisterViewChain() = default;


	constexpr explicit RegisterViewChain(const Base& base) : Base(base) {
	}


	// Adds an entry of the source at the address, in the Modbus table of the step.
	template<typename Source>
	constexpr auto HoldingRegisters(uint16 address, Source source) const {
		return Place<RegisterTable::Holding>(address, source);
	}


	template<typename Source>
	constexpr auto InputRegisters(uint16 address, Source source) const {
		return Place<RegisterTable::Input>(address, source);
	}


	template<typename Source>
	constexpr auto Coils(uint16 address, Source source) const {
		return Place<RegisterTable::Coil>(address, source);
	}


	template<typename Source>
	constexpr auto DiscreteInputs(uint16 address, Source source) const {
		return Place<RegisterTable::Discrete>(address, source);
	}


private:
	template<RegisterTable Table, typename Source>
	constexpr auto Place(uint16 address, Source source) const {
		constexpr RegisterViewId id = static_cast<RegisterViewId>(sizeof...(Entries));
		return RegisterViewWrap(Base::template Entry<id>(source).Modbus(Table, address));
	}
};


// The start of a RegisterView builder. Each table step adds one entry.
constexpr RegisterViewChain<> RegisterViewBuilder() {
	return RegisterViewChain<>(RegisterMapBuilder());
}


template<typename... Entries>
constexpr RegisterViewChain<Entries...> RegisterViewWrap(const RegisterMapChain<Entries...>& chain) {
	return RegisterViewChain<Entries...>(chain);
}


// The view: a ModbusView over the RegisterMap that Make describes. Make is a captureless lambda that returns a RegisterViewBuilder.
//
// Reads return ok, or badAddress when a register or coil of the range has no entry. A read may cover part of an entry.
// Writes check the whole request first and return badAddress (a range with no entry, a number or bool entry that is not covered
// whole, or a range that wraps past 0xFFFF), accessError (a read-only entry), or invalidData (a check rejected a value); nothing
// is written then. An array entry may be covered in part. A set function that fails during the write returns error, and the entries
// before it stay written.
template<auto Make>
requires BuilderFunction<Make>
using RegisterView = ModbusView<RegisterMap<Make>>;
