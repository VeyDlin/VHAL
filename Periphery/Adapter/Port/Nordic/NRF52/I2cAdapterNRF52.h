#pragma once
#include <Adapter/Port/Nordic/Platform.h>
#include <Adapter/I2cAdapter.h>
#include <nrf52/nrf52_erratas.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <cstdint>
#include <iterator>


using AI2c = class I2cAdapterNRF52;


// I2C master on the nRF52840 TWIM peripheral, with EasyDMA. The instance is a parameter: TWIM0 (NRF_TWIM0) or TWIM1 (NRF_TWIM1). TWIM0
// shares its register block with SPIM0, SPIS0 and TWIS0, and TWIM1 with SPIM1, SPIS1 and TWIS1 (MDK nrf52840.h, base addresses at lines
// 3000 to 3003 and 3008 to 3009). An instance runs one of these peripherals at a time: a TWIS slave on the same instance is not possible.
// The interrupt line of TWIM0 is the one of SPIM0 (MDK nrf52840.h IRQn table, line 88), so the board's handler calls both adapters.
//
// The pins are pin numbers (port * 32 + pin). SetParameters sets SCL and SDA as inputs with the input buffer connected, the internal
// pull-up on (PULL Pullup, nrfx_twim.c lines 69 to 73), and the drive S0D1 (nrfx_twim.c line 210). S0D1 is "standard 0, disconnect 1,
// normally used for wired-and connections" (MDK nrf52840_bitfields.h line 8429), which is the open-drain drive of the I2C bus.
//
// The clock is the FREQUENCY register: 100 kHz (K100, MDK nrf52840_bitfields.h line 16027) and 400 kHz (K400, line 16029). A chip under
// errata 219 runs at 390 kbit/s with the value 0x06200000 that nrfx uses for 400 kHz (nrfx_twim.c lines 165 to 170). The errata check is
// nrf52_errata_219(), which reads the FICR (nrf52_erratas.h, line 11452). The 10 kHz and 1 MHz clocks of the contract are not in the
// FREQUENCY register, and they return notSupported.
//
// The transfers are EasyDMA transfers: the address is sent first, then the data. An address of one or two bytes is sent most significant
// byte first, as the STM32 port does. A write with an address sends the address and the data as one transmit buffer, so the adapter
// copies both into a bounce buffer. A read with an address is a transmit of the address, then a repeated start (LASTTX_STARTRX, MDK
// nrf52840_bitfields.h line 15803), then the receive (LASTRX_STOP, line 15773). The buffers must be in RAM (nrf_common.h, lines 322 to 341);
// a buffer outside RAM is copied through the bounce buffer, and a transfer that does not fit in it returns invalidParameter. MAXCNT is 16 bits
// (MDK lines 16042 and 16072), so one transfer may be up to 0xFFFF bytes, and the bounce buffer limits it further.
//
// Errors: ERRORSRC reports the address NACK (ANACK), the data NACK (DNACK) and the overrun (MDK nrf52840_bitfields.h lines 15961 to 15974).
// The flags are cleared by writing them back (nrf_twim.h lines 992 to 998). A NACK returns nack, and the other errors return error; each one
// is reported through onError. A transfer that errors is stopped with TASKS_STOP, and the stop is awaited.
//
// Errata 109 (the repeated transfer workaround of nrfx_twim.c, lines 283 and 603) applies to the nRF52832 only: nrf52_erratas.h lines 5555
// to 5571 set NRF52_ERRATA_109_PRESENT for that chip alone, so no workaround is coded here.
//
// Not supported: slave mode (notSupported), 10-bit addressing, the 16/9 duty cycle, the analog and digital input filters (the TWIM has no
// filter), clock stretching off (the master always stretches), and the 10 kHz and 1 MHz clocks. The rise and fall times are not written, as
// the TWIM has no register for them, and the STM32 and ESP32 ports use them for their timing only. The asynchronous check of a device and
// the asynchronous scan are not implemented: CheckDeviceAsync returns notSupported, and so does ScanAsync.
//
//   I2cAdapterNRF52 i2c(NRF_TWIM0, { .scl = 17, .sda = 20 });
class I2cAdapterNRF52 : public I2cAdapter<NRF_TWIM_Type> {
public:
	// Marks a pin that is not connected.
	static constexpr uint32 noPin = 0xFFFFFFFFU;


