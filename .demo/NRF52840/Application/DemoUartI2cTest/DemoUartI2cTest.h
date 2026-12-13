#pragma once


// The UART and I2C self-test of the nRF52840 adapters, over RTT channel 0. Run executes the tests once, from start to end, and prints a
// PASS or FAIL line for each check and a summary. The UART loops its transmit pin back to its receive pin. The I2C master (TWIM0) talks to a
// test slave on TWIS1, which the test sets up; the slave's pins are jumpered to the master's (see the pin block of the .cpp file).
namespace DemoUartI2cTest {


void Run();


}
