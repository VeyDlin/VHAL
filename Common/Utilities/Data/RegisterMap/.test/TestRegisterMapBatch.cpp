#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// The batch rules: a check pass covers every record before any write; two records for one id are refused before any check; a set
// function that fails stops the write pass, and the records before it stay written. The expectations are hand-written.


uint16 setpoint = 0;
uint32 rampMs = 200;
uint16 holdValue = 1;


bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}


uint16 ReadHold() {
	return holdValue;
}


ResultStatus SetHold(uint16 value) {
	if (value == 0xFFFF) {
		return ResultStatus::error;
	}
	holdValue = value;
	return ResultStatus::ok;
}


enum class Value : uint16 {
	setpoint = 0x0010,
	rampMs = 0x0020,
	hold = 0x0050
};


using Motor = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
		.Entry<Value::rampMs>(Variable(&rampMs)).Range(100, 60000)
		.Entry<Value::hold>(Computed(&ReadHold, &SetHold));
}>;


int main() {
	// A batch of valid records is written in order.
	std::array<uint8, 2> setpointBytes{ 0x01, 0x00 };
	std::array<uint8, 4> rampBytes{ 0, 0, 0, 250 };
	std::array<ByteRecord, 2> valid{
		ByteRecord{ 0x0010, 0, setpointBytes },
		ByteRecord{ 0x0020, 0, rampBytes }
	};
	SimCheck(Motor::WriteBatch<ByteOrder::big>(valid) == ResultStatus::ok);
	SimCheck(setpoint == 256);
	SimCheck(rampMs == 250);

	// A record refused in the check pass, in the middle, writes nothing: the first record is not stored.
	std::array<uint8, 2> fiveBytes{ 0x00, 0x05 };
	std::array<uint8, 4> tooSmallRamp{ 0, 0, 0, 10 };
	std::array<ByteRecord, 3> rejected{
		ByteRecord{ 0x0010, 0, fiveBytes },
		ByteRecord{ 0x0020, 0, tooSmallRamp },
		ByteRecord{ 0x0050, 0, fiveBytes }
	};
	SimCheck(Motor::WriteBatch<ByteOrder::big>(rejected) == ResultStatus::invalidData);
	SimCheck(setpoint == 256);
	SimCheck(rampMs == 250);

	// Two records for one id are refused before any check, and nothing is written.
	std::array<ByteRecord, 2> twice{
		ByteRecord{ 0x0010, 0, fiveBytes },
		ByteRecord{ 0x0010, 0, setpointBytes }
	};
	SimCheck(Motor::WriteBatch<ByteOrder::big>(twice) == ResultStatus::invalidParameter);
	SimCheck(setpoint == 256);

	// An unknown id is a bad address, and nothing is written.
	std::array<ByteRecord, 2> unknown{
		ByteRecord{ 0x0010, 0, fiveBytes },
		ByteRecord{ 0x9999, 0, fiveBytes }
	};
	SimCheck(Motor::WriteBatch<ByteOrder::big>(unknown) == ResultStatus::badAddress);
	SimCheck(setpoint == 256);

	// A set function that fails in the write pass stops the batch: the record before it stays written, the one after is not applied.
	std::array<uint8, 2> failing{ 0xFF, 0xFF };
	std::array<uint8, 4> laterRamp{ 0, 0, 0x01, 0x2C };
	std::array<ByteRecord, 3> setFails{
		ByteRecord{ 0x0010, 0, fiveBytes },
		ByteRecord{ 0x0050, 0, failing },
		ByteRecord{ 0x0020, 0, laterRamp }
	};
	SimCheck(Motor::WriteBatch<ByteOrder::big>(setFails) == ResultStatus::error);
	SimCheck(setpoint == 5);
	SimCheck(rampMs == 250);
	SimCheck(holdValue == 1);

	std::printf("register map batch: %d failed checks\n", simFailures);
	return simFailures;
}
