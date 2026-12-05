#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/BitField.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterFailure.h>
#include <Utilities/Data/RegisterMap/RegisterSet.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <span>
#include <type_traits>


// What the image knows of one register: where its value sits in the image, its width, and the bus facts a read or write needs.
// The table of these is constexpr and lives in flash. The offset is one byte when the image is at most 255 bytes, and the
// read-back mask has the width of the widest register in the image.
template<typename Offset, typename Mask>
struct RegisterInfo {
	Offset offset;
	uint8 width;
	uint8 device;
	uint16 address;
	Mask readBackMask;
	uint8 table;
	uint8 flags;


	constexpr uint8 AddressWidth() const {
		return (flags & 0x01) != 0 ? 2 : 1;
	}


	constexpr ByteOrder Order() const {
		return (flags & 0x02) != 0 ? ByteOrder::little : ByteOrder::big;
	}


	constexpr RegisterAccess Access() const {
		return static_cast<RegisterAccess>((flags >> 2) & 0x03);
	}


	constexpr bool ReadClears() const {
		return (flags & 0x10) != 0;
	}


	constexpr bool CanRead() const {
		return Access() != RegisterAccess::Write;
	}


	constexpr bool CanWrite() const {
		return Access() != RegisterAccess::Read;
	}
};


// The type-erased view the script's interpreter sees. It hides the image's template parameters: readSlot fills a value in the
// register's wire byte order and returns its width, and writeRun stores a burst into an image run. buffer is the caller's scratch
// for a BurstRead that targets a span rather than an image run. A script with no image passes a view with the two functions null.
struct RegisterImageView {
	void* context = nullptr;
	uint8 (*readSlot)(void* context, uint8 slot, std::span<uint8> out) = nullptr;
	ResultStatus (*writeRun)(void* context, uint8 run, std::span<const uint8> bytes) = nullptr;
	std::span<uint8> buffer{};
};


// A RAM copy of a register set. Weights are stored in native byte order in one byte array, each at a constant offset, with the
// widest values first so there is no padding. The typed face reads and writes the values through the descriptors and bit fields.
// A field set that does not fit its field is outOfRange, as the project's setters return it. Load, Store and Verify are templates
// over the register bus: a driver that uses only Get and Set instantiates them nowhere and links no table.
template<auto... Regs>
class RegisterImage : public RegisterSet<Regs...> {
public:
	static constexpr std::size_t count = sizeof...(Regs);


private:
	static_assert(count > 0, "RegisterImage: an image needs at least one register");
	static_assert(count <= 255, "RegisterImage: the script slot and run indices are one byte, so 255 registers is the limit");

	static constexpr std::array<std::size_t, count> widths{ sizeof(typename decltype(Regs)::ValueType)... };
	static constexpr std::size_t bitmapBytes = (count + 7) / 8;


	static constexpr std::size_t TotalBytes() {
		std::size_t total = 0;
		for (std::size_t index = 0; index < count; index++) {
			total += widths[index];
		}
		return total;
	}


	static constexpr std::size_t MaxWidth() {
		std::size_t maximum = 0;
		for (std::size_t index = 0; index < count; index++) {
			if (widths[index] > maximum) {
				maximum = widths[index];
			}
		}
		return maximum;
	}


	static constexpr std::size_t byteCountValue = TotalBytes();
	static constexpr std::size_t maxWidth = MaxWidth();
	using Mask = std::conditional_t<(maxWidth <= 1), uint8,
		std::conditional_t<(maxWidth <= 2), uint16,
		std::conditional_t<(maxWidth <= 4), uint32, uint64>>>;
	using Offset = std::conditional_t<(byteCountValue <= 255), uint8, uint16>;
	using Info = RegisterInfo<Offset, Mask>;


	// The offsets put the widest values first and keep declaration order inside one width, so every offset is aligned and the
	// total is the sum of the widths.
	static constexpr std::array<std::size_t, count> MakeOffsets() {
		std::array<std::size_t, count> order{};
		for (std::size_t index = 0; index < count; index++) {
			order[index] = index;
		}

		for (std::size_t index = 1; index < count; index++) {
			std::size_t key = order[index];
			std::size_t position = index;
			while (position > 0 && widths[order[position - 1]] < widths[key]) {
				order[position] = order[position - 1];
				position--;
			}
			order[position] = key;
		}

		std::array<std::size_t, count> offsets{};
		std::size_t offset = 0;
		for (std::size_t index = 0; index < count; index++) {
			offsets[order[index]] = offset;
			offset += widths[order[index]];
		}
		return offsets;
	}


