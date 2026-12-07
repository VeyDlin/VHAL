#pragma once
#include <Protocols/Modbus/PDU/PduCommon.h>
#include <Protocols/Modbus/PDU/ReadHoldingRegisters.h>
#include <Protocols/Modbus/PDU/WriteMultipleRegisters.h>
#include <Utilities/CompileTime/FlatList.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterMapAccess.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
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
	bool atomic;
	std::size_t address;
	std::size_t count;
};


// The slot of one merged entry of a bound map.
template<typename Entry>
constexpr ModbusViewSlot ModbusViewSlotOf(const Entry& entry) {
	using Value = typename Entry::Value;
	return ModbusViewSlot{
		entry.modbus.table,
		entry.modbus.hasModbus,
		RegisterMapShape<Value>::isArray,
		entry.modbus.hasModbus && Entry::AtomicStep::isAtomic,
		entry.modbus.address,
		entry.modbus.hasModbus ? RegisterMapAddressCount<Value>(entry.modbus.table) : 0
	};
}


// The slots of all merged entries of a bound map, in declaration order.
template<typename Bound, std::size_t... Indexes>
constexpr std::array<ModbusViewSlot, sizeof...(Indexes)> ModbusViewSlotsOf(std::index_sequence<Indexes...>) {
	return std::array<ModbusViewSlot, sizeof...(Indexes)>{
		ModbusViewSlotOf(FlatNth<Indexes, typename Bound::Merged::ListType>::Of(Bound::bound.list))...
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


// The key of an unplaced slot: the largest key, so an unplaced slot sorts last.
constexpr uint32 ModbusViewUnplacedKey = 0xFFFFFFFFU;


// The key of a slot in the sorted order: its table, then its address, in 24 bits. An unplaced slot has the largest key, so it sorts last.
constexpr uint32 ModbusViewKeyOf(const ModbusViewSlot& slot) {
	return slot.hasModbus ? ((static_cast<uint32>(slot.table) << 16) | static_cast<uint32>(slot.address)) : ModbusViewUnplacedKey;
}


// The indexes of the slots in the order of their keys: the placed slots by table, then address, and the unplaced ones last. The index
// type is the one of the lookup: one byte for up to 255 slots.
template<typename IndexType, std::size_t Size>
constexpr std::array<IndexType, Size> ModbusViewSortedOf(const std::array<ModbusViewSlot, Size>& slots) {
	return FlatSortedOrder<IndexType, Size>([&slots](IndexType index) {
		return ModbusViewKeyOf(slots[index]);
	});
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


// True when a placed entry is Atomic(). A map without one compiles its write to the two passes alone (ModbusView::WritePasses).
template<std::size_t Size>
constexpr bool ModbusViewAnyAtomic(const std::array<ModbusViewSlot, Size>& slots) {
	for (std::size_t index = 0; index < Size; index++) {
		if (slots[index].atomic) {
			return true;
		}
	}
	return false;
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
	static constexpr std::array<ModbusViewSlot, entryCount> slots = ModbusViewSlotsOf<Bound>(std::make_index_sequence<entryCount>{});
	static constexpr bool checked = ModbusViewCheck(slots);
	static constexpr bool hasAtomic = ModbusViewAnyAtomic(slots);


private:
	static constexpr std::size_t wordLimit = ReadHoldingRegistersPdu::MaxQuantity;
	static constexpr std::size_t writeWordLimit = WriteMultipleRegistersPdu::MaxQuantity;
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
			return RegisterMapReadEntry<ByteOrder::big>(entry, byteOffset, out.subspan(outOffset, 2 * (last - first)));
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
		if (bytes.empty()) {
			return ResultStatus::badAddress;
		}

		std::size_t start = address;
		std::size_t registers = bytes.size() / 2;
		ResultStatus status = Cover(table, start, registers, true);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The checks and the stores of the request, in the passes of WritePasses. Each part of the request is checked and stored once.
		return WritePasses(table, start, registers, [&](const auto& entry, std::size_t first, std::size_t last, auto applyTag) {
			std::size_t byteOffset = 2 * (first - entry.modbus.address);
			std::size_t partOffset = 2 * (first - start);
			std::span<const uint8> part = bytes.subspan(partOffset, 2 * (last - first));
			if constexpr (decltype(applyTag)::value) {
				return RegisterMapStoreEntry<ByteOrder::big>(entry, byteOffset, part);
			} else {
				return RegisterMapCheckOnly<ByteOrder::big>(entry, entry.source, byteOffset, part);
			}
		});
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
		Value value{};
		ResultStatus read = RegisterMapAtomically(entry, [&entry, &value] {
			return RegisterMapSourceRead(entry.source, value);
		});
		if (read != ResultStatus::ok) {
			return read;
		}
		for (std::size_t position = first; position < last; position++) {
			set(position, ModbusViewBitOf(value, position - entry.modbus.address));
		}
		return ResultStatus::ok;
	}


	// The checks (apply false) or the set function (apply true) of the bits of an entry from first to last. bit(position) gives each new
	// bit. A whole array is not read. A part of one is merged with the value: the check pass with the snapshot, the write pass with the
	// live value, and the check runs once.
	template<bool apply, typename Entry, typename Bit>
	static ResultStatus BitsOf(const Entry& entry, std::size_t first, std::size_t last, Bit bit) {
		using Value = typename Entry::Value;
		if (!RegisterMapCanWrite(entry) || !Entry::Source::kWritable) {
			return ResultStatus::accessError;
		}

		// The live read, the merge and the store of a Variable part share one short section. A computed part takes none. Only an array
		// has a part: a scalar is whole, so its merge is not built.
		RegisterMapSection live;
		Value merged{};
		if constexpr (RegisterMapShape<Value>::isArray) {
			bool part = first != entry.modbus.address || last - first != RegisterMapShape<Value>::count;
			if constexpr (apply && !Entry::AtomicStep::isAtomic && !Entry::Source::kWritesThroughFunction) {
				if (part) {
					live.Open();
				}
			}
			if (part) {
				ResultStatus read = RegisterMapSourceRead(entry.source, merged);
				if (read != ResultStatus::ok) {
					return read;
				}
			}
		}
		for (std::size_t position = first; position < last; position++) {
			ModbusViewSetBit(merged, position - entry.modbus.address, bit(position));
		}
		if constexpr (apply) {
			return RegisterMapWritePassStatus(entry.source.Set(merged));
		} else {
			if (!RegisterMapValueInRange(entry, merged) || !entry.source.Accepts(merged)) {
				return ResultStatus::invalidData;
			}
			return ResultStatus::ok;
		}
	}


	// The write of quantity bits from address: the checks over the whole request, then the set functions. The first and the last
	// entry can be a part; each part is merged with its live value in the write pass, as WriteBytes does.
	template<typename Bit>
	static ResultStatus WriteBitsWith(RegisterTable table, uint16 address, std::size_t quantity, Bit bit) {
		if (table != RegisterTable::Coil) {
			return ResultStatus::accessError;
		}
		if (quantity == 0) {
			return ResultStatus::badAddress;
		}

		std::size_t start = address;
		ResultStatus status = Cover(table, start, quantity, true);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WritePasses(table, start, quantity, [&](const auto& entry, std::size_t first, std::size_t last, auto applyTag) {
			if constexpr (decltype(applyTag)::value) {
				return BitsOf<true>(entry, first, last, bit);
			} else {
				return BitsOf<false>(entry, first, last, bit);
			}
		});
	}


	// The passes of a write of a request. A map with no placed Atomic() entry has two passes, the checks and then the stores, and no
	// section. Otherwise there are four, in this order: the checks of the plain entries, with no section; the checks of the Atomic()
	// entries, which open one section; the stores of the Atomic() entries, in that section; then the stores of the plain entries, with
	// no section. A failing check writes nothing. operation(entry, first, last, applyTag) checks the entry's part (applyTag false) or
	// stores it (applyTag true, a std::bool_constant).
	template<typename Operation>
	static _AInline ResultStatus WritePasses(RegisterTable table, std::size_t address, std::size_t registers, Operation operation) {
		if constexpr (!hasAtomic) {
			ResultStatus status = Walk(table, address, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
				return operation(entry, first, last, std::false_type{});
			});
			if (status != ResultStatus::ok) {
				return status;
			}
			return Walk(table, address, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
				return operation(entry, first, last, std::true_type{});
			});
		} else {
			RegisterMapSection section;
			ResultStatus status = WritePass<false, false>(table, address, registers, nullptr, operation);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = WritePass<true, false>(table, address, registers, &section, operation);
			if (status != ResultStatus::ok) {
				section.Close();
				return status;
			}

			status = WritePass<true, true>(table, address, registers, &section, operation);
			section.Close();
			if (status != ResultStatus::ok) {
				return status;
			}

			return WritePass<false, true>(table, address, registers, nullptr, operation);
		}
	}


	// One pass over the entries of the request whose Atomic() flag is atomic, with apply fixed by the template. The first Atomic()
	// entry of an atomic pass opens section, which stays open until WritePasses closes it.
	template<bool atomic, bool apply, typename Operation>
	static ResultStatus WritePass(RegisterTable table, std::size_t address, std::size_t registers, RegisterMapSection* section, Operation operation) {
		return Walk(table, address, registers, [&](const auto& entry, std::size_t first, std::size_t last) {
			using Entry = std::remove_cvref_t<decltype(entry)>;
			if constexpr (Entry::AtomicStep::isAtomic != atomic) {
				return ResultStatus::ok;
			} else {
				if constexpr (atomic) {
					section->Open();
				}
				return operation(entry, first, last, std::bool_constant<apply>{});
			}
		});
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
		if (end > ModbusAddressCount) {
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
	// the request inside the entry. The request must have been covered by Cover, so the cursor's slot holds each position of the request
	// in turn. The entry is reached by a fold over the index sequence.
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
		((index == Indexes ? (status = visitor(FlatNth<Indexes, ListType>::Of(Bound::bound.list)), true) : false) || ...);
		return status;
	}
};
