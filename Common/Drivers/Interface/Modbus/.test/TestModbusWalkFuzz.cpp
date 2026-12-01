#include <Drivers/Interface/Modbus/ModbusView.h>
#include "SimCheck.h"
#include <array>
#include <cstddef>
#include <span>


// Random ranges through the Modbus byte walk, from a seeded generator, checked against a model written here from the rules. A register
// with no entry is badAddress, and so is a range past 0xFFFF, and a write that takes a part of a scalar. A read copies the bytes of each
// register it covers, and a write stores the bytes it covers, in the model's own copy of each entry. The model is the expectation; the
// view is what is tested. The generator is seeded, so a failure repeats.


enum class Id : uint16 {
	a = 1,
	b = 2,
	c = 3,
	d = 4,
	e = 5,
	f = 6,
	g = 7,
	h = 8
};


uint16 a = 0x1234;
uint32 b = 0x0A0B0C0D;
std::array<uint16, 3> c{ 0x0001, 0x0002, 0x0003 };
uint64 d = 0x0102030405060708;
std::array<uint16, 2> e{ 0x00AA, 0x00BB };
uint16 f = 0x7FFF;
std::array<uint16, 2> g{ 0x1111, 0x2222 };
uint16 h = 0x3333;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Id::a>(Variable(&a)).Modbus(RegisterTable::Holding, 0x0000)
		.Entry<Id::b>(Variable(&b)).Modbus(RegisterTable::Holding, 0x0002)
		.Entry<Id::c>(Variable(&c)).Modbus(RegisterTable::Holding, 0x0004)
		.Entry<Id::d>(Variable(&d)).Modbus(RegisterTable::Holding, 0x0008)
		.Entry<Id::e>(Variable(&e)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Id::f>(Variable(&f)).Modbus(RegisterTable::Holding, 0x0014)
		.Entry<Id::g>(Variable(&g)).Modbus(RegisterTable::Input, 0x0000)
		.Entry<Id::h>(Variable(&h)).Modbus(RegisterTable::Input, 0x0003);
}>;


using View = ModbusView<Map>;


// The model's own copy of an entry: its table, first register, register count, whether it is an array, and its big-endian bytes. The
// bytes start as the values start, written by hand.
struct ModelEntry {
	RegisterTable table;
	std::size_t address;
	std::size_t registers;
	bool array;
	std::array<uint8, 8> bytes;
};


constexpr std::size_t kModelCount = 8;
ModelEntry model[kModelCount] = {
	{ RegisterTable::Holding, 0x0000, 1, false, { 0x12, 0x34, 0, 0, 0, 0, 0, 0 } },
	{ RegisterTable::Holding, 0x0002, 2, false, { 0x0A, 0x0B, 0x0C, 0x0D, 0, 0, 0, 0 } },
	{ RegisterTable::Holding, 0x0004, 3, true, { 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0, 0 } },
	{ RegisterTable::Holding, 0x0008, 4, false, { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08 } },
	{ RegisterTable::Holding, 0x0010, 2, true, { 0x00, 0xAA, 0x00, 0xBB, 0, 0, 0, 0 } },
	{ RegisterTable::Holding, 0x0014, 1, false, { 0x7F, 0xFF, 0, 0, 0, 0, 0, 0 } },
	{ RegisterTable::Input, 0x0000, 2, true, { 0x11, 0x11, 0x22, 0x22, 0, 0, 0, 0 } },
	{ RegisterTable::Input, 0x0003, 1, false, { 0x33, 0x33, 0, 0, 0, 0, 0, 0 } },
};


// The model entry that holds the register of the table, or kModelCount when no entry does.
std::size_t OwnerOf(RegisterTable table, std::size_t position) {
	for (std::size_t index = 0; index < kModelCount; index++) {
		const ModelEntry& entry = model[index];
		if (entry.table == table && entry.address <= position && position < entry.address + entry.registers) {
			return index;
		}
	}
	return kModelCount;
}


// The status a read of count registers from start has, by the rules.
ResultStatus ExpectRead(RegisterTable table, std::size_t start, std::size_t count) {
	if (start + count > 0x10000) {
		return ResultStatus::badAddress;
	}
	for (std::size_t position = start; position < start + count; position++) {
		if (OwnerOf(table, position) == kModelCount) {
			return ResultStatus::badAddress;
		}
	}
	return ResultStatus::ok;
}