	// The pins as pin numbers (port * 32 + pin).
	struct Pins {
		uint32 scl = noPin;
		uint32 sda = noPin;
	};


	// The pin numbers from this value up are not pins of the nRF52840 (P0 has 32 pins and P1 has 16).
	static constexpr uint32 pinCount = 48U;

	// The size of the bounce buffer of a transfer: the address and the data of a write, and the data of a read that is not in RAM.
	static constexpr uint32 bounceBytes = 512U;

	// The largest address, in bytes, that the adapter sends, and the largest 7-bit device address (the ADDRESS register holds seven bits).
	static constexpr uint8 maxAddressBytes = 2U;
	static constexpr uint8 maxDeviceAddress = 0x7FU;


private:
	// The FREQUENCY register values (MDK nrf52840_bitfields.h lines 16027 and 16029) and the value of errata 219 (nrfx_twim.c line 169).
	static constexpr uint32 frequency100k = TWIM_FREQUENCY_FREQUENCY_K100;
	static constexpr uint32 frequency400k = TWIM_FREQUENCY_FREQUENCY_K400;
	static constexpr uint32 frequency400kErrata219 = 0x06200000U;

	// The RAM of the nRF52840 that EasyDMA reads and writes.
	static constexpr uint32 ramFirstAddress = 0x20000000U;
	static constexpr uint32 ramLastAddress = 0x3FFFFFFFU;

	// The pin numbers per port, and the wait of a stop: an abort gives the transfer this long to report that it stopped.
	static constexpr uint32 pinsPerPort = 32U;
	static constexpr uint32 stopTimeoutMs = 10U;

	// The interrupt bits of the asynchronous transfers.
	static constexpr uint32 completeInterruptMask = TWIM_INTENSET_STOPPED_Msk;
	static constexpr uint32 errorInterruptMask = TWIM_INTENSET_ERROR_Msk;
	static constexpr uint32 allInterruptMask = completeInterruptMask | errorInterruptMask | TWIM_INTENSET_LASTTX_Msk |
		TWIM_INTENSET_LASTRX_Msk;

	// The error bits of ERRORSRC.
	static constexpr uint32 errorSourceMask = TWIM_ERRORSRC_OVERRUN_Msk | TWIM_ERRORSRC_ANACK_Msk | TWIM_ERRORSRC_DNACK_Msk;

	// A PSEL register with CONNECT set: the pin is not connected to the peripheral signal (MDK nrf52840_bitfields.h line 15991).
	static constexpr uint32 pselDisconnected = TWIM_PSEL_SCL_CONNECT_Disconnected << TWIM_PSEL_SCL_CONNECT_Pos;

	Pins pins{};
	alignas(4) uint8 transferBounce[bounceBytes]{};
	alignas(4) uint8 receiveSink[bounceBytes]{};
	alignas(4) uint8 addressBuffer[maxAddressBytes]{};


public:
	I2cAdapterNRF52() : I2cAdapter(nullptr, 0) {
	}


	I2cAdapterNRF52(NRF_TWIM_Type *twim, Pins pinSelection) : I2cAdapter(twim, 0), pins(pinSelection) {
	}


