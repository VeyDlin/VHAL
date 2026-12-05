#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/Data/RegisterMap/BitField.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/CompileTime/Require.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <type_traits>


// A register script: a constexpr byte stream in flash, run by RunScript over a RegisterBus. The stream starts with four head bytes
// (device, table, length of the rest little-endian). Each row starts with a kind byte: the op in bits 7-4, the image bit at 3, the
// poll interval at 2, the value width at 1 (0 for 8 bits, 1 for 16) and the address width at 0. A value is written in the order the
// descriptor gives; a raw table writes big-endian.
//
//   constexpr RegisterScript<41> Camera = RawScript<0x3C, 16, 8>()
//       .Pairs({ { 0x0103, 0x01 }, ... })
//       .Delay(10)
//       .Build();
//
// The builder's Require checks the declared size, the device and table of a typed row, the widths and the read-to-clear rule. A row
// that reads a read-to-clear register is refused: the read would change the value the sequence tests.
template<std::size_t N>
struct RegisterScript {
	static constexpr std::size_t size = N;

	std::array<uint8, N> bytes{};


	constexpr std::span<const uint8> Bytes() const {
		return std::span<const uint8>(bytes.data(), bytes.size());
	}
};


// The ten ops, numbered as the high nibble of a row's kind byte.
enum class ScriptOp : uint8 {
	write = 0,
	writeVerified = 1,
	expect = 2,
	modify = 3,
	delay = 4,
	poll = 5,
	burstRead = 6,
	burstWrite = 7,
	bank = 8,
	writeList = 9
};


// A vendor's address and value pair, as the table gives it.
struct ScriptPair {
	uint16 address;
	uint16 value;
};


namespace ScriptDetail {


constexpr uint8 Kind(uint8 op, bool image, bool interval, uint8 addressWidth, uint8 valueWidth) {
	return static_cast<uint8>((op << 4) | (image ? 0x08 : 0) | (interval ? 0x04 : 0) | (valueWidth == 2 ? 0x02 : 0) | (addressWidth == 2 ? 0x01 : 0));
}


// The length of the row at offset, or 0 for an unknown op. The caller has checked that the row's kind byte is in the span.
constexpr std::size_t RowLength(std::span<const uint8> script, std::size_t offset) {
	uint8 kind = script[offset];
	uint8 op = static_cast<uint8>(kind >> 4);
	std::size_t addressWidth = (kind & 0x01) != 0 ? 2 : 1;
	std::size_t valueWidth = (kind & 0x02) != 0 ? 2 : 1;
	bool image = (kind & 0x08) != 0;
	bool interval = (kind & 0x04) != 0;

	switch (op) {
		case 0:
			return 1 + addressWidth + (image ? 1 : valueWidth);
		case 1:
			return 1 + addressWidth + (image ? 1 : valueWidth) + valueWidth;
		case 2:
		case 3:
			return 1 + addressWidth + 2 * valueWidth;
		case 4:
			return 3;
		case 5:
			return 1 + addressWidth + 2 * valueWidth + 2 + (interval ? 2 : 0);
		case 6:
			return 1 + addressWidth + 1 + (image ? 1 : 0);
		case 7: {
			if (offset + 1 + addressWidth >= script.size()) {
				return 0;
			}
			uint8 count = script[offset + 1 + addressWidth];
			return 1 + addressWidth + 1 + count;
		}
		case 8:
			return 1 + addressWidth + valueWidth;
		case 9: {
			if (offset + 1 >= script.size()) {
				return 0;
			}
			uint8 count = script[offset + 1];
			return 2 + static_cast<std::size_t>(count) * (addressWidth + valueWidth);
		}
		default:
			return 0;
	}
}


}


