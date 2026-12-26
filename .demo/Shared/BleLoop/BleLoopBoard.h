#pragma once
// What the BLE loop takes from the chip: the clock of its timeouts and the free heap. The functions are defined in the board part.
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>


namespace BleLoopBoard {


// The clock of the timeouts, in milliseconds.
uint32 NowMs();


// The free heap, in bytes. notSupported when the chip does not report it.
Result<uint32> FreeHeapBytes();


}