// The status a write of count registers from start has: a register with no entry, or a scalar that the write takes in part, is refused.
ResultStatus ExpectWrite(std::size_t start, std::size_t count) {
	if (start + count > 0x10000) {
		return ResultStatus::badAddress;
	}
	for (std::size_t position = start; position < start + count; position++) {
		std::size_t owner = OwnerOf(RegisterTable::Holding, position);
		if (owner == kModelCount) {
			return ResultStatus::badAddress;
		}
		const ModelEntry& entry = model[owner];
		bool inside = entry.address >= start && entry.address + entry.registers <= start + count;
		if (!entry.array && !inside) {
			return ResultStatus::badAddress;
		}
	}
	return ResultStatus::ok;
}


// The bytes of count registers from start, as the model holds them.
void ModelRead(RegisterTable table, std::size_t start, std::size_t count, std::span<uint8> out) {
	for (std::size_t index = 0; index < 2 * count; index++) {
		std::size_t position = start + index / 2;
		const ModelEntry& entry = model[OwnerOf(table, position)];
		out[index] = entry.bytes[2 * (position - entry.address) + index % 2];
	}
}


// Stores the bytes of count registers from start in the model. Called only for a write the rules accept.
void ModelWrite(std::size_t start, std::size_t count, std::span<const uint8> in) {
	for (std::size_t index = 0; index < 2 * count; index++) {
		std::size_t position = start + index / 2;
		ModelEntry& entry = model[OwnerOf(RegisterTable::Holding, position)];
		entry.bytes[2 * (position - entry.address) + index % 2] = in[index];
	}
}


uint32 seed = 0x2026;


uint32 Next() {
	seed = seed * 1664525U + 1013904223U;
	return seed >> 8;
}


int main() {
	constexpr std::size_t iterations = 4000;
	std::array<uint8, 16> expected{};
	std::array<uint8, 16> actual{};
	std::array<uint8, 16> written{};

	for (std::size_t round = 0; round < iterations; round++) {
		// The start is near a gap or an entry, or at the top of the address space; the count is short.
		bool top = Next() % 8 == 0;
		std::size_t start = top ? 0xFFF0 + Next() % 16 : Next() % 0x0019;
		std::size_t count = 1 + Next() % 8;
		bool input = Next() % 3 == 0;
		bool write = !input && Next() % 3 == 0;

		if (write) {
			for (std::size_t index = 0; index < 2 * count; index++) {
				written[index] = static_cast<uint8>(Next() & 0xFF);
			}
			ResultStatus status = View::WriteBytes(RegisterTable::Holding, static_cast<uint16>(start), std::span<const uint8>(written.data(), 2 * count));
			ResultStatus wanted = ExpectWrite(start, count);
			SIM_EXPECT(status == wanted);
			if (wanted == ResultStatus::ok) {
				ModelWrite(start, count, std::span<const uint8>(written.data(), 2 * count));
			}
		} else {
			RegisterTable table = input ? RegisterTable::Input : RegisterTable::Holding;
			ResultStatus status = View::ReadBytes(table, static_cast<uint16>(start), 2 * count, std::span<uint8>(actual.data(), 2 * count));
			ResultStatus wanted = ExpectRead(table, start, count);
			SIM_EXPECT(status == wanted);
			if (wanted == ResultStatus::ok) {
				ModelRead(table, start, count, std::span<uint8>(expected.data(), 2 * count));
				bool same = true;
				for (std::size_t index = 0; index < 2 * count; index++) {
					same = same && actual[index] == expected[index];
				}
				SIM_EXPECT(same);
			}
		}
	}

	// The whole model, read back: every entry's bytes are the bytes the view gives for its registers.
	for (std::size_t index = 0; index < kModelCount; index++) {
		const ModelEntry& entry = model[index];
		if (entry.table != RegisterTable::Holding) {
			continue;
		}
		ResultStatus status = View::ReadBytes(RegisterTable::Holding, static_cast<uint16>(entry.address), 2 * entry.registers, std::span<uint8>(actual.data(), 2 * entry.registers));
		SIM_EXPECT(status == ResultStatus::ok);
		bool same = true;
		for (std::size_t byte = 0; byte < 2 * entry.registers; byte++) {
			same = same && actual[byte] == entry.bytes[byte];
		}
		SIM_EXPECT(same);
	}

	return SimFinish("TestModbusWalkFuzz");
}