// The ops the script uses, one bit per op. It is the template argument of RunScript, so an op the script does not use is not
// compiled into the instance. A malformed stream returns 0.
constexpr uint16 OpsOf(std::span<const uint8> script) {
	if (script.size() < 4) {
		return 0;
	}

	uint16 mask = 0;
	std::size_t offset = 4;
	while (offset < script.size()) {
		uint8 op = static_cast<uint8>(script[offset] >> 4);
		if (op > static_cast<uint8>(ScriptOp::writeList)) {
			return 0;
		}
		std::size_t length = ScriptDetail::RowLength(script, offset);
		if (length == 0 || offset + length > script.size()) {
			return 0;
		}
		mask = static_cast<uint16>(mask | static_cast<uint16>(1u << op));
		offset += length;
	}
	return mask;
}


template<std::size_t N>
constexpr uint16 OpsOf(const RegisterScript<N>& script) {
	return OpsOf(script.Bytes());
}


// True when the script reads a value from an image slot or writes a burst into an image run.
constexpr bool UsesImageOf(std::span<const uint8> script) {
	if (script.size() < 4) {
		return false;
	}

	std::size_t offset = 4;
	while (offset < script.size()) {
		uint8 kind = script[offset];
		uint8 op = static_cast<uint8>(kind >> 4);
		if ((kind & 0x08) != 0 && (op == static_cast<uint8>(ScriptOp::write) || op == static_cast<uint8>(ScriptOp::writeVerified) || op == static_cast<uint8>(ScriptOp::burstRead))) {
			return true;
		}
		std::size_t length = ScriptDetail::RowLength(script, offset);
		if (length == 0 || offset + length > script.size()) {
			return false;
		}
		offset += length;
	}
	return false;
}


template<std::size_t N>
constexpr bool UsesImageOf(const RegisterScript<N>& script) {
	return UsesImageOf(script.Bytes());
}


// The append and size part of both builders. The derived builders add the rows; the conversion to RegisterScript<N> checks the
// declared size against the rows and fills the head length.
template<uint8 Device, RegisterTable Table, std::size_t Capacity>
class ScriptBuilderBase {
protected:
	std::array<uint8, Capacity> data{};
	std::size_t used = 4;


	constexpr ScriptBuilderBase() {
		data[0] = Device;
		data[1] = static_cast<uint8>(Table);
	}


	constexpr void Check(std::size_t size) const {
		Require<"RegisterScript: the script is larger than its builder capacity">(used + size <= Capacity);
	}


	constexpr void AppendByte(uint8 value) {
		Check(1);
		data[used++] = value;
	}


	constexpr void AppendBigWord(uint16 value) {
		Check(2);
		data[used++] = static_cast<uint8>(value >> 8);
		data[used++] = static_cast<uint8>(value);
	}


	constexpr void AppendAddress(uint16 address, uint8 width) {
		if (width == 2) {
			AppendBigWord(address);
		} else {
			AppendByte(static_cast<uint8>(address));
		}
	}


	constexpr void AppendBytes(const uint8* bytes, std::size_t count) {
		Check(count);
		for (std::size_t index = 0; index < count; index++) {
			data[used++] = bytes[index];
		}
	}


	constexpr void AppendEncoded(uint16 value, uint8 width) {
		if (width == 2) {
			AppendBigWord(value);
		} else {
			AppendByte(static_cast<uint8>(value));
		}
	}


	template<typename Value, ByteOrder order>
	constexpr void AppendValue(Value value) {
		Check(sizeof(Value));
		ByteOrderCodec::Put<Value, order>(data.data(), used, value);
		used += sizeof(Value);
	}


public:
	static constexpr uint8 device = Device;
	static constexpr RegisterTable table = Table;


	constexpr std::size_t Size() const {
		return used;
	}


	template<std::size_t N>
	constexpr operator RegisterScript<N>() const {
		Require<"RegisterScript: the declared size does not match the rows">(N == used);

		std::array<uint8, N> bytes{};
		for (std::size_t index = 0; index < N; index++) {
			bytes[index] = data[index];
		}
		uint16 length = static_cast<uint16>(N - 4);
		bytes[2] = static_cast<uint8>(length);
		bytes[3] = static_cast<uint8>(length >> 8);
		return RegisterScript<N>{ bytes };
	}