	static constexpr std::array<std::size_t, count> offsets = MakeOffsets();


	template<auto Reg>
	static constexpr uint32 KeyOf() {
		return (static_cast<uint32>(Reg.table) << 24) | (static_cast<uint32>(Reg.device) << 16) | static_cast<uint32>(Reg.address);
	}


	static constexpr std::array<uint32, count> keys{ KeyOf<Regs>()... };


	template<auto Reg>
	static constexpr std::size_t IndexOf() {
		constexpr uint32 key = KeyOf<Reg>();
		for (std::size_t index = 0; index < count; index++) {
			if (keys[index] == key) {
				return index;
			}
		}
		return count;
	}


	static constexpr Mask WidthMask(std::size_t width) {
		if (width >= sizeof(Mask)) {
			return static_cast<Mask>(~Mask{});
		}
		return static_cast<Mask>((static_cast<Mask>(1) << (8 * width)) - 1);
	}


	template<auto Reg>
	static constexpr Info MakeInfoAt(std::size_t index) {
		using Value = typename decltype(Reg)::ValueType;
		uint8 flags = static_cast<uint8>((Reg.addressWidth == 2 ? 0x01 : 0x00) | (Reg.byteOrder == ByteOrder::little ? 0x02 : 0x00)
			| (static_cast<uint8>(Reg.access) << 2) | (Reg.readClears ? 0x10 : 0x00));
		return Info{
			static_cast<Offset>(offsets[index]),
			static_cast<uint8>(sizeof(Value)),
			Reg.device,
			Reg.address,
			WidthMask(sizeof(Value)),
			static_cast<uint8>(Reg.table),
			flags
		};
	}


	static constexpr std::array<Info, count> MakeInfo() {
		std::array<Info, count> result{};
		std::size_t index = 0;
		((result[index] = MakeInfoAt<Regs>(index), index++), ...);
		return result;
	}


	static constexpr std::array<Info, count> info = MakeInfo();


	static constexpr bool Before(const Info& first, const Info& second) {
		if (first.device != second.device) {
			return first.device < second.device;
		}
		if (first.table != second.table) {
			return first.table < second.table;
		}
		return first.address < second.address;
	}


	static constexpr std::array<uint8, count> MakeOrder() {
		std::array<uint8, count> order{};
		for (std::size_t index = 0; index < count; index++) {
			order[index] = static_cast<uint8>(index);
		}

		for (std::size_t index = 1; index < count; index++) {
			uint8 key = order[index];
			std::size_t position = index;
			while (position > 0 && Before(info[key], info[order[position - 1]])) {
				order[position] = order[position - 1];
				position--;
			}
			order[position] = key;
		}
		return order;
	}


	static constexpr std::array<uint8, count> order = MakeOrder();


	struct Run {
		uint16 address;
		uint16 bytes;
		uint8 device;
		uint8 table;
		uint8 addressWidth;
		uint8 first;
		uint8 count;
	};


	struct RunTable {
		std::array<Run, count> runs{};
		std::size_t runCount = 0;
	};


	// A run is a slice of the address-sorted order. A register that a read or a write cannot use is left out, and the address gap it
	// leaves starts a new run. readable selects the runs of Load and Verify (readable, not read-to-clear) or of Store (writable).
	static constexpr RunTable MakeRunTable(bool readable) {
		RunTable table{};
		for (std::size_t position = 0; position < count; position++) {
			uint8 index = order[position];
			const Info& entry = info[index];
			bool include = readable ? (entry.CanRead() && !entry.ReadClears()) : entry.CanWrite();
			if (!include) {
				continue;
			}

			if (table.runCount > 0) {
				Run& last = table.runs[table.runCount - 1];
				bool contiguous = last.device == entry.device && last.table == entry.table && last.addressWidth == entry.AddressWidth()
					&& entry.address == last.address + last.bytes;
				if (contiguous) {
					last.bytes = static_cast<uint16>(last.bytes + entry.width);
					last.count = static_cast<uint8>(last.count + 1);
					continue;
				}
			}

			table.runs[table.runCount] = Run{
				entry.address,
				static_cast<uint16>(entry.width),
				entry.device,
				entry.table,
				entry.AddressWidth(),
				static_cast<uint8>(position),
				1
			};
			table.runCount++;
		}
		return table;
	}


