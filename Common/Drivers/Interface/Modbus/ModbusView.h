#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapList.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <utility>


// The Modbus projection of a bound map. Each request is served by register address, over the big-endian byte stream of the
// registers: register r of a request is bytes 2r and 2r+1 of the stream, so an entry of N registers at address a occupies the
// stream from byte 2a to byte 2a+2N-1, most significant byte first.
//
//   using Map = RegisterMap<+[] {
//       return RegisterMapBuilder()
//           .Entry<Value::setpoint>(Variable(&setpoint)).Modbus(RegisterTable::Holding, 0x0010);
//   }>;
//
//   using View = ModbusView<Map>;
//
//   std::array<uint8, 2> bytes{};
//   ResultStatus status = View::ReadBytes(RegisterTable::Holding, 0x0010, 2, bytes);
//
// The request is checked before anything is written. A write covers each register of the request, and a scalar entry must lie
// inside the request, so a write of part of a scalar is badAddress. An array entry may be written in part.


// One Modbus placement of a bound map entry: its table, first register and register count. An entry without a placement has
// hasModbus false and is never found.
struct ModbusViewSlot {
	RegisterTable table;
	bool hasModbus;
	bool allowsPartial;
	std::size_t address;
	std::size_t count;
};


// The slot of one merged entry of a bound map.
template<typename Entry>
constexpr ModbusViewSlot ModbusViewSlotOf(const Entry& entry) {
	using Value = typename Entry::Value;
	return ModbusViewSlot{
		entry.table,
		entry.hasModbus,
		RegisterMapShape<Value>::isArray,
		entry.address,
		entry.hasModbus ? RegisterMapAddressCount<Value>(entry.table) : 0
	};
}


// The slots of all merged entries of a bound map, in declaration order.
template<typename Bound, std::size_t... Indexes>
constexpr std::array<ModbusViewSlot, sizeof...(Indexes)> ModbusViewSlotsOf(std::index_sequence<Indexes...>) {
	return std::array<ModbusViewSlot, sizeof...(Indexes)>{
		ModbusViewSlotOf(RegisterMapNth<Indexes, typename Bound::Merged::ListType>::Of(Bound::bound.list))...
	};
}


template<typename Bound>
struct ModbusView {
	static_assert(BoundRegisterMap<Bound>, "RegisterMap: the view needs a bound map (a RegisterMapBinding with a source for every value), not a description");

	using ListType = typename Bound::Merged::ListType;

	static constexpr std::size_t entryCount = Bound::count;
	static constexpr std::size_t wordLimit = 125;


private:
	static constexpr std::array<ModbusViewSlot, entryCount> slots = ModbusViewSlotsOf<Bound>(std::make_index_sequence<entryCount>{});


public:
	// Reads byteCount bytes (an even count) of the register stream from address into out, which holds at least byteCount bytes. Each
	// entry the request covers is read once, and a part of it is copied. A register with no entry gives badAddress.
	static ResultStatus ReadBytes(RegisterTable table, uint16 address, std::size_t byteCount, std::span<uint8> out) {
		if (byteCount % 2 != 0 || out.size() < byteCount) {
			return ResultStatus::invalidParameter;
		}

		std::size_t start = address;
		std::size_t registers = byteCount / 2;
		ResultStatus status = Cover(table, start, registers, false);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			std::size_t byteOffset = 2 * (first - entry.address);
			std::size_t outOffset = 2 * (first - start);
			return RegisterMapReadEntry<ByteOrder::big>(entry, entry.source, byteOffset, out.subspan(outOffset, 2 * (last - first)));
		});
	}


	// Writes bytes (an even count) of the register stream to address. Only the holding table is writable. The whole request is
	// checked first: every register has an entry, the request does not wrap past 0xFFFF, each scalar entry lies inside it, and each
	// value passes its check. Then the values are written. A set function that fails stops the write pass and returns error.
	static ResultStatus WriteBytes(RegisterTable table, uint16 address, std::span<const uint8> bytes) {
		if (bytes.size() % 2 != 0) {
			return ResultStatus::invalidParameter;
		}
		if (table != RegisterTable::Holding) {
			return ResultStatus::accessError;
		}

		std::size_t start = address;
		std::size_t registers = bytes.size() / 2;
		ResultStatus status = Cover(table, start, registers, true);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			std::size_t byteOffset = 2 * (first - entry.address);
			std::size_t partOffset = 2 * (first - start);
			return RegisterMapCheckOnly<ByteOrder::big>(entry, entry.source, byteOffset, bytes.subspan(partOffset, 2 * (last - first)));
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			std::size_t byteOffset = 2 * (first - entry.address);
			std::size_t partOffset = 2 * (first - start);
			return RegisterMapApplyWrite<ByteOrder::big>(entry, entry.source, byteOffset, bytes.subspan(partOffset, 2 * (last - first)));
		});
		return status == ResultStatus::ok ? ResultStatus::ok : ResultStatus::error;
	}


	// Word form of ReadBytes: out receives the registers of the request, most significant byte first. At most wordLimit words
	// (a 250-byte buffer on the stack); a longer request is invalidParameter.
	static ResultStatus ReadWords(RegisterTable table, uint16 address, std::span<uint16> out) {
		if (out.size() > wordLimit) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 2 * wordLimit> bytes{};
		std::span<uint8> part(bytes.data(), 2 * out.size());
		ResultStatus status = ReadBytes(table, address, 2 * out.size(), part);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < out.size(); index++) {
			out[index] = static_cast<uint16>((part[2 * index] << 8) | part[2 * index + 1]);
		}
		return ResultStatus::ok;
	}


	// Word form of WriteBytes: values are the registers of the request. At most wordLimit words; a longer request is invalidParameter.
	static ResultStatus WriteWords(RegisterTable table, uint16 address, std::span<const uint16> values) {
		if (values.size() > wordLimit) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 2 * wordLimit> bytes{};
		for (std::size_t index = 0; index < values.size(); index++) {
			bytes[2 * index] = static_cast<uint8>(values[index] >> 8);
			bytes[2 * index + 1] = static_cast<uint8>(values[index] & 0xFF);
		}
		return WriteBytes(table, address, std::span<const uint8>(bytes.data(), 2 * values.size()));
	}