	~I2cAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Checks the parameters before any register is written, then keeps them as the current ones. On any status other than ok the previous
	// Parameters are kept, so they match the registers that were left unchanged.
	virtual ResultStatus SetParameters(Parameters val) override {
		Parameters previous = parameters;
		parameters = val;
		ResultStatus status = Initialization();
		if(status != ResultStatus::ok) {
			parameters = previous;
		}

		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// The FREQUENCY register value of a speed. Returns false for a speed the register does not offer. The errata 219 value replaces the
	// 400 kHz one on a chip with the erratum.
	static bool FrequencyRegisterFor(Speed speed, bool errata219, uint32 &registerValue) {
		if(speed == Speed::Standard) {
			registerValue = frequency100k;
			return true;
		}

		if(speed == Speed::Fast) {
			registerValue = errata219 ? frequency400kErrata219 : frequency400k;
			return true;
		}

		return false;
	}


	// Checks an I2C transfer: the device address, the address size and the data size. A transfer needs at least one byte, either of the
	// address or of the data.
	static bool ValidTransfer(uint8 device, uint8 addressSize, uint32 dataSize) {
		if(device > maxDeviceAddress || addressSize > maxAddressBytes) {
			return false;
		}

		return addressSize > 0 || dataSize > 0;
	}


	// Probes a device: a one-byte read, which the TWIM ends with a stop (LASTRX_STOP). The address is acknowledged (ok) or not (nack), and
	// the byte is dropped. The probe is repeated up to repeat times, and the first acknowledged probe ends it.
	virtual ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat = 1) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(deviceAddress > maxDeviceAddress) {
			return ResultStatus::invalidParameter;
		}

		if(state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		ResultStatus status = ResultStatus::nack;
		const uint16 attempts = repeat == 0 ? static_cast<uint16>(1) : repeat;
		for (uint16 attempt = 0; attempt < attempts && status != ResultStatus::ok; attempt++) {
			status = RunTransfer(deviceAddress, nullptr, 0, receiveSink, 1);
		}

		return status;
	}


	virtual ResultStatus CheckDeviceAsync(uint8, uint16) override {
		return ResultStatus::notSupported;
	}


	// The addresses from 0x08 to 0x77 that answer a probe, written into listBuffer, which holds size of them. Returns the count found.
	// The reserved addresses are not probed.
	virtual Result<uint8> Scan(uint8 *listBuffer, uint8 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(listBuffer == nullptr || size == 0) {
			return ResultStatus::invalidParameter;
		}

		uint8 found = 0;
		for (uint8 device = firstScanAddress; device <= lastScanAddress && found < size; device++) {
			if(CheckDevice(device, 1) == ResultStatus::ok) {
				listBuffer[found] = device;
				found++;
			}
		}

		return Result<uint8>::Capture(ResultStatus::ok, found);
	}


	virtual Result<uint8> ScanAsync(uint8 *, uint8) override {
		return ResultStatus::notSupported;
	}


	// The interrupt of the instance for the transfer end. The owner's handler for the TWIM interrupt calls it, and it completes the
	// asynchronous transfer.
	virtual void IrqEventHandler() override {
		if(i2cHandle == nullptr) {
			return;
		}

		if(i2cHandle->EVENTS_STOPPED != 0) {
			i2cHandle->EVENTS_STOPPED = 0;
			i2cHandle->INTENCLR = allInterruptMask;

			if(state == ResultStatus::busy) {
				state = ResultStatus::ready;
				if(onComplete != nullptr) {
					onComplete();
				}
			}
		}
	}


	// The interrupt of the instance for an error. It stops the transfer and completes it with an error.
	virtual void IrqErrorHandler() override {
		if(i2cHandle == nullptr) {
			return;
		}

		if(i2cHandle->EVENTS_ERROR != 0) {
			i2cHandle->EVENTS_ERROR = 0;
			i2cHandle->INTENCLR = allInterruptMask;
			i2cHandle->TASKS_STOP = TWIM_TASKS_STOP_TASKS_STOP_Trigger;

			if(state == ResultStatus::busy) {
				state = ResultStatus::error;
			}

			ReportErrors();
		}
	}


	// Turns the TWIM off. The pins stay as they are configured, and the NVIC line is left to the board. The peripheral is stopped, so a
	// transfer in progress ends.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		i2cHandle->INTENCLR = allInterruptMask;
		i2cHandle->TASKS_STOP = TWIM_TASKS_STOP_TASKS_STOP_Trigger;
		i2cHandle->ENABLE = TWIM_ENABLE_ENABLE_Disabled;

		state = ResultStatus::ready;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		status = CheckParameters();
		if(status != ResultStatus::ok) {
			return status;
		}

		uint32 frequencyValue = 0;
		FrequencyRegisterFor(parameters.speed, nrf52_errata_219(), frequencyValue);

