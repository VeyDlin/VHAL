#pragma once
#include <OS/Thread.h>


namespace DemoNetworkLoop {


// Sets the console on UART0 and runs the network loop self-test (.demo/Shared/NetworkLoop). The caller is the thread of the self-test. It does
// not return.
void Run(const OS::IThread& self);


}
