#pragma once
#include <Drivers/Interface/Modbus/PDU/PduCommon.h>
#include <Drivers/Interface/Modbus/PDU/ReadHoldingRegisters.h>
#include <Drivers/Interface/Modbus/PDU/WriteMultipleRegisters.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterMapList.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>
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
	std::size_t valueBytes;
};


// The slot of one merged entry of a bound map.
template<typename Entry>
constexpr ModbusViewSlot ModbusViewSlotOf(const Entry& entry) {
	using Value = typename Entry::Value;
	return ModbusViewSlot{
		entry.modbus.table,
		entry.modbus.hasModbus,
		RegisterMapShape<Value>::isArray,
		entry.modbus.address,
		entry.modbus.hasModbus ? RegisterMapAddressCount<Value>(entry.modbus.table) : 0,
		sizeof(Value)
	};
}


// The slots of all merged entries of a bound map, in declaration order.
template<typename Bound, std::size_t... Indexes>
constexpr std::array<ModbusViewSlot, sizeof...(Indexes)> ModbusViewSlotsOf(std::index_sequence<Indexes...>) {
	return std::array<ModbusViewSlot, sizeof...(Indexes)>{
		ModbusViewSlotOf(RegisterMapNth<Indexes, typename Bound::Merged::ListType>::Of(Bound::bound.list))...
	};
}


// The overlap check: two placed entries of one table may not share a Modbus address.
template<std::size_t Size>
constexpr bool ModbusViewCheck(const std::array<ModbusViewSlot, Size>& slots) {
	for (std::size_t first = 0; first < Size; first++) {
		for (std::size_t second = first + 1; second < Size; second++) {
			const ModbusViewSlot& left = slots[first];
			const ModbusViewSlot& right = slots[second];
			bool overlap = left.hasModbus && right.hasModbus && left.table == right.table && left.address < right.address + right.count && right.address < left.address + left.count;
			Require<"RegisterMap: two view entries overlap in the same table at one Modbus address">(!overlap);
		}
	}
	return true;
}


// The size in bytes of the largest value of the slots. A write request has at most two parts, the first and the last entry, so the
// merged bytes of its parts take two of these.
template<std::size_t Size>
constexpr std::size_t ModbusViewLargest(const std::array<ModbusViewSlot, Size>& slots) {
	std::size_t largest = 0;
	for (std::size_t index = 0; index < Size; index++) {
		largest = slots[index].valueBytes > largest ? slots[index].valueBytes : largest;
	}
	return largest;
}


// The key of a slot in the sorted order: its table, then its address, in 24 bits. An unplaced slot has the largest key, so it sorts last.
constexpr uint32 ModbusViewKeyOf(const ModbusViewSlot& slot) {
	return slot.hasModbus ? ((static_cast<uint32>(slot.table) << 16) | static_cast<uint32>(slot.address)) : 0xFFFFFFFFU;
}


// The indexes of the slots in the order of their keys: the placed slots by table, then address, and the unplaced ones last. The index
// type is the one of the lookup: one byte for up to 255 slots.
template<typename IndexType, std::size_t Size>
constexpr std::array<IndexType, Size> ModbusViewSortedOf(const std::array<ModbusViewSlot, Size>& slots) {
	std::array<IndexType, Size> order{};
	for (std::size_t index = 0; index < Size; index++) {
		order[index] = static_cast<IndexType>(index);
	}
	for (std::size_t index = 1; index < Size; index++) {
		std::size_t position = index;
		while (position > 0 && ModbusViewKeyOf(slots[order[position - 1]]) > ModbusViewKeyOf(slots[order[position]])) {
			IndexType held = order[position - 1];
			order[position - 1] = order[position];
			order[position] = held;
			position--;
		}
	}
	return order;
}


// The number of placed slots. They are the first of the sorted order.
template<std::size_t Size>
constexpr std::size_t ModbusViewPlacedOf(const std::array<ModbusViewSlot, Size>& slots) {
	std::size_t placed = 0;
	for (std::size_t index = 0; index < Size; index++) {
		placed += slots[index].hasModbus ? 1 : 0;
	}
	return placed;
}


// The bit at index of a value: an element of an array, or the scalar itself. A coil or discrete table holds bool values only (the
// description checks it), so the bit walk reaches a non-bool array only in a branch that is never taken; that branch has no subscript.
template<typename Value>
constexpr bool ModbusViewBitOf(const Value& value, [[maybe_unused]] std::size_t index) {
	if constexpr (RegisterMapShape<Value>::isArray) {
		if constexpr (std::is_same_v<typename RegisterMapShape<Value>::Element, bool>) {
			return value[index];
		} else {
			return false;
		}
	} else {
		return value;
	}
}