		// The pin selects and the frequency change only while the peripheral is disabled.
		i2cHandle->ENABLE = TWIM_ENABLE_ENABLE_Disabled;
		i2cHandle->INTENCLR = allInterruptMask;

		ConfigurePin(pins.scl);
		ConfigurePin(pins.sda);

		i2cHandle->PSEL.SCL = PinSelect(pins.scl);
		i2cHandle->PSEL.SDA = PinSelect(pins.sda);
		i2cHandle->FREQUENCY = frequencyValue;
		i2cHandle->ENABLE = TWIM_ENABLE_ENABLE_Enabled;

		return AfterInitialization();
	}


	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize)) {
			return ResultStatus::invalidParameter;
		}

		if(state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		uint32 total = 0;
		const uint8 *source = nullptr;
		ResultStatus status = PrepareWrite(address, addressSize, writeData, dataSize, total, source);
		if(status != ResultStatus::ok) {
			return status;
		}

		return RunTransfer(device, source, total, nullptr, 0);
	}


	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize)) {
			return ResultStatus::invalidParameter;
		}

		if(state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		const bool inRam = IsInRam(AddressOf(readData), dataSize) && dataSize <= easyDmaMaxBytes;
		if(!inRam && dataSize > bounceBytes) {
			return ResultStatus::invalidParameter;
		}

		FillAddress(address, addressSize, addressBuffer);
		uint8 *target = inRam ? readData : receiveSink;
		ResultStatus status = RunTransfer(device, addressSize > 0 ? addressBuffer : nullptr, addressSize, target, dataSize);
		if(status == ResultStatus::ok && !inRam) {
			CopyBytes(readData, receiveSink, dataSize);
		}

		return status;
	}


	// The asynchronous transfers start the TWIM and return. The end is in IrqEventHandler, and the state is read with Await(). The data
	// of a read must be in RAM, because the TWIM writes it while the caller runs; a write is copied when it is not.
	virtual ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize)) {
			return ResultStatus::invalidParameter;
		}

		if(state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		uint32 total = 0;
		const uint8 *source = nullptr;
		ResultStatus status = PrepareWrite(address, addressSize, writeData, dataSize, total, source);
		if(status != ResultStatus::ok) {
			return status;
		}

		return StartTransfer(device, source, total, nullptr, 0);
	}


	virtual ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize)) {
			return ResultStatus::invalidParameter;
		}

		if(state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		if(!IsInRam(AddressOf(readData), dataSize) || dataSize > easyDmaMaxBytes) {
			return ResultStatus::invalidParameter;
		}

		FillAddress(address, addressSize, addressBuffer);
		return StartTransfer(device, addressSize > 0 ? addressBuffer : nullptr, addressSize, readData, dataSize);
	}


