#pragma once
// The check of a run of numbered values: the numbers 0 to count minus 1, each once and in order.
#include "BleLoopReason.h"
#include <Utilities/DataTypes.h>
#include <span>


namespace BleLoop {


// True when the arrivals are the numbers 0 to count minus 1, each once and in order. Otherwise reason names the first problem and the
// arrival where it shows: a number that never arrived is lost, a number that arrived again is repeated, and a number that arrived after
// a higher one is out of order.
bool CheckNumbers(std::span<const uint32> arrivals, uint32 count, Reason& reason);


}
