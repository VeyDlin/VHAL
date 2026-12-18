#pragma once
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>


// The I2C remote: reads and writes the values of a described map over an I2C bus, by the I2C placement each value has in the
// description. The bus is an I2cRegisterBus over an adapter; each read or write is one ReadRegs or WriteRegs of the value's registers,
// at the device address and the placement's address. A value without an I2C placement does not compile, and so does a read of a
// write-only value or a write of a read-only one. The remote stores no source: it holds only the bus reference and the device address.
//
//   using Bus = I2cRegisterBus<I2cAdapterG4>;
//
//   Bus bus(port);
//   I2cRegisterRemote<MotorDescription, Bus> remote(bus, 0x2A);
//   Result<uint16> setpoint = remote.Read<Value::setpoint>();
//   ResultStatus status = remote.Write<Value::setpoint>(300);
//
// The map is a description or the shared form of a binding; both give the same placements. AddressWidth is the register pointer's
// size on the wire, 1 or 2 bytes, and must match the view that serves the device. The values are in Order, as the view reads them.
// A write is fire-and-forget on I2C: the bus reports ok once the bytes are sent, so a master that needs to know the slave took a value
// reads it back.


template<typename Map, typename Bus, ByteOrder Order = ByteOrder::big, uint8 AddressWidth = 1>
struct I2cRegisterRemote {
	static_assert(DescribedRegisterMap<Map>, "RegisterMap: an I2C remote needs a described map, a description or a binding");
	static_assert(AddressWidth == 1 || AddressWidth == 2, "I2cRegisterRemote: AddressWidth is 1 or 2");

	using Description = typename Map::Description;

	template<auto Id>
	using TypeOf = typename Description::template TypeOf<Id>;


private:
	Bus& bus;
	uint8 deviceAddress;


public:
	I2cRegisterRemote(Bus& busRef, uint8 device) : bus(busRef), deviceAddress(device) {
	}


	// The value with the id, read from its placement. The value's bytes are read in one transaction. A write-only value does not compile.
	template<auto Id>
	Result<TypeOf<Id>> Read() {
		using Value = TypeOf<Id>;
		constexpr typename Description::template EntryOf<Id> placement = Description::template Find<Id>();
		static_assert(placement.i2c.hasI2c, "RegisterMap: the value has no I2C placement");
		static_assert(placement.access != RegisterAccess::Write, "RegisterMap: a write-only value cannot be read over I2C");
		static_assert(
			AddressWidth == 2 || placement.i2c.address + sizeof(Value) - 1 <= 0xFFU,
			"I2cRegisterView: with a one-byte address every placement and value end must stay at or below 0xFF");
		RegisterRef where = Where(static_cast<uint16>(placement.i2c.address));
		std::array<uint8, sizeof(Value)> bytes{};
		ResultStatus status = bus.ReadRegs(where, bytes);
		if (status != ResultStatus::ok) {
			return status;
		}
		return FromBytes<Order, Value>(bytes);
	}


	// Writes the value with the id to its placement, in one transaction. A write to a read-only value does not compile.
	template<auto Id>
	ResultStatus Write(TypeOf<Id> value) {
		using Value = TypeOf<Id>;
		constexpr typename Description::template EntryOf<Id> placement = Description::template Find<Id>();
		static_assert(placement.i2c.hasI2c, "RegisterMap: the value has no I2C placement");
		static_assert(placement.access != RegisterAccess::Read, "RegisterMap: a read-only value cannot be written over I2C");
		static_assert(
			AddressWidth == 2 || placement.i2c.address + sizeof(Value) - 1 <= 0xFFU,
			"I2cRegisterView: with a one-byte address every placement and value end must stay at or below 0xFF");
		RegisterRef where = Where(static_cast<uint16>(placement.i2c.address));
		std::array<uint8, sizeof(Value)> bytes = ToBytes<Order>(value);
		return bus.WriteRegs(where, bytes);
	}


private:
	// The register of this device at the address, with the pointer width of the remote. The table is ignored by I2C.
	RegisterRef Where(uint16 address) const {
		return RegisterRef{ deviceAddress, address, AddressWidth, RegisterTable::Holding };
	}
};
