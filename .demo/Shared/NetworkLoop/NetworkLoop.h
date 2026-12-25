#pragma once
// The network loop self-test: two complete TCP/IP stacks in one chip, joined by a wire in memory, each with its runner thread, and the clients,
// servers and gate threads of the cases. It needs no network and no PC: its output is the console. The board part is NetworkLoopBoard.h.
#include <OS/Thread.h>


namespace NetworkLoop {


// Runs the cases once, then again every 30 seconds, each round with its number. The caller is the thread that runs the loop, and its unused stack is
// reported with the others. It does not return.
void Run(const OS::IThread& self);


}
