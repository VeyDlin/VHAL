#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>


// A model of a NOR-shaped part that can lose power at any byte of a program or an erase. The bytes of programs and erases are counted
// in one sequence. When the cut point falls inside an operation, the model does the part of it before the cut point and then goes dead:
// every later program, erase and wait returns powerFailure until Reboot. A cut program leaves the bytes before the cut point programmed
// and the rest unchanged. A cut erase leaves the bytes before the cut point erased and sets every byte from the cut point on to a
// seeded random value, which is the arbitrary mix a real part leaves.
//
// The rewrite rule is enforced. A program that would set a bit from 0 to 1 is refused with writeError, under both rules. Under
// RewriteRule::once a write unit is programmed once after its erase: a second program of a unit that has data is refused, and all zeros
// are allowed. A refusal is counted in refusals, so a test can check that the driver never asked for one.
class PowerCutFlash : public IRawFlash {
private:
	std::vector<uint8> memory;
	std::vector<bool> programmed;
	RawFlashGeometry geometry;
	uint32 unitBytes = 0;
	uint32 writeUnitBytes = 1;
	uint32 programBytes = 1;
	uint32 randomState = 0;
	uint64 bytesDone = 0;
	uint64 cutPoint = 0;
	bool cutArmed = false;
	bool dead = false;


public:
	uint32 refusals = 0;
	uint32 erases = 0;


	PowerCutFlash(uint32 units, uint32 unitSize, uint32 writeUnit, uint32 programUnit, RewriteRule rule, uint32 seed)
		: memory(static_cast<std::size_t>(units) * unitSize, 0xFF),
		  programmed(static_cast<std::size_t>(units) * unitSize / writeUnit, false),
		  unitBytes(unitSize),
		  writeUnitBytes(writeUnit),
		  programBytes(programUnit),
		  randomState(seed) {
		geometry.capacity = static_cast<uint64>(units) * unitSize;
		geometry.addressUnit = 1;
		geometry.programSize = programUnit;
		geometry.eraseSize = unitSize;
		geometry.dieCount = 1;
		geometry.writeUnit = writeUnit;
		geometry.rewrite = rule;
	}


	// Replaces the geometry the part reports, so a test can give a configuration the store must refuse. The contents are not changed.
	void OverrideGeometry(const RawFlashGeometry& value) {
		geometry = value;
	}


	// Arms a power cut at the byte with this index, counted from the start of the model. The byte index is the count of bytes the
	// programs and erases have done, so a cut at a point the sequence never reaches leaves the sequence whole.
	void CutAt(uint64 point) {
		cutPoint = point;
		cutArmed = true;
	}


	// Restores power: the next operations run, and no cut is armed. The contents of the part stay as the cut left them.
	void Reboot() {
		dead = false;
		cutArmed = false;
	}


	bool IsDead() const {
		return dead;
	}


	// The number of bytes that programs and erases have run so far. A run with no cut gives the number of cut points of a sequence.
	uint64 BytesDone() const {
		return bytesDone;
	}


	// Changes one byte of the part directly, as a corrupting fault would. The model is not told, so the rules do not apply.
	void Poke(uint32 address, uint8 value) {
		memory[address] = value;
	}


	uint8 Peek(uint32 address) const {
		return memory[address];
	}


	RawFlashGeometry GetGeometry() const override {
		return geometry;
	}


	ResultStatus Identify(RawFlashIdentity& identity) override {
		(void)identity;
		return ResultStatus::notSupported;
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		if (address.offset != 0) {
			return ResultStatus::invalidParameter;
		}

		uint64 start = address.unit;
		if (start + data.size() > geometry.capacity) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = memory[static_cast<std::size_t>(start) + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		if (dead) {
			return ResultStatus::powerFailure;
		}

		if (address.offset != 0) {
			return ResultStatus::invalidParameter;
		}

		uint64 start = address.unit;
		uint64 size = data.size();
		if (start + size > geometry.capacity) {
			return ResultStatus::outOfRange;
		}

		if (size == 0) {
			return ResultStatus::ok;
		}

		if (start % writeUnitBytes != 0 || size % writeUnitBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		if (start / programBytes != (start + size - 1) / programBytes) {
			return ResultStatus::invalidParameter;
		}

		for (uint64 index = 0; index < size; index++) {
			uint8 old = memory[static_cast<std::size_t>(start + index)];
			uint8 request = data[static_cast<std::size_t>(index)];
			if ((request & static_cast<uint8>(~old)) != 0) {
				refusals++;
				return ResultStatus::writeError;
			}
		}

		if (geometry.rewrite == RewriteRule::once) {
			for (uint64 unit = start / writeUnitBytes; unit < (start + size) / writeUnitBytes; unit++) {
				bool hasData = false;
				for (uint32 index = 0; index < writeUnitBytes; index++) {
					uint64 at = unit * writeUnitBytes + index - start;
					if (data[static_cast<std::size_t>(at)] != 0) {
						hasData = true;
					}
				}

				if (programmed[static_cast<std::size_t>(unit)] && hasData) {
					refusals++;
					return ResultStatus::writeError;
				}
			}
		}

		uint64 done = 0;
		for (; done < size; done++) {
			if (cutArmed && bytesDone + done == cutPoint) {
				break;
			}

			std::size_t at = static_cast<std::size_t>(start + done);
			memory[at] = static_cast<uint8>(memory[at] & data[static_cast<std::size_t>(done)]);
		}

		if (done < size) {
			bytesDone += done;
			dead = true;
			return ResultStatus::powerFailure;
		}

		for (uint64 unit = start / writeUnitBytes; unit < (start + size) / writeUnitBytes; unit++) {
			programmed[static_cast<std::size_t>(unit)] = true;
		}

		bytesDone += size;
		return ResultStatus::ok;
	}


	ResultStatus Erase(RawFlashAddress address) override {
		if (dead) {
			return ResultStatus::powerFailure;
		}

		if (address.offset != 0 || address.unit % unitBytes != 0 || address.unit >= geometry.capacity) {
			return ResultStatus::invalidParameter;
		}

		uint32 base = address.unit;
		erases++;

		for (uint32 index = 0; index < unitBytes; index++) {
			if (cutArmed && bytesDone + index == cutPoint) {
				for (uint32 rest = index; rest < unitBytes; rest++) {
					memory[base + rest] = NextRandomByte();
				}

				for (uint32 unit = 0; unit < unitBytes / writeUnitBytes; unit++) {
					programmed[base / writeUnitBytes + unit] = true;
				}

				bytesDone += index;
				dead = true;
				return ResultStatus::powerFailure;
			}

			memory[base + index] = 0xFF;
		}

		for (uint32 unit = 0; unit < unitBytes / writeUnitBytes; unit++) {
			programmed[base / writeUnitBytes + unit] = false;
		}

		bytesDone += unitBytes;
		return ResultStatus::ok;
	}


	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}


	bool IsBusy() override {
		return false;
	}


	ResultStatus WaitReady(uint32 timeoutMs) override {
		(void)timeoutMs;
		return dead ? ResultStatus::powerFailure : ResultStatus::ok;
	}


private:
	uint8 NextRandomByte() {
		randomState = randomState * 1664525U + 1013904223U;
		return static_cast<uint8>(randomState >> 24);
	}
};
