#pragma once
#include <VHAL.h>
#include <Adapter/Port/STM32/F4/USBDeviceAdapterF4.h>
#include <cstddef>
#include <span>


// Board support for the STM32F411 demo: 96 MHz SYSCLK from the 25 MHz HSE crystal through the PLL, the 48 MHz USB clock from the same
// PLL, a 1 kHz SysTick, and the USB OTG FS device port on PA11 and PA12. The LED is on PC13 and is lit by a low level. The key is on
// PA0 and reads low while it is pressed.
class BSP {
public:
	static AUSB usbAdapter;
	// The step of Init() that failed, or 0 when Init() succeeded. Readable over SWD.
	static volatile uint32 failedStep;
	// The MCU's 96-bit unique ID, in bytes. The USB demo turns it into the serial number.
	static constexpr std::size_t UniqueIdSize = 12;


public:
	// Brings up the flash latency, the clocks, the pins and the interrupts. Returns notReady when a clock does not start or switch;
	// failedStep then says which step it was.
	static ResultStatus Init();
	// Copies the MCU's unique ID into uniqueId.
	static void ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId);
	// Lights the LED when on is true.
	static void SetLed(bool on);
	// True while the key is pressed.
	static bool IsKeyPressed();


private:
	static ResultStatus InitClock();
	static void InitPeripheralClocks();
	static void InitPins();
	static void InitInterrupts();
	static void InitSystemTick();
	static ResultStatus FailAt(uint32 step);
};
