#pragma once


// The ring store write-rate target: simulated sensor records go into the W25Q128JV through RingStore, and the run reports what limits
// the write rate. The runs are the format, a burst into the erased region, the wrapped steady state, paced producers at four rates with
// erase-ahead on and then off, and a read-back that checks every byte. Run returns when the test has ended.
namespace DemoRingStore {


void Run();


}