private:
	// The index of the slot that holds position in the table, or entryCount when none does.
	static std::size_t FindSlot(RegisterTable table, std::size_t position) {
		for (std::size_t index = 0; index < entryCount; index++) {
			const ModbusViewSlot& slot = slots[index];
			if (slot.hasModbus && slot.table == table && slot.address <= position && position < slot.address + slot.count) {
				return index;
			}
		}
		return entryCount;
	}


	// Checks that each register of the request has an entry. With whole set, each scalar entry the request reaches must lie inside it.
	static ResultStatus Cover(RegisterTable table, std::size_t address, std::size_t registers, bool whole) {
		std::size_t end = address + registers;
		if (end > 0x10000) {
			return ResultStatus::badAddress;
		}

		std::size_t position = address;
		while (position < end) {
			std::size_t index = FindSlot(table, position);
			if (index == entryCount) {
				return ResultStatus::badAddress;
			}

			const ModbusViewSlot& slot = slots[index];
			if (whole && !slot.allowsPartial && (slot.address < address || slot.address + slot.count > end)) {
				return ResultStatus::badAddress;
			}
			position = slot.address + slot.count;
		}
		return ResultStatus::ok;
	}


	// Calls operation(entry, first, last) for each entry the request covers, in address order. first and last are the registers of
	// the request inside the entry.
	template<typename Operation>
	static ResultStatus Walk(RegisterTable table, std::size_t address, std::size_t registers, Operation operation) {
		std::size_t end = address + registers;
		std::size_t position = address;
		while (position < end) {
			std::size_t index = FindSlot(table, position);
			const ModbusViewSlot& slot = slots[index];
			std::size_t last = slot.address + slot.count < end ? slot.address + slot.count : end;

			ResultStatus status = Dispatch(index, [&](const auto& entry) {
				return operation(entry, position, last);
			});
			if (status != ResultStatus::ok) {
				return status;
			}
			position = last;
		}
		return ResultStatus::ok;
	}


	template<typename Visitor>
	static ResultStatus Dispatch(std::size_t index, Visitor visitor) {
		return DispatchAt(index, visitor, std::make_index_sequence<entryCount>{});
	}


	// Calls the visitor with the merged entry at index. The entries are reached by one fold over the index sequence, not by recursion.
	template<typename Visitor, std::size_t... Indexes>
	static ResultStatus DispatchAt(std::size_t index, Visitor& visitor, std::index_sequence<Indexes...>) {
		ResultStatus status = ResultStatus::badAddress;
		((index == Indexes ? (status = visitor(RegisterMapNth<Indexes, ListType>::Of(Bound::bound.list)), true) : false) || ...);
		return status;
	}
};