// Sets the bit at index of a value: an element of an array, or the scalar itself. See ModbusViewBitOf for a non-bool array.
template<typename Value>
constexpr void ModbusViewSetBit(Value& value, [[maybe_unused]] std::size_t index, bool bit) {
	if constexpr (RegisterMapShape<Value>::isArray) {
		if constexpr (std::is_same_v<typename RegisterMapShape<Value>::Element, bool>) {
			value[index] = bit;
		}
	} else {
		value = bit;
	}
}


template<typename Bound>
struct ModbusView {
	static_assert(BoundRegisterMap<Bound>, "RegisterMap: the view needs a bound map (a RegisterMapBinding with a source for every value), not a description");

	using ListType = typename Bound::Merged::ListType;

	static constexpr std::size_t entryCount = Bound::count;
	static constexpr std::size_t slotCount = entryCount;
	static constexpr std::size_t wordLimit = ReadHoldingRegistersPdu::MaxQuantity;
	static constexpr std::size_t writeWordLimit = WriteMultipleRegistersPdu::MaxQuantity;
	static constexpr std::array<ModbusViewSlot, entryCount> slots = ModbusViewSlotsOf<Bound>(std::make_index_sequence<entryCount>{});
	static constexpr bool checked = ModbusViewCheck(slots);
	static constexpr std::size_t largestValue = ModbusViewLargest(slots);
	static constexpr std::array<RegisterMapIndexOf<entryCount>, entryCount> sorted = ModbusViewSortedOf<RegisterMapIndexOf<entryCount>>(slots);
	static constexpr std::size_t placedCount = ModbusViewPlacedOf(slots);


public:
	// Reads byteCount bytes (an even count) of the register stream from address into out, which holds at least byteCount bytes. Each
	// entry the request covers is read once, and a part of it is copied. A register with no entry gives badAddress. Only the holding and
	// input tables are read; a coil or discrete table is notSupported.
	static ResultStatus ReadBytes(RegisterTable table, uint16 address, std::size_t byteCount, std::span<uint8> out) {
		if (byteCount % 2 != 0 || out.size() < byteCount) {
			return ResultStatus::invalidParameter;
		}
		if (table != RegisterTable::Holding && table != RegisterTable::Input) {
			return ResultStatus::notSupported;
		}

		std::size_t start = address;
		std::size_t registers = byteCount / 2;
		ResultStatus status = Cover(table, start, registers, false);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			std::size_t byteOffset = 2 * (first - entry.modbus.address);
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

		// Only the first and the last entry of the request can be a part. The check pass keeps the merged bytes of a part: the first
		// part at 0, the last at largestValue. The write pass stores them, and reads no source.
		std::array<uint8, 2 * largestValue> kept{};
		status = Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			std::size_t byteOffset = 2 * (first - entry.modbus.address);
			std::size_t partOffset = 2 * (first - start);
			std::span<uint8> part = std::span<uint8>(kept).subspan(first == start ? 0 : largestValue);
			return RegisterMapCheckKeep<ByteOrder::big>(entry, entry.source, byteOffset, bytes.subspan(partOffset, 2 * (last - first)), part);
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Walk(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			using Value = typename std::remove_cvref_t<decltype(entry)>::Value;
			std::size_t byteOffset = 2 * (first - entry.modbus.address);
			std::size_t partOffset = 2 * (first - start);
			std::span<const uint8> part = std::span<const uint8>(kept).subspan(first == start ? 0 : largestValue);
			return RegisterMapStoreKept<ByteOrder::big, Value>(entry.source, byteOffset, bytes.subspan(partOffset, 2 * (last - first)), part);
		});
		return status == ResultStatus::ok ? ResultStatus::ok : ResultStatus::error;
	}


	// Word form of ReadBytes: out receives the registers of the request, most significant byte first. At most wordLimit words
	// (a 250-byte buffer on the stack); a longer request is invalidParameter.
	static ResultStatus ReadWords(RegisterTable table, uint16 address, std::span<uint16> out) {
		if (out.size() > wordLimit) {
			return ResultStatus::invalidParameter;
		}
		if (table != RegisterTable::Holding && table != RegisterTable::Input) {
			return ResultStatus::notSupported;
		}

		std::array<uint8, 2 * wordLimit> bytes{};
		std::span<uint8> part(bytes.data(), 2 * out.size());
		ResultStatus status = ReadBytes(table, address, 2 * out.size(), part);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < out.size(); index++) {
			out[index] = PduGetU16(part, 2 * index);
		}
		return ResultStatus::ok;
	}


	// Word form of WriteBytes: values are the registers of the request. At most writeWordLimit words (the FC 10 limit); a longer request is
	// invalidParameter.
	static ResultStatus WriteWords(RegisterTable table, uint16 address, std::span<const uint16> values) {
		if (values.size() > writeWordLimit) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 2 * writeWordLimit> bytes{};
		for (std::size_t index = 0; index < values.size(); index++) {
			PduPutU16(bytes, 2 * index, values[index]);
		}
		return WriteBytes(table, address, std::span<const uint8>(bytes.data(), 2 * values.size()));
	}


	// Reads out.size() coils or discrete inputs from address, one bool each. A register table is notSupported.
	static ResultStatus ReadBits(RegisterTable table, uint16 address, std::span<bool> out) {
		if (table != RegisterTable::Coil && table != RegisterTable::Discrete) {
			return ResultStatus::notSupported;
		}

		std::size_t start = address;
		ResultStatus status = Cover(table, start, out.size(), false);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Walk(table, start, out.size(), [&](const auto& entry, std::size_t first, std::size_t last) {
			return ReadBitsOf(entry, first, last, [&](std::size_t position, bool bit) {
				out[position - start] = bit;
			});
		});
	}


	// Writes values to quantity coils from address, one bool each. Only the coil table is writable. The whole request is checked
	// before any write, as WriteBytes does.
	static ResultStatus WriteBits(RegisterTable table, uint16 address, std::span<const bool> values) {
		return WriteBitsWith(table, address, values.size(), [&](std::size_t position) {
			return values[position - address];
		});
	}


	// Packs quantity coils or discrete inputs from address into out, least significant bit first. out holds at least (quantity + 7) / 8
	// bytes, and its bytes are cleared first. Each entry is read once.
	static ResultStatus ReadPackedBits(RegisterTable table, uint16 address, std::size_t quantity, std::span<uint8> out) {
		if (table != RegisterTable::Coil && table != RegisterTable::Discrete) {
			return ResultStatus::notSupported;
		}
		std::size_t byteCount = (quantity + 7) / 8;
		if (out.size() < byteCount) {
			return ResultStatus::invalidParameter;
		}

		std::size_t start = address;
		ResultStatus status = Cover(table, start, quantity, false);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < byteCount; index++) {
			out[index] = 0;
		}
		return Walk(table, start, quantity, [&](const auto& entry, std::size_t first, std::size_t last) {
			return ReadBitsOf(entry, first, last, [&](std::size_t position, bool bit) {
				std::size_t index = position - start;
				if (bit) {
					out[index / 8] = static_cast<uint8>(out[index / 8] | (1U << (index % 8)));
				}
			});
		});
	}


	// Writes quantity coils from address, from packed bits (least significant bit first). packed holds at least (quantity + 7) / 8 bytes.
	static ResultStatus WritePackedBits(RegisterTable table, uint16 address, std::size_t quantity, std::span<const uint8> packed) {
		if (packed.size() < (quantity + 7) / 8) {
			return ResultStatus::invalidParameter;
		}
		return WriteBitsWith(table, address, quantity, [&](std::size_t position) {
			std::size_t index = position - address;
			return ((packed[index / 8] >> (index % 8)) & 1U) != 0;
		});
	}


