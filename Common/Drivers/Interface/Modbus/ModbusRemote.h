#pragma once
#include <Drivers/Interface/Modbus/ModbusClient.h>
#include <Drivers/Interface/Modbus/ModbusResult.h>
#include <Drivers/Interface/Modbus/PDU/PduCommon.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The Modbus remote: reads and writes the values of a described map through a Modbus client, by the Modbus placement each value has
// in the description. Holding and input registers go through the register functions, coils and discrete inputs through the bit
// functions. A value without a placement does not compile, and so does a write to a read-only value or to an input or discrete table. The remote stores no
// source: it holds only the client reference.
//
//   using Plc = ModbusClient<Link, RtuFramer, +[] {
//       return ClientBuilder().SlaveAddress(1).Timeout(500).Retries(2);
//   }>;
//
//   Plc plc(link);
//   ModbusRemote<MotorDescription, Plc> remote(plc);
//   Result<uint16> setpoint = remote.Read<Value::setpoint>();
//   ResultStatus status = remote.Write<Value::setpoint>(300);
//
// The map is a description or the shared form of a binding; both give the same placements.


template<typename Map, typename Client>
struct ModbusRemote {
	static_assert(DescribedRegisterMap<Map>, "RegisterMap: a Modbus remote needs a described map, a description or a binding");

	using Description = typename Map::Description;

	template<auto Id>
	using TypeOf = typename Description::template TypeOf<Id>;


private:
	Client& client;


public:
	explicit ModbusRemote(Client& clientRef) : client(clientRef) {
	}


	// The value with the id, read from its placement. The value's registers or bits are read in one request. A write-only value does not compile.
	template<auto Id>
	Result<TypeOf<Id>> Read() {
		using Value = TypeOf<Id>;
		constexpr typename Description::template EntryOf<Id> placement = Description::template Find<Id>();
		static_assert(placement.modbus.hasModbus, "RegisterMap: the value has no Modbus placement");
		static_assert(placement.access != RegisterAccess::Write, "RegisterMap: a write-only value cannot be read over Modbus");
		constexpr RegisterTable table = placement.modbus.table;
		constexpr uint16 address = static_cast<uint16>(placement.modbus.address);
		if constexpr (table == RegisterTable::Holding || table == RegisterTable::Input) {
			return ReadRegisters<Value, table>(address);
		} else {
			return ReadBits<Value, table>(address);
		}
	}


	// Writes the value with the id to its placement. A write to a read-only value or to an input or discrete table does not compile.
	template<auto Id>
	ResultStatus Write(TypeOf<Id> value) {
		using Value = TypeOf<Id>;
		constexpr typename Description::template EntryOf<Id> placement = Description::template Find<Id>();
		static_assert(placement.modbus.hasModbus, "RegisterMap: the value has no Modbus placement");
		static_assert(placement.access != RegisterAccess::Read, "RegisterMap: a read-only value cannot be written over Modbus");
		static_assert(placement.modbus.table == RegisterTable::Holding || placement.modbus.table == RegisterTable::Coil, "RegisterMap: a read-only Modbus table cannot be written");
		constexpr RegisterTable table = placement.modbus.table;
		constexpr uint16 address = static_cast<uint16>(placement.modbus.address);
		if constexpr (table == RegisterTable::Holding) {
			return WriteRegisters<Value>(value, address);
		} else {
			return WriteBits<Value>(value, address);
		}
	}


private:
	// The value of its words, which hold its bytes big-endian: the stream the server sends for the same registers.
	template<typename Value, std::size_t Count>
	static Value FromWords(const std::array<uint16, Count>& words) {
		std::array<uint8, 2 * Count> bytes{};
		for (std::size_t index = 0; index < Count; index++) {
			PduPutU16(bytes, 2 * index, words[index]);
		}
		return FromBytes<ByteOrder::big, Value>(bytes);
	}


	// Reads the registers of a value from a holding or input table, and decodes them.
	template<typename Value, RegisterTable Table>
	Result<Value> ReadRegisters(uint16 address) {
		constexpr std::size_t count = RegisterMapAddressCount<Value>(Table);
		static_assert(sizeof(Value) == 2 * count, "RegisterMap: a register value must fill whole 16-bit registers");
		std::array<uint16, count> words{};
		ModbusResult result = Table == RegisterTable::Holding ? client.ReadHoldingRegisters(address, words) : client.ReadInputRegisters(address, words);
		if (result.status != ResultStatus::ok) {
			return result.status;
		}
		return FromWords<Value>(words);
	}


	// Reads the coils or discrete inputs of a value, and returns them as the bool or the array of bools the value is.
	template<typename Value, RegisterTable Table>
	Result<Value> ReadBits(uint16 address) {
		static_assert(std::is_same_v<typename RegisterMapShape<Value>::Element, bool>, "RegisterMap: a coil or discrete value is a bool or an array of bool");
		constexpr std::size_t count = RegisterMapAddressCount<Value>(Table);
		std::array<bool, count> bits{};
		ModbusResult result = Table == RegisterTable::Coil ? client.ReadCoils(address, bits) : client.ReadDiscreteInputs(address, bits);
		if (result.status != ResultStatus::ok) {
			return result.status;
		}
		if constexpr (RegisterMapShape<Value>::isArray) {
			return bits;
		} else {
			return bits[0];
		}
	}


	// Encodes a value big-endian and writes its registers: one register with a single write, more with a multiple write.
	template<typename Value>
	ResultStatus WriteRegisters(Value value, uint16 address) {
		constexpr std::size_t count = RegisterMapAddressCount<Value>(RegisterTable::Holding);
		static_assert(sizeof(Value) == 2 * count, "RegisterMap: a register value must fill whole 16-bit registers");
		std::array<uint8, sizeof(Value)> bytes = ToBytes<ByteOrder::big>(value);
		std::array<uint16, count> words{};
		for (std::size_t index = 0; index < count; index++) {
			words[index] = PduGetU16(bytes, 2 * index);
		}
		if constexpr (count == 1) {
			return client.WriteSingleRegister(address, words[0]).status;
		} else {
			return client.WriteMultipleRegisters(address, words).status;
		}
	}


	// Writes a bool with a single coil write, and an array of bools with a multiple coil write.
	template<typename Value>
	ResultStatus WriteBits(Value value, uint16 address) {
		static_assert(std::is_same_v<typename RegisterMapShape<Value>::Element, bool>, "RegisterMap: a coil value is a bool or an array of bool");
		if constexpr (RegisterMapShape<Value>::isArray) {
			return client.WriteMultipleCoils(address, std::span<const bool>(value)).status;
		} else {
			return client.WriteSingleCoil(address, value).status;
		}
	}
};
