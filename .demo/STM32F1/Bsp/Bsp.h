#pragma once
#include <VHAL.h>
#include <Adapter/Port/STM32/F1/GpioAdapterF1.h>
#include <Adapter/Port/STM32/F1/UartAdapterF1.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <cstddef>
#include <span>


// Board support for the STM32F103C8 Blue Pill: 72 MHz SYSCLK from the 8 MHz HSE crystal through the PLL, a 1 kHz SysTick, the
// console on USART1 (PA9 TX, PA10 RX, 115200 baud), and the LED on PC13, which lights at a low level.
class Bsp {
public:
	static AUart consoleSerial;
	// The step of Init() that failed, or 0 when it succeeded. Readable over SWD.
	static volatile uint32 failedStep;
	// Received bytes the console ring could not store. They are counted, not waited for. Readable over SWD.
	static volatile uint32 consoleInputDropped;
	// The console's input. The receive interrupt fills it, and the main loop empties it into the command line.
	static constexpr uint32 ConsoleInputSize = 64;
	static RingBuffer<uint8, ConsoleInputSize, Memory::Inside, RingAccess::singleWriter> consoleInput;
	// The MCU's 96-bit unique ID, in bytes. The demo prints it with the id command.
	static constexpr std::size_t UniqueIdSize = 12;


public:
	// Brings up the flash latency, the clocks, the LED, the console and the interrupts. Returns notReady when a step fails, and
	// failedStep then says which step it was. The result is kept for GetInitStatus(), so Application can stop when the board did not start.
	static ResultStatus Init();
	// The result of Init(). Before Init() it is noInit.
	static ResultStatus GetInitStatus();
	// Copies the MCU's unique ID into uniqueId.
	static void ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId);
	// Lights the LED when on is true.
	static void SetLed(bool on);


private:
	static AGpio ledPin;
	// The result of the last Init().
	static ResultStatus initStatus;


private:
	static ResultStatus InitSteps();
	static ResultStatus ClockInitialization();
	static void SystemTickInitialization();
	static void LedInitialization();
	static void PeripheralEventInitialization();
	static ResultStatus FailAt(uint32 step);
};
