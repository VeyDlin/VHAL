#pragma once
#include <Adapter/SPIAdapter.h>
#include <nrf52/nrf52_erratas.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <cstdint>
#include <iterator>


using ASPI = class SPIAdapterNRF52;


// SPI master on the nRF52840 SPIM peripheral, with EasyDMA and blocking transfers. A transfer waits for EVENTS_END, up to the timeout
// of SetTimeout.
//
// The bus pins are pin numbers (port * 32 + pin). SCK and MOSI are configured as outputs and MISO as an input when the adapter is
// initialised. Chip select is a GPIO given in Parameters::chipSelectPin, driven by the base class, so a chip-select window can hold
// several transfers. The hardware CSN pin is not used.
//
// EasyDMA reads its transmit buffer, and writes its receive buffer, only from RAM (0x20000000 to 0x3FFFFFFF, the EasyDMA address
// range of the nRF52840). A buffer outside RAM is copied through a RAM bounce buffer, so a flash address can be the source of a write.
// Each piece of a transfer is at most bounceBytes long when a bounce buffer, the 0xFF filler or the receive sink is used, and at most
// 0xFFFF bytes (the 16-bit MAXCNT) when both buffers are in RAM. Longer transfers are split into pieces, one EasyDMA transfer each.
//
// The FREQUENCY register allows 125 kHz to 8 MHz on SPIM0, SPIM1 and SPIM2, and up to 32 MHz on SPIM3. SetParameters installs the fastest
// clock at or below maxSpeedHz that the instance allows, and the clock it installed is returned.
//
// Errata 198 (SPIM3): transmit data is corrupted when another master uses the same RAM block. On a chip with the errata (nrf52_errata_198()),
// each SPIM3 transfer writes the RAM blocks its transmit buffer occupies to the block-occupancy register before it starts, and restores the
// register's saved value when it ends. This is the sequence of the nrfx driver (nrfx_spim.c, anomaly_198_enable and anomaly_198_disable), not a
// reading of the Product Specification. The transmit buffer is the one checked, as nrfx does.
//
// Not supported: slave mode, and the asynchronous calls, which return notSupported. The interrupt handler has no work in blocking mode.
//
//   SPIAdapterNRF52 spi(NRF_SPIM3, { .sck = 47, .mosi = 43, .miso = 45 });
class SPIAdapterNRF52 : public SPIAdapter<NRF_SPIM_Type> {
public:
	// The bus pins as pin numbers (port * 32 + pin).
	struct Pins {
		uint32 sck = 0;
		uint32 mosi = 0;
		uint32 miso = 0;
	};


	// The pin numbers from this value up are not pins of the nRF52840 (P0 has 32 pins and P1 has 16).
	static constexpr uint32 pinCount = 48U;

	// The size of each RAM buffer of a staged piece: the transmit bounce buffer, the receive sink and the 0xFF filler.
	static constexpr uint32 bounceBytes = 1024U;

	// The largest count of one EasyDMA transfer: MAXCNT is 16 bits.
	static constexpr uint32 easyDmaMaxBytes = 0xFFFFU;


private:
	struct FrequencyOption {
		uint32 hz;
		uint32 registerValue;
		bool thirdInstanceOnly;
	};


	// The clocks of FREQUENCY, slowest first. SPIM0, SPIM1 and SPIM2 do not take the two fastest.
	static constexpr FrequencyOption frequencyOptions[] = {
		{ 125000U, SPIM_FREQUENCY_FREQUENCY_K125, false },
		{ 250000U, SPIM_FREQUENCY_FREQUENCY_K250, false },
		{ 500000U, SPIM_FREQUENCY_FREQUENCY_K500, false },
		{ 1000000U, SPIM_FREQUENCY_FREQUENCY_M1, false },
		{ 2000000U, SPIM_FREQUENCY_FREQUENCY_M2, false },
		{ 4000000U, SPIM_FREQUENCY_FREQUENCY_M4, false },
		{ 8000000U, SPIM_FREQUENCY_FREQUENCY_M8, false },
		{ 16000000U, SPIM_FREQUENCY_FREQUENCY_M16, true },
		{ 32000000U, SPIM_FREQUENCY_FREQUENCY_M32, true }
	};

	// The RAM of the nRF52840 that EasyDMA reads and writes.
	static constexpr uint32 ramFirstAddress = 0x20000000U;
	static constexpr uint32 ramLastAddress = 0x3FFFFFFFU;