	constexpr ScriptBuilderBase Build() const {
		return *this;
	}
};


// The raw builder of a vendor table. The widths are given once; the pairs and the single rows are plain numbers. The values are
// big-endian, as a vendor export gives them. The capacity is the largest stream the builder can hold; the resulting script holds
// only its used bytes.
template<uint8 Device, uint8 AddressBits, uint8 ValueBits, std::size_t Capacity>
class RawScriptBuilder : public ScriptBuilderBase<Device, RegisterTable::Holding, Capacity> {
private:
	static constexpr uint8 addressWidth = static_cast<uint8>(AddressBits / 8);
	static constexpr uint8 valueWidth = static_cast<uint8>(ValueBits / 8);
	static constexpr uint16 maxAddress = AddressBits == 16 ? 0xFFFF : 0x00FF;
	static constexpr uint16 maxValue = ValueBits == 16 ? 0xFFFF : 0x00FF;


	constexpr void CheckPair(uint16 address, uint16 value) const {
		Require<"RegisterScript: the address does not fit the address width">(address <= maxAddress);
		Require<"RegisterScript: the value does not fit the value width">(value <= maxValue);
	}


public:
	constexpr RawScriptBuilder() = default;


	constexpr RawScriptBuilder Pairs(std::span<const ScriptPair> pairs) const {
		Require<"RegisterScript: a write list is at most 255 pairs">(pairs.size() <= 255);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::writeList), false, false, addressWidth, valueWidth));
		result.AppendByte(static_cast<uint8>(pairs.size()));
		for (const ScriptPair& pair : pairs) {
			result.CheckPair(pair.address, pair.value);
			result.AppendAddress(pair.address, addressWidth);
			result.AppendEncoded(pair.value, valueWidth);
		}
		return result;
	}


	constexpr RawScriptBuilder Pairs(std::initializer_list<ScriptPair> pairs) const {
		return Pairs(std::span<const ScriptPair>(pairs.begin(), pairs.size()));
	}


	constexpr RawScriptBuilder WriteList(std::initializer_list<ScriptPair> pairs) const {
		return Pairs(pairs);
	}


	constexpr RawScriptBuilder Write(uint16 address, uint16 value) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::write), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		return result;
	}


	constexpr RawScriptBuilder WriteVerified(uint16 address, uint16 value, uint16 mask) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::writeVerified), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		result.AppendEncoded(mask, valueWidth);
		return result;
	}


	constexpr RawScriptBuilder Expect(uint16 address, uint16 value, uint16 mask) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::expect), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		result.AppendEncoded(mask, valueWidth);
		return result;
	}


	constexpr RawScriptBuilder Modify(uint16 address, uint16 mask, uint16 value) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::modify), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(mask, valueWidth);
		result.AppendEncoded(value, valueWidth);
		return result;
	}


	constexpr RawScriptBuilder Delay(uint16 ms) const {
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::delay), false, false, 1, 1));
		result.AppendBigWord(ms);
		return result;
	}


	constexpr RawScriptBuilder Poll(uint16 address, uint16 value, uint16 mask, uint16 timeoutMs) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::poll), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		result.AppendEncoded(mask, valueWidth);
		result.AppendBigWord(timeoutMs);
		return result;
	}


	constexpr RawScriptBuilder PollEvery(uint16 address, uint16 value, uint16 mask, uint16 timeoutMs, uint16 intervalUs) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::poll), false, true, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		result.AppendEncoded(mask, valueWidth);
		result.AppendBigWord(timeoutMs);
		result.AppendBigWord(intervalUs);
		return result;
	}


	constexpr RawScriptBuilder BurstRead(uint16 address, uint8 count) const {
		Require<"RegisterScript: the address does not fit the address width">(address <= maxAddress);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::burstRead), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendByte(count);
		return result;
	}


	constexpr RawScriptBuilder BurstReadToRun(uint16 address, uint8 count, uint8 run) const {
		Require<"RegisterScript: the address does not fit the address width">(address <= maxAddress);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::burstRead), true, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendByte(count);
		result.AppendByte(run);
		return result;
	}


	constexpr RawScriptBuilder BurstWrite(uint16 address, const uint8* bytes, uint8 count) const {
		Require<"RegisterScript: the address does not fit the address width">(address <= maxAddress);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::burstWrite), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendByte(count);
		result.AppendBytes(bytes, count);
		return result;
	}


	constexpr RawScriptBuilder Bank(uint16 address, uint16 value) const {
		CheckPair(address, value);
		RawScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::bank), false, false, addressWidth, valueWidth));
		result.AppendAddress(address, addressWidth);
		result.AppendEncoded(value, valueWidth);
		return result;
	}


	constexpr RawScriptBuilder Build() const {
		return *this;
	}
};