private:
	// Calls set(position, bit) for each coil position of an entry from first to last, in address order. The entry's value is read once.
	// A write-only entry is refused with accessError, before its source is read.
	template<typename Entry, typename Set>
	static ResultStatus ReadBitsOf(const Entry& entry, std::size_t first, std::size_t last, Set set) {
		using Value = typename Entry::Value;
		if (!RegisterMapCanRead(entry)) {
			return ResultStatus::accessError;
		}
		Value value = entry.source.Get();
		for (std::size_t position = first; position < last; position++) {
			set(position, ModbusViewBitOf(value, position - entry.modbus.address));
		}
		return ResultStatus::ok;
	}


	// The checks (apply false) or the checks and the set function (apply true) of the bits of an entry from first to last. bit(position)
	// gives each new bit. A whole array is not read; a part of one is read once for the merge.
	// The checks (apply false) or the set function (apply true) of the bits of an entry from first to last. bit(position) gives each new
	// bit. A whole array is not read; a part of one is merged once, in the check pass, and its merged bytes are kept for the write pass,
	// which stores them and runs no check.
	template<bool apply, typename Entry, typename Bit>
	static ResultStatus BitsOf(const Entry& entry, std::size_t first, std::size_t last, Bit bit, std::span<uint8> kept) {
		using Value = typename Entry::Value;
		if (!RegisterMapCanWrite(entry) || !Entry::Source::kWritable) {
			return ResultStatus::accessError;
		}

		bool part = false;
		Value merged{};
		if constexpr (RegisterMapShape<Value>::isArray) {
			part = first != entry.modbus.address || last - first != RegisterMapShape<Value>::count;
			if (part) {
				if constexpr (apply) {
					merged = FromBytes<ByteOrder::big, Value>(kept);
				} else {
					merged = entry.source.Get();
				}
			}
		}
		for (std::size_t position = first; position < last; position++) {
			ModbusViewSetBit(merged, position - entry.modbus.address, bit(position));
		}
		if constexpr (apply) {
			return entry.source.Set(merged);
		} else {
			if (!RegisterMapValueInRange(entry, merged) || !entry.source.Accepts(merged)) {
				return ResultStatus::invalidData;
			}
			if (part) {
				std::array<uint8, sizeof(Value)> packed = ToBytes<ByteOrder::big>(merged);
				for (std::size_t index = 0; index < sizeof(Value); index++) {
					kept[index] = packed[index];
				}
			}
			return ResultStatus::ok;
		}
	}


	// The write of quantity bits from address: the checks over the whole request, then the set functions. The first and the last
	// entry can be a part; their merged bytes are kept as WriteBytes keeps them.
	template<typename Bit>
	static ResultStatus WriteBitsWith(RegisterTable table, uint16 address, std::size_t quantity, Bit bit) {
		if (table != RegisterTable::Coil) {
			return ResultStatus::accessError;
		}

		std::size_t start = address;
		ResultStatus status = Cover(table, start, quantity, true);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::array<uint8, 2 * largestValue> kept{};
		status = Walk(table, start, quantity, [&](const auto& entry, std::size_t first, std::size_t last) {
			return BitsOf<false>(entry, first, last, bit, std::span<uint8>(kept).subspan(first == start ? 0 : largestValue));
		});
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Walk(table, start, quantity, [&](const auto& entry, std::size_t first, std::size_t last) {
			return BitsOf<true>(entry, first, last, bit, std::span<uint8>(kept).subspan(first == start ? 0 : largestValue));
		});
		return status == ResultStatus::ok ? ResultStatus::ok : ResultStatus::error;
	}


	// The cursor of the placed slot that holds position in the table: its place in the sorted order, or placedCount when none does. The
	// scan runs once per request, from Cover and from Walk. The covered positions of a request are consecutive, so the cursor then steps
	// forward, one slot at a time, and no position is searched again.
	static std::size_t FindSlot(RegisterTable table, std::size_t position) {
		for (std::size_t cursor = 0; cursor < placedCount; cursor++) {
			const ModbusViewSlot& slot = slots[sorted[cursor]];
			if (slot.table == table && slot.address <= position && position < slot.address + slot.count) {
				return cursor;
			}
		}
		return placedCount;
	}


	// Checks that each register of the request has an entry. With whole set, each scalar entry the request reaches must lie inside it.
	static ResultStatus Cover(RegisterTable table, std::size_t address, std::size_t registers, bool whole) {
		std::size_t end = address + registers;
		if (end > 0x10000) {
			return ResultStatus::badAddress;
		}

		std::size_t cursor = address < end ? FindSlot(table, address) : placedCount;
		std::size_t position = address;
		while (position < end) {
			if (cursor == placedCount) {
				return ResultStatus::badAddress;
			}

			// The first slot holds address; each later slot must start where the one before it ends, or the request has a gap.
			const ModbusViewSlot& slot = slots[sorted[cursor]];
			if (slot.table != table || slot.address > position) {
				return ResultStatus::badAddress;
			}
			if (whole && !slot.allowsPartial && (slot.address < address || slot.address + slot.count > end)) {
				return ResultStatus::badAddress;
			}
			position = slot.address + slot.count;
			cursor++;
		}
		return ResultStatus::ok;
	}


	// Calls operation(entry, first, last) for each entry the request covers, in address order. first and last are the registers of
	// the request inside the entry. The entry is reached by a fold over the index sequence.
	// The request must have been covered by Cover, so the cursor's slot holds each position of the request in turn.
	template<typename Operation>
	static ResultStatus Walk(RegisterTable table, std::size_t address, std::size_t registers, Operation operation) {
		std::size_t end = address + registers;
		std::size_t cursor = FindSlot(table, address);
		std::size_t position = address;
		while (position < end) {
			std::size_t index = sorted[cursor];
			const ModbusViewSlot& slot = slots[index];
			std::size_t last = slot.address + slot.count < end ? slot.address + slot.count : end;

			ResultStatus status = Dispatch(index, [&](const auto& entry) {
				return operation(entry, position, last);
			});
			if (status != ResultStatus::ok) {
				return status;
			}
			position = last;
			cursor++;
		}
		return ResultStatus::ok;
	}


	template<typename Visitor>
	static ResultStatus Dispatch(std::size_t index, Visitor visitor) {
		return DispatchAt(index, visitor, std::make_index_sequence<entryCount>{});
	}


	template<typename Visitor, std::size_t... Indexes>
	static ResultStatus DispatchAt(std::size_t index, Visitor& visitor, std::index_sequence<Indexes...>) {
		ResultStatus status = ResultStatus::badAddress;
		((index == Indexes ? (status = visitor(RegisterMapNth<Indexes, ListType>::Of(Bound::bound.list)), true) : false) || ...);
		return status;
	}


};