	static constexpr RunTable readTable = MakeRunTable(true);
	static constexpr RunTable writeTable = MakeRunTable(false);


	static constexpr std::size_t FindMaxRunBytes() {
		std::size_t maximum = 0;
		for (std::size_t index = 0; index < readTable.runCount; index++) {
			if (readTable.runs[index].bytes > maximum) {
				maximum = readTable.runs[index].bytes;
			}
		}
		for (std::size_t index = 0; index < writeTable.runCount; index++) {
			if (writeTable.runs[index].bytes > maximum) {
				maximum = writeTable.runs[index].bytes;
			}
		}
		return maximum;
	}


	static constexpr std::size_t maxRunBytes = FindMaxRunBytes();


	alignas(maxWidth) std::array<uint8, byteCountValue> values{};
	std::array<uint8, bitmapBytes> loadedBits{};
	std::array<uint8, bitmapBytes> dirtyBits{};


	template<auto Target>
	static constexpr bool IsField = requires { Target.reg; };


	template<auto Target>
	static constexpr std::size_t OffsetConstant() {
		if constexpr (IsField<Target>) {
			return OffsetConstant<Target.reg>();
		} else {
			return offsets[IndexOf<Target>()];
		}
	}


	template<auto Target>
	static constexpr std::size_t IndexConstant() {
		if constexpr (IsField<Target>) {
			return IndexConstant<Target.reg>();
		} else {
			return IndexOf<Target>();
		}
	}


	template<auto Target>
	static constexpr std::size_t offsetOf = OffsetConstant<Target>();
	template<auto Target>
	static constexpr std::size_t indexOf = IndexConstant<Target>();


	static constexpr bool NativeIsBig() {
		return std::endian::native == std::endian::big;
	}


	// Reverses the bytes of one value when the wire order differs from the host's native order.
	static void ApplyOrder(std::span<uint8> bytes, ByteOrder order) {
		if (bytes.size() < 2) {
			return;
		}
		bool reverse = (order == ByteOrder::big) != NativeIsBig();
		if (!reverse) {
			return;
		}
		for (std::size_t index = 0; index < bytes.size() / 2; index++) {
			uint8 swap = bytes[index];
			bytes[index] = bytes[bytes.size() - 1 - index];
			bytes[bytes.size() - 1 - index] = swap;
		}
	}


	static void WireToNative(std::span<const uint8> wire, std::span<uint8> native, ByteOrder order) {
		for (std::size_t index = 0; index < native.size(); index++) {
			native[index] = wire[index];
		}
		ApplyOrder(native, order);
	}


	static void NativeToWire(std::span<const uint8> native, std::span<uint8> wire, ByteOrder order) {
		for (std::size_t index = 0; index < wire.size(); index++) {
			wire[index] = native[index];
		}
		ApplyOrder(wire, order);
	}


	static RegisterRef MakeRef(const Run& run) {
		return RegisterRef{ run.device, run.address, run.addressWidth, static_cast<RegisterTable>(run.table) };
	}


	constexpr void SetLoaded(std::size_t index) {
		loadedBits[index / 8] = static_cast<uint8>(loadedBits[index / 8] | static_cast<uint8>(1u << (index % 8)));
	}


	constexpr bool IsLoaded(std::size_t index) const {
		return (loadedBits[index / 8] & static_cast<uint8>(1u << (index % 8))) != 0;
	}


	constexpr void SetDirty(std::size_t index) {
		dirtyBits[index / 8] = static_cast<uint8>(dirtyBits[index / 8] | static_cast<uint8>(1u << (index % 8)));
	}


	constexpr bool IsDirty(std::size_t index) const {
		return (dirtyBits[index / 8] & static_cast<uint8>(1u << (index % 8))) != 0;
	}


	constexpr void ClearDirty(std::size_t index) {
		dirtyBits[index / 8] = static_cast<uint8>(dirtyBits[index / 8] & static_cast<uint8>(~(1u << (index % 8))));
	}


	uint8 ReadSlot(uint8 slot, std::span<uint8> out) {
		if (slot >= count) {
			return 0;
		}
		const Info& entry = info[slot];
		if (out.size() < entry.width) {
			return 0;
		}
		std::memcpy(out.data(), values.data() + entry.offset, entry.width);
		ApplyOrder(out.first(entry.width), entry.Order());
		return entry.width;
	}


