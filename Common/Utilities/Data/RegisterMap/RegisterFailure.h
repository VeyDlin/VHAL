#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The result of a register sequence: the index of the failed step and its status. A pass has status ok, pair 0, and an index equal
// to the step or register count. pair is the index of the failing pair inside a write list; it is 0 for every other step and for
// a pass. This header is bus-free, so a driver that uses only the image includes no bus header for the failure type.
struct RegisterFailure {
	uint16 index;
	uint8 pair;
	ResultStatus status;
};