private:
	// The largest count of one EasyDMA transfer: MAXCNT is 16 bits (MDK nrf52840_bitfields.h lines 16042 and 16072).
	static constexpr uint32 easyDmaMaxBytes = 0xFFFFU;

	// The probe range of Scan: the addresses 0x08 to 0x77, without the reserved ones.
	static constexpr uint8 firstScanAddress = 0x08U;
	static constexpr uint8 lastScanAddress = 0x77U;


	static uint32 AddressOf(const void *pointer) {
		return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(pointer));
	}


	static bool IsPin(uint32 pinNumber) {
		return pinNumber < pinCount;
	}


	// True when the length bytes from address all lie in RAM. The end is computed in 64 bits, so an address near the top of the space is
	// not wrapped to a low one.
	static bool IsInRam(uint32 address, uint32 length) {
		const uint64 lastAddress = static_cast<uint64>(address) + length - 1;
		return address >= ramFirstAddress && lastAddress <= ramLastAddress;
	}


	// The PSEL register of a connected pin: the pin in bits 4 to 0 and the port in bit 5 (TWIM_PSEL_SDA_PORT_Pos). Both PSEL registers
	// have this layout.
	static uint32 PinSelect(uint32 pinNumber) {
		return (pinNumber % pinsPerPort) | ((pinNumber / pinsPerPort) << TWIM_PSEL_SDA_PORT_Pos);
	}


	// Refuses the options the TWIM does not have, and the pins, before any register is written.
	ResultStatus CheckParameters() const {
		if(parameters.mode == Mode::Slave) {
			return ResultStatus::notSupported;
		}

		if(parameters.addressingMode == AddressingMode::B10) {
			return ResultStatus::notSupported;
		}

		if(parameters.dutyCycle == DutyCycle::D16_9) {
			return ResultStatus::notSupported;
		}

		if(parameters.analogFilter || parameters.digitalFilter != 0) {
			return ResultStatus::notSupported;
		}

		if(!parameters.clockStretching) {
			return ResultStatus::notSupported;
		}

		uint32 frequencyValue = 0;
		if(!FrequencyRegisterFor(parameters.speed, false, frequencyValue)) {
			return ResultStatus::notSupported;
		}

		if(!IsPin(pins.scl) || !IsPin(pins.sda)) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// SCL and SDA: an input with the input buffer connected, the pull-up on and the S0D1 drive, which is the wired-AND of the bus.
	static void ConfigurePin(uint32 pinNumber) {
		if(!IsPin(pinNumber)) {
			return;
		}

		NRF_GPIO_Type *port = pinNumber < pinsPerPort ? NRF_P0 : NRF_P1;
		const uint32 index = pinNumber % pinsPerPort;

		port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
			(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
			(GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos) |
			(GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
		port->DIRCLR = 1U << index;
	}


	// The address bytes, most significant first, for an address of addressSize bytes (one or two).
	static void FillAddress(uint16 address, uint8 addressSize, uint8 *bytes) {
		for (uint8 index = 0; index < addressSize; index++) {
			const uint32 shift = 8U * static_cast<uint32>(addressSize - 1U - index);
			bytes[index] = static_cast<uint8>(address >> shift);
		}
	}


	static void CopyBytes(uint8 *destination, const uint8 *source, uint32 count) {
		for (uint32 index = 0; index < count; index++) {
			destination[index] = source[index];
		}
	}


	// Builds the transmit buffer of a write: the address bytes, then the data. A write with no address and a data buffer in RAM is sent
	// from the caller's buffer. Returns the buffer and its count.
	ResultStatus PrepareWrite(uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize, uint32 &total,
		const uint8 *&source) {
		if(addressSize == 0 && IsInRam(AddressOf(writeData), dataSize) && dataSize <= easyDmaMaxBytes) {
			source = writeData;
			total = dataSize;
			return ResultStatus::ok;
		}

		const uint32 count = static_cast<uint32>(addressSize) + dataSize;
		if(count > bounceBytes) {
			return ResultStatus::invalidParameter;
		}

		FillAddress(address, addressSize, transferBounce);
		CopyBytes(transferBounce + addressSize, writeData, dataSize);
		source = transferBounce;
		total = count;
		return ResultStatus::ok;
	}


	// Reports each error bit of ERRORSRC through onError, and clears the flags by writing them back (nrf_twim.h lines 992 to 998).
	void ReportErrors() {
		const uint32 sources = i2cHandle->ERRORSRC & errorSourceMask;
		i2cHandle->ERRORSRC = sources;

		if((sources & TWIM_ERRORSRC_ANACK_Msk) != 0) {
			CallError(Error::AcknowledgeFailure);
		}

		if((sources & TWIM_ERRORSRC_DNACK_Msk) != 0) {
			CallError(Error::AcknowledgeFailure);
		}

		if((sources & TWIM_ERRORSRC_OVERRUN_Msk) != 0) {
			CallError(Error::OverUnderRun);
		}
	}


	// The status of the error bits of ERRORSRC: a NACK is nack, and any other error is error.
	ResultStatus StatusOfErrors() const {
		const uint32 sources = i2cHandle->ERRORSRC & errorSourceMask;
		if((sources & (TWIM_ERRORSRC_ANACK_Msk | TWIM_ERRORSRC_DNACK_Msk)) != 0) {
			return ResultStatus::nack;
		}

		return ResultStatus::error;
	}


	// Sets the registers of one transfer and starts it, without waiting. The transmit part is txCount bytes from txBuffer (an address,
	// or the write data), and the receive part is rxCount bytes into rxBuffer. The shortcuts make the repeated start of a read with an
	// address, and the stop after the last byte.
	void SetupTransfer(uint8 device, const uint8 *txBuffer, uint32 txCount, uint8 *rxBuffer, uint32 rxCount) {
		i2cHandle->ADDRESS = device;
		i2cHandle->TXD.PTR = AddressOf(txBuffer);
		i2cHandle->TXD.MAXCNT = txCount;
		i2cHandle->RXD.PTR = AddressOf(rxBuffer);
		i2cHandle->RXD.MAXCNT = rxCount;

		uint32 shorts = 0;
		if(rxCount > 0 && txCount > 0) {
			shorts = TWIM_SHORTS_LASTTX_STARTRX_Msk | TWIM_SHORTS_LASTRX_STOP_Msk;
		} else if(rxCount > 0) {
			shorts = TWIM_SHORTS_LASTRX_STOP_Msk;
		} else {
			shorts = TWIM_SHORTS_LASTTX_STOP_Msk;
		}

		i2cHandle->SHORTS = shorts;
		i2cHandle->EVENTS_STOPPED = 0;
		i2cHandle->EVENTS_ERROR = 0;
		i2cHandle->ERRORSRC = errorSourceMask;

		if(txCount > 0) {
			i2cHandle->TASKS_STARTTX = TWIM_TASKS_STARTTX_TASKS_STARTTX_Trigger;
		} else {
			i2cHandle->TASKS_STARTRX = TWIM_TASKS_STARTRX_TASKS_STARTRX_Trigger;
		}
	}


	// One blocking transfer: the address (txCount bytes), then the receive part (rxCount bytes). Waits for STOPPED, up to the timeout. A
	// transfer that errors is stopped, and its status is returned.
	ResultStatus RunTransfer(uint8 device, const uint8 *txBuffer, uint32 txCount, uint8 *rxBuffer, uint32 rxCount) {
		SetupTransfer(device, txBuffer, txCount, rxBuffer, rxCount);

		const uint32 startTick = System::GetTick32();
		while (i2cHandle->EVENTS_STOPPED == 0) {
			if(i2cHandle->EVENTS_ERROR != 0) {
				i2cHandle->EVENTS_ERROR = 0;
				i2cHandle->TASKS_STOP = TWIM_TASKS_STOP_TASKS_STOP_Trigger;
				WaitForStop();
				ResultStatus status = StatusOfErrors();
				ReportErrors();
				return status;
			}

			if(Ticks::Exceeded(System::GetTick32(), startTick, timeout)) {
				i2cHandle->TASKS_STOP = TWIM_TASKS_STOP_TASKS_STOP_Trigger;
				WaitForStop();
				return ResultStatus::timeout;
			}
		}

		i2cHandle->EVENTS_STOPPED = 0;
		if(i2cHandle->ERRORSRC & errorSourceMask) {
			ResultStatus status = StatusOfErrors();
			ReportErrors();
			return status;
		}

		return ResultStatus::ok;
	}


	// Waits for the STOPPED event after a TASKS_STOP, for a short time, and clears it.
	void WaitForStop() {
		const uint32 startTick = System::GetTick32();
		while (i2cHandle->EVENTS_STOPPED == 0 && !Ticks::Exceeded(System::GetTick32(), startTick, stopTimeoutMs)) {
		}

		i2cHandle->EVENTS_STOPPED = 0;
	}


	// Starts one asynchronous transfer. The state is busy until the interrupt completes it, or until an error.
	ResultStatus StartTransfer(uint8 device, const uint8 *txBuffer, uint32 txCount, uint8 *rxBuffer, uint32 rxCount) {
		state = ResultStatus::busy;
		i2cHandle->INTENCLR = allInterruptMask;
		SetupTransfer(device, txBuffer, txCount, rxBuffer, rxCount);
		i2cHandle->INTENSET = completeInterruptMask | errorInterruptMask;
		return ResultStatus::ok;
	}
};