	ResultStatus WriteRun(uint8 runIndex, std::span<const uint8> bytes) {
		if (runIndex >= readTable.runCount) {
			return ResultStatus::invalidParameter;
		}
		const Run& run = readTable.runs[runIndex];
		if (bytes.size() != run.bytes) {
			return ResultStatus::invalidParameter;
		}

		std::size_t offset = 0;
		for (uint8 position = 0; position < run.count; position++) {
			uint8 index = order[run.first + position];
			const Info& entry = info[index];
			std::memcpy(values.data() + entry.offset, bytes.data() + offset, entry.width);
			ApplyOrder(std::span<uint8>(values.data() + entry.offset, entry.width), entry.Order());
			SetLoaded(index);
			offset += entry.width;
		}
		return ResultStatus::ok;
	}


	static uint8 ReadSlotThunk(void* context, uint8 slot, std::span<uint8> out) {
		return static_cast<RegisterImage*>(context)->ReadSlot(slot, out);
	}


	static ResultStatus WriteRunThunk(void* context, uint8 run, std::span<const uint8> bytes) {
		return static_cast<RegisterImage*>(context)->WriteRun(run, bytes);
	}


public:
	static constexpr std::size_t byteCount = byteCountValue;
	using InfoType = Info;


	// The typed value of a register or a field. A field is the part of its register at the field's shift.
	template<auto Target>
	constexpr typename decltype(Target)::ValueType Get() const {
		using Value = typename decltype(Target)::ValueType;
		if constexpr (IsField<Target>) {
			using Raw = typename decltype(Target)::RawType;
			using Unsigned = std::make_unsigned_t<Raw>;
			std::array<uint8, sizeof(Raw)> bytes{};
			for (std::size_t index = 0; index < sizeof(Raw); index++) {
				bytes[index] = values[offsetOf<Target> + index];
			}
			Raw raw = std::bit_cast<Raw>(bytes);
			return static_cast<Value>((static_cast<Unsigned>(raw) >> Target.shift) & Target.ones);
		} else {
			std::array<uint8, sizeof(Value)> bytes{};
			for (std::size_t index = 0; index < sizeof(Value); index++) {
				bytes[index] = values[offsetOf<Target> + index];
			}
			return std::bit_cast<Value>(bytes);
		}
	}


	// Sets a whole register or one field and marks the register dirty. A field value that does not fit the field is outOfRange and the
	// image does not change. A set on a read-only register is a compile-time error.
	template<auto Target>
	constexpr ResultStatus Set(typename decltype(Target)::ValueType value) {
		if constexpr (IsField<Target>) {
			if constexpr (!Target.reg.CanWrite()) {
				Require<"RegisterImage: a read-only register cannot be set">(false);
			}
			if (!Target.Fits(value)) {
				return ResultStatus::outOfRange;
			}
			using Raw = typename decltype(Target)::RawType;
			std::array<uint8, sizeof(Raw)> bytes{};
			for (std::size_t index = 0; index < sizeof(Raw); index++) {
				bytes[index] = values[offsetOf<Target> + index];
			}
			Raw raw = std::bit_cast<Raw>(bytes);
			raw = Target.Insert(raw, value);
			bytes = std::bit_cast<std::array<uint8, sizeof(Raw)>>(raw);
			for (std::size_t index = 0; index < sizeof(Raw); index++) {
				values[offsetOf<Target> + index] = bytes[index];
			}
		} else {
			if constexpr (!Target.CanWrite()) {
				Require<"RegisterImage: a read-only register cannot be set">(false);
			}
			std::array<uint8, sizeof(decltype(value))> bytes = std::bit_cast<std::array<uint8, sizeof(decltype(value))>>(value);
			for (std::size_t index = 0; index < sizeof(decltype(value)); index++) {
				values[offsetOf<Target> + index] = bytes[index];
			}
		}
		SetDirty(indexOf<Target>);
		return ResultStatus::ok;
	}