	// Errata 198: the register that holds the RAM blocks the SPIM3 transmit buffer occupies, and the block size and the blocks of the RAM
	// (nrfx_spim.c, anomaly_198_enable). The last block of the nRF52840 RAM, from 0x20010000, is block 8.
	static constexpr uint32 ramBlockRegisterAddress = 0x40000E00U;
	static constexpr uint32 ramBlockBytes = 0x2000U;
	static constexpr uint32 ramBlockLimitAddress = 0x20012000U;
	static constexpr uint32 ramBlockSharedAddress = 0x20010000U;
	static constexpr uint32 ramBlockSharedFlag = 1U << 8;

	// The pin numbers per port, and the wait of a stop: an abort gives the transfer this long to report that it stopped.
	static constexpr uint32 pinsPerPort = 32U;
	static constexpr uint32 stopTimeoutMs = 10U;

	Pins pins{};
	uint32 frequencyValue = SPIM_FREQUENCY_FREQUENCY_M1;
	alignas(4) uint8 transmitBounce[bounceBytes]{};
	alignas(4) uint8 receiveSink[bounceBytes]{};
	alignas(4) uint8 fillBytes[bounceBytes]{};


public:
	SPIAdapterNRF52() {
		FillOnes();
	}


	SPIAdapterNRF52(NRF_SPIM_Type *spim, Pins pinSelection) : SPIAdapter(spim, 0), pins(pinSelection) {
		FillOnes();
	}


	~SPIAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	virtual void AbortReceive() override {
		if(spiHandle != nullptr) {
			spiHandle->TASKS_STOP = SPIM_TASKS_STOP_TASKS_STOP_Trigger;
		}
	}


	virtual void AbortTransmit() override {
		if(spiHandle != nullptr) {
			spiHandle->TASKS_STOP = SPIM_TASKS_STOP_TASKS_STOP_Trigger;
		}
	}


	// Transfers are blocking, so no interrupt of this peripheral is enabled and there is nothing to serve.
	virtual void IrqHandler() override {
	}


	// Turns the SPIM off. The pins stay as they are configured, and the clock and the NVIC line are left to the BSP.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		spiHandle->TASKS_STOP = SPIM_TASKS_STOP_TASKS_STOP_Trigger;
		spiHandle->ENABLE = SPIM_ENABLE_ENABLE_Disabled;
		clockHz = 0;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(parameters.mode == Mode::Slave) {
			return ResultStatus::notSupported;
		}

		if(!IsPin(pins.sck) || !IsPin(pins.mosi) || !IsPin(pins.miso)) {
			return ResultStatus::invalidParameter;
		}

		ConfigurePin(pins.sck, true);
		ConfigurePin(pins.mosi, true);
		ConfigurePin(pins.miso, false);

		// The pin selects and the frequency change only while the peripheral is disabled.
		spiHandle->ENABLE = SPIM_ENABLE_ENABLE_Disabled;
		spiHandle->PSEL.SCK = PinSelect(pins.sck);
		spiHandle->PSEL.MOSI = PinSelect(pins.mosi);
		spiHandle->PSEL.MISO = PinSelect(pins.miso);
		spiHandle->PSEL.CSN = SPIM_PSEL_CSN_CONNECT_Disconnected << SPIM_PSEL_CSN_CONNECT_Pos;
		spiHandle->FREQUENCY = frequencyValue;
		spiHandle->CONFIG = ConfigField();
		spiHandle->ENABLE = SPIM_ENABLE_ENABLE_Enabled;