template<uint8 Device, uint8 AddressBits = 8, uint8 ValueBits = 8, std::size_t Capacity = 1024>
constexpr RawScriptBuilder<Device, AddressBits, ValueBits, Capacity> RawScript() {
	if constexpr (Device > 0x7F) {
		Require<"RegisterScript: device address must be 7 bits">(false);
	}
	if constexpr (AddressBits != 8 && AddressBits != 16) {
		Require<"RegisterScript: the address width is 8 or 16 bits">(false);
	}
	if constexpr (ValueBits != 8 && ValueBits != 16) {
		Require<"RegisterScript: the value width is 8 or 16 bits">(false);
	}
	return RawScriptBuilder<Device, AddressBits, ValueBits, Capacity>();
}


// The typed builder: each row takes its descriptor as a template argument, so its device, table, widths and read-to-clear rule
// are checked when the script is built. Values are written in the descriptor's byte order.
template<uint8 Device, RegisterTable Table, std::size_t Capacity = 1024>
class ScriptBuilder : public ScriptBuilderBase<Device, Table, Capacity> {
private:
	template<auto Reg, bool Readable>
	static constexpr void CheckRow() {
		using Value = typename decltype(Reg)::ValueType;
		if constexpr (Reg.device != Device) {
			Require<"RegisterScript: the row device does not match the script">(false);
		}
		if constexpr (Reg.table != Table) {
			Require<"RegisterScript: the row table does not match the script">(false);
		}
		if constexpr (sizeof(Value) != 1 && sizeof(Value) != 2) {
			Require<"RegisterScript: a value is 8 or 16 bits">(false);
		}
		if constexpr (Reg.addressWidth == 1 && Reg.address > 0xFF) {
			Require<"RegisterScript: the row address does not fit the address width">(false);
		}
		if constexpr (Readable) {
			if constexpr (!Reg.CanRead()) {
				Require<"RegisterScript: a write-only register cannot be read by this step">(false);
			}
			if constexpr (Reg.readClears) {
				Require<"RegisterScript: a read-to-clear register cannot be read by this step">(false);
			}
		} else {
			if constexpr (!Reg.CanWrite()) {
				Require<"RegisterScript: a read-only register cannot be written">(false);
			}
		}
	}


	template<auto Reg>
	static constexpr typename decltype(Reg)::ValueType AllOnes() {
		using Value = typename decltype(Reg)::ValueType;
		return static_cast<Value>(~Value{});
	}


	template<auto Reg>
	constexpr uint8 RowKind(ScriptOp op, bool image = false, bool interval = false) const {
		return ScriptDetail::Kind(static_cast<uint8>(op), image, interval, Reg.addressWidth, static_cast<uint8>(sizeof(typename decltype(Reg)::ValueType)));
	}


	template<auto Reg>
	constexpr void AppendValueOf(typename decltype(Reg)::ValueType value) {
		this->template AppendValue<typename decltype(Reg)::ValueType, Reg.byteOrder>(value);
	}


public:
	constexpr ScriptBuilder() = default;


