#pragma once
// The cases of the network loop self-test. Each one prints its numbers as it goes, then its verdict: PASS name, or FAIL name with the reason. A
// case that cannot start fails with its reason. Every wait of a case has a limit, so a case ends whatever the other side does.
#include "NetworkLoopRig.h"
#include <OS/Thread.h>


namespace NetworkLoop {


// Listens on the echo port with a pool of four connections. False when the listener did not start.
bool ListenForEcho();


// Sets the parameters and the I/O limit of a client port. False when the port did not start.
bool PrepareClient(ClientPort& port);


// One byte per round trip, 1000 round trips: the median and the largest time.
void RunEchoCase();


// 1 MB each way, every byte checked: the rate, the calls of the stacks and the rounds of the runners.
void RunTransferCase();


// The same transfer, with one frame of the client's link lost.
void RunTransferWithLossCase();


// Four connections in four threads at once, 4096 bytes each way on each.
void RunFourConnectionsCase();


// Sets the timeouts of the HTTP server. It is called once, before the threads start.
void ConfigureHttpServer();


// 100 GET requests of an HTTP client to the HTTP server of the same stack.
void RunHttpCase();


// The gate in both directions: the caller holds the lock and the thread waits, then the thread holds it and the caller waits. The gate must be
// initialised once, before the runners start.
void InitGateCase();
void RunGateCases();


// The control: the same rig with the thread that takes the lock and no gate. It prints its numbers and gives no verdict.
void RunGateControl();


// Three calls from another thread that end a wait: a read, an accept and a receive.
void RunCloseCases();


// The unused stack of each thread, and the verdict on it. The caller is the tester, whose stack is given.
void RunStackCase(const OS::IThread& self);


}