		return AfterInitialization();
	}


	// The fastest clock at or below maxSpeedHz that this instance allows. With no clock at or below it, the slowest is installed, and
	// the caller compares the clock with its limit.
	uint32 CalculatePrescaler() override {
		const bool thirdInstance = spiHandle == NRF_SPIM3;
		const FrequencyOption* chosen = &frequencyOptions[0];

		for (std::size_t index = std::size(frequencyOptions); index > 0; index--) {
			const FrequencyOption& option = frequencyOptions[index - 1];
			if(option.thirdInstanceOnly && !thirdInstance) {
				continue;
			}

			if(option.hz <= parameters.maxSpeedHz) {
				chosen = &option;
				break;
			}
		}

		frequencyValue = chosen->registerValue;
		return chosen->hz;
	}


	inline virtual ResultStatus WriteByteArray(uint8 *buffer, uint32 size) override {
		return Exchange(buffer, nullptr, size);
	}


	inline virtual ResultStatus ReadByteArray(uint8 *buffer, uint32 size) override {
		return Exchange(nullptr, buffer, size);
	}


	inline virtual ResultStatus WriteReadByteArray(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) override {
		return Exchange(txBuffer, rxBuffer, size);
	}


	virtual ResultStatus WriteByteArrayAsync(uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus ReadByteArrayAsync(uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus WriteReadByteArrayAsync(uint8 *, uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


private:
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


	// The PSEL register of a connected pin: the pin in bits 4 to 0 and the port in bit 5. All four PSEL registers have this layout.
	static uint32 PinSelect(uint32 pinNumber) {
		return (pinNumber % pinsPerPort) | ((pinNumber / pinsPerPort) << SPIM_PSEL_SCK_PORT_Pos);
	}


	// Configures a pin for the peripheral: an output with the input buffer off, or an input with the input buffer on and no pull.
	static void ConfigurePin(uint32 pinNumber, bool output) {
		NRF_GPIO_Type *port = pinNumber < pinsPerPort ? NRF_P0 : NRF_P1;
		const uint32 index = pinNumber % pinsPerPort;
		const uint32 mask = 1U << index;

		if(output) {
			port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
				(GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos);
			port->DIRSET = mask;
		} else {
			port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
				(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos);
			port->DIRCLR = mask;
		}
	}


	// The CONFIG register: CPOL, CPHA and ORDER. SCK idles low for ClockPolarity::Low (CPOL ActiveHigh), and CPHA Leading samples on the
	// first clock edge, which is ClockPhase::Edge1. Modes 0 to 3 are the four combinations of the first two.
	uint32 ConfigField() const {
		uint32 value = SPIM_CONFIG_CPOL_ActiveHigh << SPIM_CONFIG_CPOL_Pos;

		if(parameters.clockPolarity == ClockPolarity::High) {
			value |= SPIM_CONFIG_CPOL_ActiveLow << SPIM_CONFIG_CPOL_Pos;
		}

		if(parameters.clockPhase == ClockPhase::Edge2) {
			value |= SPIM_CONFIG_CPHA_Trailing << SPIM_CONFIG_CPHA_Pos;
		}

		if(parameters.firstBit == FirstBit::LSB) {
			value |= SPIM_CONFIG_ORDER_LsbFirst << SPIM_CONFIG_ORDER_Pos;
		} else {
			value |= SPIM_CONFIG_ORDER_MsbFirst << SPIM_CONFIG_ORDER_Pos;
		}

		return value;
	}


	void FillOnes() {
		for (uint32 index = 0; index < bounceBytes; index++) {
			fillBytes[index] = 0xFF;
		}
	}


	static void CopyBytes(uint8 *destination, const uint8 *source, uint32 count) {
		for (uint32 index = 0; index < count; index++) {
			destination[index] = source[index];
		}
	}


	// One transfer of a buffer pair, in pieces. A null transmit sends 0xFF, and a null receive discards the bytes. The buffers that are not in
	// RAM are copied through the bounce buffers, one piece at a time.
	ResultStatus Exchange(const uint8 *transmit, uint8 *receive, uint32 size) {
		uint32 done = 0;

		while (done < size) {
			const uint32 remaining = size - done;
			const uint8 *transmitPart = transmit == nullptr ? nullptr : transmit + done;
			uint8 *receivePart = receive == nullptr ? nullptr : receive + done;

			const bool transmitInRam = transmitPart == nullptr || IsInRam(AddressOf(transmitPart), remaining);
			const bool receiveInRam = receivePart != nullptr && IsInRam(AddressOf(receivePart), remaining);
			const bool bothInRam = transmitPart != nullptr && receivePart != nullptr && transmitInRam && receiveInRam;

			const uint32 limit = bothInRam ? easyDmaMaxBytes : bounceBytes;
			const uint32 count = remaining < limit ? remaining : limit;

			const uint8 *transmitSource = fillBytes;
			if(transmitPart != nullptr) {
				if(transmitInRam) {
					transmitSource = transmitPart;
				} else {
					CopyBytes(transmitBounce, transmitPart, count);
					transmitSource = transmitBounce;
				}
			}

			uint8 *receiveTarget = receiveSink;
			if(receiveInRam) {
				receiveTarget = receivePart;
			}

			ResultStatus status = Transfer(transmitSource, receiveTarget, count);
			if(status != ResultStatus::ok) {
				return status;
			}

			if(receivePart != nullptr && !receiveInRam) {
				CopyBytes(receivePart, receiveSink, count);
			}

			done += count;
		}

		return ResultStatus::ok;
	}


	// The RAM blocks that the count bytes from address occupy, as one bit per block (nrfx_spim.c, anomaly_198_enable). The first block is
	// found from the address, and the blocks go on until the end of the buffer; the RAM past the last shared block is one bit.
	static uint32 OccupiedRamBlocks(const uint8 *address, uint32 count) {
		const uint32 bufferStart = AddressOf(address);
		const uint32 bufferEnd = bufferStart + count;
		uint32 blockAddress = bufferStart & ~(ramBlockBytes - 1U);
		uint32 blockFlag = 1U << ((blockAddress / ramBlockBytes) & 0xFFFFU);
		uint32 occupiedBlocks = 0;

		if(blockAddress >= ramBlockSharedAddress) {
			occupiedBlocks = ramBlockSharedFlag;
		} else {
			do {
				occupiedBlocks |= blockFlag;
				blockFlag <<= 1;
				blockAddress += ramBlockBytes;
			} while(blockAddress < bufferEnd && blockAddress < ramBlockLimitAddress);
		}

		return occupiedBlocks;
	}


	// Errata 198 is only on the third instance, and only where the MDK says the chip has it.
	static bool UsesRamBlockWorkaround(const NRF_SPIM_Type *instance) {
		return instance == NRF_SPIM3 && nrf52_errata_198();
	}


	static void WriteRamBlockRegister(uint32 value) {
		*reinterpret_cast<volatile uint32 *>(static_cast<std::uintptr_t>(ramBlockRegisterAddress)) = value;
	}


	static uint32 ReadRamBlockRegister() {
		return *reinterpret_cast<volatile uint32 *>(static_cast<std::uintptr_t>(ramBlockRegisterAddress));
	}


	// One EasyDMA transfer of count bytes, at most 0xFFFF. The transmit and receive pointers must be in RAM. Waits for EVENTS_END, up to
	// the timeout; on a timeout the transfer is stopped and timeout is returned. SPIM3 on an errata 198 chip writes the RAM blocks of the
	// transmit buffer before the start and restores the register after the end, as the nrfx driver does.
	ResultStatus Transfer(const uint8 *transmit, uint8 *receive, uint32 count) {
		spiHandle->TXD.PTR = AddressOf(transmit);
		spiHandle->TXD.MAXCNT = count;
		spiHandle->RXD.PTR = AddressOf(receive);
		spiHandle->RXD.MAXCNT = count;

		const bool ramBlockWorkaround = UsesRamBlockWorkaround(spiHandle);
		uint32 savedRamBlocks = 0;
		if(ramBlockWorkaround) {
			savedRamBlocks = ReadRamBlockRegister();
			WriteRamBlockRegister(OccupiedRamBlocks(transmit, count));
		}

		spiHandle->EVENTS_END = 0;
		spiHandle->TASKS_START = SPIM_TASKS_START_TASKS_START_Trigger;

		const uint32 startTick = System::GetTick32();
		while (spiHandle->EVENTS_END == 0) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, timeout)) {
				StopTransfer();
				if(ramBlockWorkaround) {
					WriteRamBlockRegister(savedRamBlocks);
				}

				return ResultStatus::timeout;
			}
		}

		if(ramBlockWorkaround) {
			WriteRamBlockRegister(savedRamBlocks);
		}

		spiHandle->EVENTS_END = 0;
		return ResultStatus::ok;
	}


	// Stops the transfer and waits, for a short time, until the peripheral reports it stopped.
	void StopTransfer() {
		spiHandle->EVENTS_STOPPED = 0;
		spiHandle->TASKS_STOP = SPIM_TASKS_STOP_TASKS_STOP_Trigger;

		const uint32 startTick = System::GetTick32();
		while (spiHandle->EVENTS_STOPPED == 0) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, stopTimeoutMs)) {
				return;
			}
		}
	}
};