	template<auto Reg>
	constexpr ScriptBuilder Write(typename decltype(Reg)::ValueType value) const {
		CheckRow<Reg, false>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::write));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder WriteFromSlot(uint8 slot) const {
		CheckRow<Reg, false>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::write, true));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.AppendByte(slot);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder WriteVerified(typename decltype(Reg)::ValueType value) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::writeVerified));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		result.template AppendValueOf<Reg>(AllOnes<Reg>());
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder WriteVerifiedFromSlot(uint8 slot) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::writeVerified, true));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.AppendByte(slot);
		result.template AppendValueOf<Reg>(AllOnes<Reg>());
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder Expect(typename decltype(Reg)::ValueType value, typename decltype(Reg)::ValueType mask = AllOnes<Reg>()) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::expect));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		result.template AppendValueOf<Reg>(mask);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder Modify(typename decltype(Reg)::ValueType mask, typename decltype(Reg)::ValueType value) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::modify));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(mask);
		result.template AppendValueOf<Reg>(value);
		return result;
	}


	constexpr ScriptBuilder Delay(uint16 ms) const {
		ScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::delay), false, false, 1, 1));
		result.AppendBigWord(ms);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder Poll(typename decltype(Reg)::ValueType value, typename decltype(Reg)::ValueType mask, uint16 timeoutMs) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::poll));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		result.template AppendValueOf<Reg>(mask);
		result.AppendBigWord(timeoutMs);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder PollEvery(typename decltype(Reg)::ValueType value, typename decltype(Reg)::ValueType mask, uint16 timeoutMs, uint16 intervalUs) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::poll, false, true));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		result.template AppendValueOf<Reg>(mask);
		result.AppendBigWord(timeoutMs);
		result.AppendBigWord(intervalUs);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder BurstRead(uint8 count) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::burstRead));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.AppendByte(count);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder BurstReadToRun(uint8 count, uint8 run) const {
		CheckRow<Reg, true>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::burstRead, true));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.AppendByte(count);
		result.AppendByte(run);
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder BurstWrite(std::span<const uint8> bytes) const {
		CheckRow<Reg, false>();
		Require<"RegisterScript: a burst is at most 255 bytes">(bytes.size() <= 255);
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::burstWrite));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.AppendByte(static_cast<uint8>(bytes.size()));
		result.AppendBytes(bytes.data(), bytes.size());
		return result;
	}


	template<auto Reg>
	constexpr ScriptBuilder Bank(typename decltype(Reg)::ValueType value) const {
		CheckRow<Reg, false>();
		ScriptBuilder result = *this;
		result.AppendByte(result.template RowKind<Reg>(ScriptOp::bank));
		result.AppendAddress(Reg.address, Reg.addressWidth);
		result.template AppendValueOf<Reg>(value);
		return result;
	}


	constexpr ScriptBuilder Pairs(std::span<const ScriptPair> pairs) const {
		Require<"RegisterScript: a write list is at most 255 pairs">(pairs.size() <= 255);
		ScriptBuilder result = *this;
		result.AppendByte(ScriptDetail::Kind(static_cast<uint8>(ScriptOp::writeList), false, false, 1, 1));
		result.AppendByte(static_cast<uint8>(pairs.size()));
		for (const ScriptPair& pair : pairs) {
			Require<"RegisterScript: the address does not fit the address width">(pair.address <= 0xFF);
			Require<"RegisterScript: the value does not fit the value width">(pair.value <= 0xFF);
			result.AppendAddress(pair.address, 1);
			result.AppendEncoded(pair.value, 1);
		}
		return result;
	}


	constexpr ScriptBuilder Pairs(std::initializer_list<ScriptPair> pairs) const {
		return Pairs(std::span<const ScriptPair>(pairs.begin(), pairs.size()));
	}


	constexpr ScriptBuilder Build() const {
		return *this;
	}
};
