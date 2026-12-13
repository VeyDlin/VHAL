#pragma once


// The NOR demo: the console over RTT channel 0, then the W25Q128JV test once, from start to end. Run returns when the test has ended.
// The caller then keeps the board idle, so the RTT channel stays readable.
namespace DemoNor {


void Run();


}
