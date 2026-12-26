#pragma once
#include <OS/Thread.h>


namespace DemoBleLoop {


// Sets the console on UART0 and runs the BLE loop check in the role that the configuration selects (.demo/Shared/BleLoop): the central runs
// the rounds, and the peripheral serves until it stops. The caller is the thread of the check. It does not return.
void Run(const OS::IThread& self);


}