	// Reads the readable, non-read-to-clear registers as bursts in address order and stores the values in the image. A failure reports
	// the declaration index of the first register of the failing run.
	template<RegisterBus Bus>
	RegisterFailure Load(Bus& bus) {
		std::array<uint8, maxRunBytes> buffer{};
		for (std::size_t runIndex = 0; runIndex < readTable.runCount; runIndex++) {
			const Run& run = readTable.runs[runIndex];
			std::span<uint8> destination(buffer.data(), run.bytes);
			ResultStatus status = bus.ReadRegs(MakeRef(run), destination);
			if (status != ResultStatus::ok) {
				return RegisterFailure{ order[run.first], 0, status };
			}

			std::size_t offset = 0;
			for (uint8 position = 0; position < run.count; position++) {
				uint8 index = order[run.first + position];
				const Info& entry = info[index];
				WireToNative(destination.subspan(offset, entry.width), std::span<uint8>(values.data() + entry.offset, entry.width), entry.Order());
				SetLoaded(index);
				offset += entry.width;
			}
		}
		return RegisterFailure{ static_cast<uint16>(count), 0, ResultStatus::ok };
	}


	// Writes the dirty registers as bursts in address order. A clean register breaks a burst. A failure keeps every dirty bit, so a
	// retry writes the registers again; a success clears them.
	template<RegisterBus Bus>
	RegisterFailure Store(Bus& bus) {
		std::array<uint8, maxRunBytes> buffer{};
		for (std::size_t runIndex = 0; runIndex < writeTable.runCount; runIndex++) {
			const Run& run = writeTable.runs[runIndex];
			uint8 position = 0;
			while (position < run.count) {
				uint8 index = order[run.first + position];
				if (!IsDirty(index)) {
					position++;
					continue;
				}

				uint8 start = position;
				uint16 address = info[index].address;
				std::size_t offset = 0;
				while (position < run.count && IsDirty(order[run.first + position])) {
					const Info& entry = info[order[run.first + position]];
					NativeToWire(std::span<const uint8>(values.data() + entry.offset, entry.width), std::span<uint8>(buffer.data() + offset, entry.width), entry.Order());
					offset += entry.width;
					position++;
				}

				ResultStatus status = bus.WriteRegs(
					RegisterRef{ run.device, address, run.addressWidth, static_cast<RegisterTable>(run.table) },
					std::span<const uint8>(buffer.data(), offset));
				if (status != ResultStatus::ok) {
					return RegisterFailure{ order[run.first + start], 0, status };
				}
			}
		}

		for (std::size_t index = 0; index < count; index++) {
			if (IsDirty(index)) {
				SetLoaded(index);
				ClearDirty(index);
			}
		}
		return RegisterFailure{ static_cast<uint16>(count), 0, ResultStatus::ok };
	}


	// Reads the same runs as Load and compares every loaded register under its read-back mask. A mismatch is writeError with the
	// register's declaration index. A register that was not loaded yet is skipped.
	template<RegisterBus Bus>
	RegisterFailure Verify(Bus& bus) {
		std::array<uint8, maxRunBytes> buffer{};
		std::array<uint8, maxWidth> wire{};
		for (std::size_t runIndex = 0; runIndex < readTable.runCount; runIndex++) {
			const Run& run = readTable.runs[runIndex];
			bool anyLoaded = false;
			for (uint8 position = 0; position < run.count; position++) {
				if (IsLoaded(order[run.first + position])) {
					anyLoaded = true;
					break;
				}
			}
			if (!anyLoaded) {
				continue;
			}

			std::span<uint8> destination(buffer.data(), run.bytes);
			ResultStatus status = bus.ReadRegs(MakeRef(run), destination);
			if (status != ResultStatus::ok) {
				return RegisterFailure{ order[run.first], 0, status };
			}

			std::size_t offset = 0;
			for (uint8 position = 0; position < run.count; position++) {
				uint8 index = order[run.first + position];
				const Info& entry = info[index];
				if (IsLoaded(index)) {
					NativeToWire(std::span<const uint8>(values.data() + entry.offset, entry.width), std::span<uint8>(wire.data(), entry.width), entry.Order());
					for (uint8 byte = 0; byte < entry.width; byte++) {
						uint8 mask = static_cast<uint8>(entry.readBackMask >> (8 * byte));
						if (((destination[offset + byte] ^ wire[byte]) & mask) != 0) {
							return RegisterFailure{ index, 0, ResultStatus::writeError };
						}
					}
				}
				offset += entry.width;
			}
		}
		return RegisterFailure{ static_cast<uint16>(count), 0, ResultStatus::ok };
	}


	// The type-erased view the script's interpreter receives. buffer is the scratch span for a BurstRead into a caller span; it may
	// be empty for a script that reads only into image runs.
	RegisterImageView View(std::span<uint8> buffer = {}) {
		return RegisterImageView{ this, &ReadSlotThunk, &WriteRunThunk, buffer };
	}
};
