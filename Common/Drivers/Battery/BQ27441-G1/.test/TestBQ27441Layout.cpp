#include <VHAL.h>
#include <Drivers/Battery/BQ27441-G1/BQ27441.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <vector>


// Host tests of the BQ27441 Configure() byte layout, against a simulated gauge. The gauge holds the Data Memory blocks, so the
// bytes the driver writes into the State (class 82) and Registers (class 64) blocks are checked where the datasheet puts them:
// TI SLUUAC9 (BQ27441-G1 technical reference) section 3.1 for the sequence, and table 6-6 for OpConfig[BIE] in the Registers block.
// Each block is transferred when its checksum is written to register 0x60; the checksum is 255 minus the sum of the 32 block
// bytes, modulo 256.


namespace {


class SimulatedGauge : public AI2C {
public:
	struct Block {
		uint8 subclass = 0;
		uint8 index = 0;
		std::array<uint8, 32> bytes{};
	};

	// The Data Memory blocks as the gauge holds them. Registers class 64 starts with OpConfig 0x25F8 (SLUUAC9 table 6-6).
	std::vector<Block> stored;
	// The checksum written with each block transfer, and whether it matched the block the gauge received.
	std::vector<uint8> checksums;
	std::vector<bool> checksumsMatch;
	std::vector<uint16> controlSubcommands;


private:
	static constexpr uint16 FlagConfigUpdate = 0x0010;

	uint16 flags = 0x0008;
	uint8 selectedClass = 0;
	uint8 selectedIndex = 0;
	std::array<uint8, 32> pending{};


public:
	SimulatedGauge() {
		Block state;
		state.subclass = 82;
		stored.push_back(state);

		Block registers;
		registers.subclass = 64;
		registers.bytes[0] = 0x25;
		registers.bytes[1] = 0xF8;
		stored.push_back(registers);
	}


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		(void)device;
		(void)addressSize;
		if (address == 0x00 && dataSize == 2) {
			// The simulated gauge decodes the subcommand with its own shifts, not ByteConverter: the test checks the wire layout the driver writes.
			uint16 subcommand = static_cast<uint16>(writeData[0] | (static_cast<uint16>(writeData[1]) << 8));
			controlSubcommands.push_back(subcommand);
			if (subcommand == 0x0013) {
				flags = static_cast<uint16>(flags | FlagConfigUpdate);
			} else if (subcommand == 0x0042) {
				flags = static_cast<uint16>(flags & ~FlagConfigUpdate);
			}
			return ResultStatus::ok;
		}

		if (address == 0x3E) {
			selectedClass = writeData[0];
			return ResultStatus::ok;
		}

		if (address == 0x3F) {
			selectedIndex = writeData[0];
			return ResultStatus::ok;
		}

		if (address == 0x40) {
			for (uint32 index = 0; index < dataSize; index++) {
				pending[index] = writeData[index];
			}
			return ResultStatus::ok;
		}

		if (address == 0x60) {
			uint8 sum = 0;
			for (uint8 byte : pending) {
				sum = static_cast<uint8>(sum + byte);
			}
			checksums.push_back(writeData[0]);
			checksumsMatch.push_back(writeData[0] == static_cast<uint8>(255 - sum));
			Block* target = Find(selectedClass);
			if (target != nullptr) {
				target->bytes = pending;
			}
			return ResultStatus::ok;
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) override {
		(void)device;
		(void)addressSize;
		if (address == 0x06) {
			// The gauge's Flags reply is written with its own shifts, not ByteConverter: the test checks the wire layout the driver reads.
			readData[0] = static_cast<uint8>(flags & 0xFF);
			readData[1] = static_cast<uint8>(flags >> 8);
			return ResultStatus::ok;
		}

		if (address == 0x40) {
			const Block* source = Find(selectedClass);
			for (uint32 index = 0; index < dataSize; index++) {
				readData[index] = source != nullptr ? source->bytes[index] : 0;
			}
			return ResultStatus::ok;
		}

		for (uint32 index = 0; index < dataSize; index++) {
			readData[index] = 0;
		}
		return ResultStatus::ok;
	}


	const Block* Find(uint8 subclass) const {
		for (const Block& block : stored) {
			if (block.subclass == subclass) {
				return &block;
			}
		}
		return nullptr;
	}


	Block* Find(uint8 subclass) {
		for (Block& block : stored) {
			if (block.subclass == subclass) {
				return &block;
			}
		}
		return nullptr;
	}
};


// The State block (class 82) and the Registers block (class 64) after Configure, and the checksums of the transfers.
void CheckConfigureLayout() {
	SimulatedGauge gauge;
	BQ27441 driver(gauge, nullptr);
	BQ27441::Profile profile{};
	profile.designCapacityMah = 2000;
	profile.terminateVoltageMv = 3000;
	profile.taperCurrentMa = 100;

	VHAL_CHECK_EQ(driver.Configure(profile), ResultStatus::ok);

	const SimulatedGauge::Block* state = gauge.Find(82);
	VHAL_CHECK(state != nullptr);
	if (state != nullptr) {
		// Design Capacity 2000 mAh at offset 10, Design Energy 2000 x 3.7 = 7400 at 12, Terminate Voltage 3000 mV at 16, and
		// Taper Rate 2000 x 10 / 100 = 200 at 27, each a big-endian 16-bit value in the block.
		VHAL_CHECK_EQ(state->bytes[10], 0x07);
		VHAL_CHECK_EQ(state->bytes[11], 0xD0);
		VHAL_CHECK_EQ(state->bytes[12], 0x1C);
		VHAL_CHECK_EQ(state->bytes[13], 0xE8);
		VHAL_CHECK_EQ(state->bytes[16], 0x0B);
		VHAL_CHECK_EQ(state->bytes[17], 0xB8);
		VHAL_CHECK_EQ(state->bytes[27], 0x00);
		VHAL_CHECK_EQ(state->bytes[28], 0xC8);
	}

	const SimulatedGauge::Block* registers = gauge.Find(64);
	VHAL_CHECK(registers != nullptr);
	if (registers != nullptr) {
		// OpConfig 0x25F8 with BIE (bit 13) cleared is 0x05F8: the high byte first.
		VHAL_CHECK_EQ(registers->bytes[0], 0x05);
		VHAL_CHECK_EQ(registers->bytes[1], 0xF8);
	}

	VHAL_CHECK_EQ(gauge.checksums.size(), 2);
	for (bool matched : gauge.checksumsMatch) {
		VHAL_CHECK(matched);
	}
}


// The sequence of SLUUAC9 section 3.1: UNSEAL twice, SET_CFGUPDATE, SOFT_RESET, SEAL, BAT_INSERT.
void CheckConfigureSequence() {
	SimulatedGauge gauge;
	BQ27441 driver(gauge, nullptr);
	BQ27441::Profile profile{};
	profile.designCapacityMah = 2000;
	profile.terminateVoltageMv = 3000;
	profile.taperCurrentMa = 100;

	VHAL_CHECK_EQ(driver.Configure(profile), ResultStatus::ok);

	std::vector<uint16> expected = { 0x8000, 0x8000, 0x0013, 0x0042, 0x0020, 0x000C };
	VHAL_CHECK(gauge.controlSubcommands == expected);
}


}


int main() {
	CheckConfigureLayout();
	CheckConfigureSequence();
	return VhalCheck::Finish("TestBQ27441Layout");
}
