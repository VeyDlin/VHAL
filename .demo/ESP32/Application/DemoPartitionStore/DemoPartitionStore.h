#pragma once
#include <Bsp.h>


namespace DemoPartitionStore {
	// Opens the data partition "storage" of partitions.csv, attaches a KeyValueStore to it, reads a counter, adds one, writes it, reads it
	// back and prints it on UART0. The counter is kept across a reset. A failure is printed with its status, and then the task halts. It
	// does not return, so it runs on its own task. The caller has run Bsp::Init().
	void Run();
}
