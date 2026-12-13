#pragma once
#include <Adapter/Port/Nordic/Platform.h>
#include <Adapter/UsbDeviceAdapter.h>
#include <nrf52/nrf52_erratas.h>
#include <System/System.h>
#include <cstddef>
#include <cstdint>
#include <span>


using AUsb = class UsbDeviceAdapterNRF52;


// USB device controller on the nRF52840 USBD peripheral, full speed only. The register code is here; the Common device core
// (UsbDevice) decides what the bus traffic means, as the contract in Adapter/UsbDeviceAdapter.h describes.
//
// Supported: control endpoint 0, bulk and interrupt endpoints of numbers 1 to 7 in both directions. Not supported: isochronous
// endpoints (OpenEndpoint() returns notSupported), double-buffered endpoints (notSupported), high speed (SetParameters() returns
// notSupported), and remote wakeup from a non-suspended bus. See the wiki page UsbDeviceAdapterNRF52.md for the sequences.
//
// EasyDMA: one transfer runs at a time, for any endpoint. An IN span may lie anywhere: a span in RAM is sent by DMA from its own
// memory, and a packet of a span outside RAM (flash) is copied by the CPU into one 64-byte RAM bounce buffer first. An OUT packet
// is received into a 64-byte RAM bounce buffer of its endpoint and copied to the caller's buffer by the CPU, so the caller's buffer
// may be anywhere. Every packet is one DMA of at most 64 bytes.
//
// An OUT DMA starts only once the host's data has arrived: EPDATA with the endpoint's OUT bit (endpoints 1 to 7), or EP0DATADONE
// for a host-to-device control request (endpoint 0). The arrival is kept until the transfer is armed.
//
// Power: the port follows POWER's USBDETECTED, USBPWRRDY and USBREMOVED. USBD is enabled only after the VBUS detect (USBDETECTED,
// or VBUSDETECT already set when the port starts), and the pull-up is set only after USBPWRRDY and the USBD READY event.
// USBREMOVED disables USBD. The port needs the 64 MHz crystal (HFXO) running, which System::Init starts.
//
// Interrupts: the application's vectors call IrqHandler() from USBD_IRQHandler and PowerIrqHandler() from POWER_CLOCK_IRQHandler.
// The BSP enables both lines; the port enables the USBD and POWER events it uses.
//
// Errata: the anomalies of the USBD block are applied where the nrf52_errata_N() function of the MDK says the chip is affected.
// Each is a commented block in this file, marked with its number. Errata 223 is not affected on the nRF52840, so its check
// returns false there and its block does nothing; the check runs at run time, so the port is right on any chip the MDK lists.
//
//   UsbDeviceAdapterNRF52 usbAdapter;
class UsbDeviceAdapterNRF52 : public UsbDeviceAdapter {
public:
	// The endpoint numbers of the hardware: IN 0 to 7 and OUT 0 to 7. Endpoint 0 is the control pipe.
	static constexpr uint8 hardwareEndpointCount = 8U;

	// Slots of the transfer table: IN number n is slot n, OUT number n is slot outSlotBase + n. Endpoint 0 has slot 0 (IN) and
	// slot 8 (OUT).
	static constexpr uint8 outSlotBase = 8U;
	static constexpr uint8 slotCount = 16U;

	// The DMA slot of none.
	static constexpr uint8 noDmaSlot = 0xFFU;

	// The EPDATASTATUS bit of IN endpoint n is n, and of OUT endpoint n is epDataOutBit + n.
	static constexpr uint8 epDataOutBit = 16U;

	// The largest packet of the full speed bulk, interrupt and control endpoints, and the size of an OUT bounce buffer.
	static constexpr uint16 maxPacketSizeBytes = 64U;

	// The RAM of the nRF52840 that EasyDMA reads from.
	static constexpr uint32 ramFirstAddress = 0x20000000U;
	static constexpr uint32 ramEndAddress = 0x20040000U;

	// The errata registers the nrfx driver writes around the USBD enable and the remote wakeup. The register at errataUnlockAddress
	// takes the key before and after a write when it reads zero.
	static constexpr uint32 errataUnlockAddress = 0x4006EC00U;
	static constexpr uint32 errataUnlockKey = 0x00009375U;
	static constexpr uint32 errata171Address = 0x4006EC14U;
	static constexpr uint32 errata171Enable = 0x000000C0U;
	static constexpr uint32 errata187211Address = 0x4006ED14U;
	static constexpr uint32 errata187211Enable = 0x00000003U;
	static constexpr uint32 errata166Offset = 0x800U;
	static constexpr uint32 errata166FirstValue = 0x000007E3U;
	static constexpr uint32 errata166SecondValue = 0x00000040U;
	static constexpr uint32 errata199Address = 0x40027C1CU;
	static constexpr uint32 errata199Pending = 0x00000082U;

	// The number of polls for the USBD READY event after ENABLE is written. The event follows within microseconds.
	static constexpr uint32 readyPollLimit = 1000000U;

#ifdef VHAL_NRF52_USBD_PPI_CHAIN
	// The PPI channels of the nRF52840 (PPI_CH[20] in nrf52840.h), and the channel value that keeps the chain off.
	static constexpr uint8 ppiChannelCount = 20U;
	static constexpr uint8 noPpiChannel = 0xFFU;

	// The polls for the end of a chained DMA, when a transfer is released after the chain has started it.
	static constexpr uint32 chainDmaWaitLimit = 100000U;
#endif


private:
	// The state of one direction of one endpoint number. The transfer is armed by StartInTransfer() or StartOutTransfer() and
	// completes with onTransferComplete(). An IN packet has three steps: its DMA (ENDEPIN), the host's acknowledgement (EPDATA, or
	// EP0DATADONE for endpoint 0), and then the next packet. An OUT packet is one DMA (ENDEPOUT).
	struct Slot {
		bool open = false;
		bool stalled = false;
		uint16 maxPacketSize = 0;
		bool armed = false;
		// IN: the packet is in the endpoint's buffer, waiting for the host's acknowledgement.
		bool awaitingAck = false;
		// OUT: the host's data has arrived (EPDATA, or EP0DATADONE on endpoint 0), so the DMA may start. Kept until a DMA uses it.
		bool dataReady = false;
		// Endpoint 0 status stage (IN or OUT, no data): started, and its completion is reported by the next IrqHandler().
		bool statusPending = false;
		// IN: a zero-length packet follows the data (an empty span, or a span that is a multiple of the packet size with the flag).
		bool zeroLengthRequired = false;
		bool zeroLengthDone = false;
		uint32 offset = 0;
		uint32 total = 0;
		const uint8* inData = nullptr;
		uint8* outBuffer = nullptr;
	};


	Slot slots[slotCount]{};
	// The DMA in flight, as a slot, or noDmaSlot. The DMA of an abandoned transfer runs to its end event, which is then ignored.
	uint8 dmaSlot = noDmaSlot;
	bool dmaAbandoned = false;
	uint32 dmaLength = 0;
	alignas(4) uint8 outBounce[hardwareEndpointCount][maxPacketSizeBytes]{};
	// One IN bounce buffer for a packet whose source lies outside RAM (flash). One DMA runs at a time, so one buffer is enough.
	alignas(4) uint8 inBounce[maxPacketSizeBytes]{};

	uint8 address = 0;
	bool hasPendingAddress = false;
	uint8 pendingAddress = 0;
	// The last SETUP was host to device, and it was SET_ADDRESS. The USBD runs the status stage of SET_ADDRESS itself.
	bool setupHostToDevice = false;
	bool setAddressSetup = false;

	bool connectRequested = false;
	bool pullUpApplied = false;
	bool peripheralEnabled = false;
	bool powerReady = false;
	bool usbReady = false;
	bool suspended = false;
	bool resumeSignalling = false;
	bool firstEnable = true;

#ifdef VHAL_NRF52_USBD_PPI_CHAIN
	// The PPI channel of the IN chain, given by the BSP; noPpiChannel keeps the chain off. While chainArmed, the channel is enabled
	// and dmaSlot is reserved for chainSlot: the next packet of that IN endpoint starts by EPDATA, with no CPU (see ArmChain()).
	uint8 ppiChannel = noPpiChannel;
	bool chainArmed = false;
	uint8 chainSlot = noDmaSlot;
#endif


public:
	UsbDeviceAdapterNRF52() = default;


#ifdef VHAL_NRF52_USBD_PPI_CHAIN
	// Gives the PPI channel of the IN chain. The BSP calls it before the device starts, as it gives a pin. Refused (busy) while a chained
	// DMA is armed, and invalidParameter for a channel the chip does not have.
	ResultStatus SetInChainChannel(uint8 channel) {
		if (channel >= ppiChannelCount) {
			return ResultStatus::invalidParameter;
		}

		if (chainArmed) {
			return ResultStatus::busy;
		}

		ppiChannel = channel;
		return ResultStatus::ok;
	}
#endif


	~UsbDeviceAdapterNRF52() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns USBD off and the pull-up off, then the peripheral and the adapter's state. The clock and the interrupt lines stay with the BSP.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		System::CriticalSection(true);
		DisconnectNow();
		DisablePeripheral();
		NRF_POWER->INTENCLR = POWER_INTENCLR_USBDETECTED_Clear | POWER_INTENCLR_USBPWRRDY_Clear | POWER_INTENCLR_USBREMOVED_Clear;
		System::CriticalSection(false);

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// Sets the D+ pull-up once the power and the peripheral are ready. Before that the request waits, and the power events apply it.
	virtual ResultStatus Connect() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		connectRequested = true;
		ApplyPullUp();
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual ResultStatus Disconnect() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		DisconnectNow();
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual bool IsConnected() const override {
		return pullUpApplied;
	}


	// The address takes effect at the status stage. The hardware writes USBADDR for SET_ADDRESS itself: the register is read-only
	// to software, so the port only records the address for its own completion (see HandleEp0DataDone()).
	virtual ResultStatus SetAddress(uint8 newAddress) override {
		if (newAddress > 127U) {
			return ResultStatus::invalidParameter;
		}

		hasPendingAddress = true;
		pendingAddress = newAddress;
		return ResultStatus::ok;
	}


	virtual ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		uint8 number = UsbEndpoint::Number(config.address);
		if (!UsbEndpoint::IsValid(config.address) || UsbEndpoint::IsControl(config.address) || number == 0U) {
			return ResultStatus::invalidParameter;
		}

		if (number >= parameters.endpointCount) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == UsbEndpointType::Control) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == UsbEndpointType::Isochronous) {
			// The port carries no isochronous endpoints (see the wiki page). The hardware has them; this port does not use them.
			return ResultStatus::notSupported;
		}

		if (config.doubleBuffer) {
			if (config.type == UsbEndpointType::Bulk) {
				return ResultStatus::notSupported;
			}
			return ResultStatus::invalidParameter;
		}

		if (config.type == UsbEndpointType::Bulk) {
			if (config.maxPacketSize != 8U && config.maxPacketSize != 16U && config.maxPacketSize != 32U && config.maxPacketSize != 64U) {
				return ResultStatus::invalidParameter;
			}
		} else {
			if (config.maxPacketSize == 0U || config.maxPacketSize > maxPacketSizeBytes) {
				return ResultStatus::invalidParameter;
			}
		}

		uint8 slot = UsbEndpoint::IsIn(config.address) ? number : static_cast<uint8>(outSlotBase + number);

		System::CriticalSection(true);
		if (slots[slot].armed) {
			System::CriticalSection(false);
			return ResultStatus::busy;
		}

		slots[slot].open = true;
		slots[slot].stalled = false;
		slots[slot].maxPacketSize = config.maxPacketSize;
		SetEndpointEnable(config.address, true);
		ResetDataToggle(config.address);
		if (!UsbEndpoint::IsIn(config.address)) {
			ReleaseChain();
			AcceptOut(number);
		}

		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual ResultStatus CloseEndpoint(uint8 endpointAddress) override {
		if (UsbEndpoint::IsControl(endpointAddress)) {
			return ResultStatus::invalidParameter;
		}

		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (!UsbEndpoint::IsValid(endpointAddress) || number >= hardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		uint8 slot = SlotOf(endpointAddress);
		System::CriticalSection(true);
		if (!slots[slot].open) {
			System::CriticalSection(false);
			return ResultStatus::notExist;
		}

		AbandonSlot(slot);
		slots[slot].open = false;
		slots[slot].stalled = false;
		slots[slot].dataReady = false;
		SetEndpointEnable(endpointAddress, false);
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual void CloseAllEndpoints() override {
		for (uint8 number = 1U; number < hardwareEndpointCount; number++) {
			CloseEndpoint(UsbEndpoint::MakeIn(number));
			CloseEndpoint(UsbEndpoint::MakeOut(number));
		}
	}


	// The data may lie anywhere: a packet from RAM is DMA'd from the span, and a packet from flash is copied to a RAM bounce buffer
	// first (see StartDma()). An empty span on endpoint 0 is the status stage (see StartEp0Status()).
	virtual ResultStatus StartInTransfer(uint8 endpointAddress, std::span<const uint8> data, bool sendZeroLengthPacket) override {
		if (!UsbEndpoint::IsIn(endpointAddress)) {
			return ResultStatus::invalidParameter;
		}

		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (!pullUpApplied) {
			return ResultStatus::notReady;
		}

		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (number >= hardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		uint8 slot = number;
		System::CriticalSection(true);
		if (!slots[slot].open) {
			System::CriticalSection(false);
			return ResultStatus::notExist;
		}

		if (slots[slot].armed) {
			System::CriticalSection(false);
			return ResultStatus::busy;
		}

		Slot& state = slots[slot];
		state.armed = true;
		state.awaitingAck = false;
		state.inData = data.data();
		state.outBuffer = nullptr;
		state.offset = 0;
		state.total = static_cast<uint32>(data.size());
		state.zeroLengthDone = false;
		state.zeroLengthRequired = (state.total == 0U) || (sendZeroLengthPacket && (state.total % state.maxPacketSize) == 0U);

		if (number == 0U && state.total == 0U) {
			StartEp0Status(slot);
		} else {
			ServiceDma();
		}

		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// Endpoint 0 OUT accepts its data stage through TASKS_EP0RCVOUT, which the transfer starts with. Every packet is one DMA into
	// the endpoint's bounce buffer, copied to the caller's buffer when it has arrived.
	virtual ResultStatus StartOutTransfer(uint8 endpointAddress, std::span<uint8> buffer) override {
		if (UsbEndpoint::IsIn(endpointAddress)) {
			return ResultStatus::invalidParameter;
		}

		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (!pullUpApplied) {
			return ResultStatus::notReady;
		}

		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (number >= hardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		uint8 slot = static_cast<uint8>(outSlotBase + number);
		System::CriticalSection(true);
		if (!slots[slot].open) {
			System::CriticalSection(false);
			return ResultStatus::notExist;
		}

		if (slots[slot].armed) {
			System::CriticalSection(false);
			return ResultStatus::busy;
		}

		Slot& state = slots[slot];
		state.armed = true;
		state.awaitingAck = false;
		state.inData = nullptr;
		state.outBuffer = buffer.data();
		state.offset = 0;
		state.total = static_cast<uint32>(buffer.size());

		if (number == 0U && state.total == 0U) {
			StartEp0Status(slot);
		} else {
			if (number == 0U) {
				NRF_USBD->TASKS_EP0RCVOUT = USBD_TASKS_EP0RCVOUT_TASKS_EP0RCVOUT_Trigger;
			}

			ServiceDma();
		}
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// Endpoint 0 has one halt for both directions. The hardware keeps it until the next SETUP, which the port clears.
	virtual ResultStatus Stall(uint8 endpointAddress) override {
		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (!UsbEndpoint::IsValid(endpointAddress) || number >= hardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		System::CriticalSection(true);
		if (UsbEndpoint::IsControl(endpointAddress)) {
			AbandonSlot(0);
			AbandonSlot(outSlotBase);
			slots[0].stalled = true;
			NRF_USBD->TASKS_EP0STALL = USBD_TASKS_EP0STALL_TASKS_EP0STALL_Trigger;
			System::CriticalSection(false);
			return ResultStatus::ok;
		}

		uint8 slot = SlotOf(endpointAddress);
		if (!slots[slot].open) {
			System::CriticalSection(false);
			return ResultStatus::notExist;
		}

		AbandonSlot(slot);
		slots[slot].stalled = true;
		WriteEndpointStall(endpointAddress, true);
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual ResultStatus ClearStall(uint8 endpointAddress) override {
		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (!UsbEndpoint::IsValid(endpointAddress) || number >= hardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		System::CriticalSection(true);
		if (UsbEndpoint::IsControl(endpointAddress)) {
			slots[0].stalled = false;
			slots[outSlotBase].stalled = false;
			System::CriticalSection(false);
			return ResultStatus::ok;
		}

		uint8 slot = SlotOf(endpointAddress);
		if (!slots[slot].open) {
			System::CriticalSection(false);
			return ResultStatus::notExist;
		}

		bool wasStalled = slots[slot].stalled;
		slots[slot].stalled = false;
		WriteEndpointStall(endpointAddress, false);
		ResetDataToggle(endpointAddress);
		if (wasStalled && !UsbEndpoint::IsIn(endpointAddress)) {
			ReleaseChain();
			AcceptOut(number);
		}

		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual bool IsStalled(uint8 endpointAddress) const override {
		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (!UsbEndpoint::IsValid(endpointAddress) || number >= hardwareEndpointCount) {
			return false;
		}

		if (UsbEndpoint::IsControl(endpointAddress)) {
			return slots[0].stalled;
		}

		return slots[SlotOf(endpointAddress)].stalled;
	}


	// Drives resume on D+/D- and ends it at the next start-of-frame, which the host sends once it resumes. The errata 171 register
	// is written for the duration, as the nrfx driver does.
	virtual ResultStatus RemoteWakeup() override {
		if (!suspended) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		suspended = false;
		resumeSignalling = true;
		NRF_USBD->LOWPOWER = USBD_LOWPOWER_LOWPOWER_ForceNormal;
		if (nrf52_errata_171()) {
			WriteErrataRegister(errata171Address, errata171Enable);
		}

		NRF_USBD->DPDMVALUE = USBD_DPDMVALUE_STATE_Resume;
		NRF_USBD->TASKS_DPDMDRIVE = USBD_TASKS_DPDMDRIVE_TASKS_DPDMDRIVE_Trigger;
		NRF_USBD->INTENSET = USBD_INTENSET_SOF_Msk;
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	virtual uint16 GetFrameNumber() const override {
		return static_cast<uint16>(NRF_USBD->FRAMECNTR & 0x7FFU);
	}


	// Serves every event of the USBD block. The application calls it from USBD_IRQHandler. Endpoint 0's SETUP is served last, so
	// the completions the hardware finished before the SETUP come first (see the contract).
	virtual void IrqHandler() override {
		if (NRF_USBD->EVENTS_USBRESET != 0U) {
			NRF_USBD->EVENTS_USBRESET = 0U;
			HandleBusReset();
		}

		for (uint8 number = 0U; number < hardwareEndpointCount; number++) {
			if (NRF_USBD->EVENTS_ENDEPIN[number] != 0U) {
				NRF_USBD->EVENTS_ENDEPIN[number] = 0U;
				ServeChainAckBeforeDmaEnd(number);
				HandleInDmaEnd(number);
			}
		}

		for (uint8 number = 0U; number < hardwareEndpointCount; number++) {
			if (NRF_USBD->EVENTS_ENDEPOUT[number] != 0U) {
				NRF_USBD->EVENTS_ENDEPOUT[number] = 0U;
				HandleOutDmaEnd(number);
			}
		}

		if (NRF_USBD->EVENTS_EP0DATADONE != 0U) {
			NRF_USBD->EVENTS_EP0DATADONE = 0U;
			HandleEp0DataDone();
		}

		if (NRF_USBD->EVENTS_EPDATA != 0U) {
			NRF_USBD->EVENTS_EPDATA = 0U;
			HandleEpData();
		}

		if (NRF_USBD->EVENTS_USBEVENT != 0U) {
			NRF_USBD->EVENTS_USBEVENT = 0U;
			HandleUsbEvent();
		}

		if (NRF_USBD->EVENTS_SOF != 0U) {
			NRF_USBD->EVENTS_SOF = 0U;
			HandleStartOfFrame();
		}

		ReportStatusCompletion();
		ServiceDma();

		if (NRF_USBD->EVENTS_EP0SETUP != 0U) {
			NRF_USBD->EVENTS_EP0SETUP = 0U;
			HandleSetup();
		}
	}


	// Serves the POWER events of the USB supply. The application calls it from POWER_CLOCK_IRQHandler; the clock events of that
	// vector are not used by the port.
	void PowerIrqHandler() {
		if (NRF_POWER->EVENTS_USBDETECTED != 0U) {
			NRF_POWER->EVENTS_USBDETECTED = 0U;
			if (!peripheralEnabled) {
				EnablePeripheral();
			}
		}

		if (NRF_POWER->EVENTS_USBPWRRDY != 0U) {
			NRF_POWER->EVENTS_USBPWRRDY = 0U;
			powerReady = true;
			ApplyPullUp();
		}

		if (NRF_POWER->EVENTS_USBREMOVED != 0U) {
			NRF_POWER->EVENTS_USBREMOVED = 0U;
			DisablePeripheral();
		}
	}


protected:
	// Turns the power events on, enables USBD when the supply is already there, and clears the state the bootloader left (the
	// pull-up, the peripheral, the events and the NVIC pending bit), as the contract's start sequence asks.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.endpointCount == 0U || parameters.endpointCount > hardwareEndpointCount) {
			return ResultStatus::invalidParameter;
		}

		if (parameters.highSpeed) {
			return ResultStatus::notSupported;
		}

		if ((NRF_CLOCK->HFCLKSTAT & CLOCK_HFCLKSTAT_STATE_Msk) == 0U) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		NRF_USBD->USBPULLUP = USBD_USBPULLUP_CONNECT_Disabled;
		NRF_USBD->ENABLE = USBD_ENABLE_ENABLE_Disabled;
		ClearUsbdEvents();
		NVIC_ClearPendingIRQ(USBD_IRQn);
		NVIC_ClearPendingIRQ(POWER_CLOCK_IRQn);
		NRF_POWER->EVENTS_USBDETECTED = 0U;
		NRF_POWER->EVENTS_USBPWRRDY = 0U;
		NRF_POWER->EVENTS_USBREMOVED = 0U;

		for (uint8 slot = 0U; slot < slotCount; slot++) {
			slots[slot] = Slot{};
		}

		dmaSlot = noDmaSlot;
		dmaAbandoned = false;
		hasPendingAddress = false;
		setupHostToDevice = false;
		setAddressSetup = false;
		address = 0U;
		connectRequested = false;
		pullUpApplied = false;
		peripheralEnabled = false;
		powerReady = false;
		usbReady = false;
		suspended = false;
		resumeSignalling = false;
		firstEnable = true;
#ifdef VHAL_NRF52_USBD_PPI_CHAIN
		chainArmed = false;
		chainSlot = noDmaSlot;
#endif

		slots[0].open = true;
		slots[0].maxPacketSize = ControlMaxPacketSize;
		slots[outSlotBase].open = true;
		slots[outSlotBase].maxPacketSize = ControlMaxPacketSize;

		NRF_USBD->EPINEN = 1U;
		NRF_USBD->EPOUTEN = 1U;
		NRF_USBD->INTENSET = USBD_INTENSET_USBRESET_Msk | USBD_INTENSET_EP0SETUP_Msk | USBD_INTENSET_EP0DATADONE_Msk |
			USBD_INTENSET_EPDATA_Msk | USBD_INTENSET_USBEVENT_Msk;
		for (uint8 number = 0U; number < hardwareEndpointCount; number++) {
			NRF_USBD->INTENSET = (1UL << (USBD_INTEN_ENDEPIN0_Pos + number)) | (1UL << (USBD_INTEN_ENDEPOUT0_Pos + number));
		}

		if (parameters.startOfFrameEvents) {
			NRF_USBD->INTENSET = USBD_INTENSET_SOF_Msk;
		}

		NRF_POWER->INTENSET = POWER_INTENSET_USBDETECTED_Msk | POWER_INTENSET_USBPWRRDY_Msk | POWER_INTENSET_USBREMOVED_Msk;

		if ((NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0U) {
			EnablePeripheral();
			if ((NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_OUTPUTRDY_Msk) != 0U) {
				powerReady = true;
			}
		}

		System::CriticalSection(false);
		return AfterInitialization();
	}


private:
	static uint8 SlotOf(uint8 endpointAddress) {
		uint8 number = UsbEndpoint::Number(endpointAddress);
		if (UsbEndpoint::IsIn(endpointAddress)) {
			return number;
		}

		return static_cast<uint8>(outSlotBase + number);
	}


	// True when every byte of data is in RAM, so EasyDMA can read it.
	static bool IsInRam(std::span<const uint8> data) {
		if (data.empty()) {
			return true;
		}

		uint32 first = static_cast<uint32>(reinterpret_cast<uintptr_t>(data.data()));
		uint32 length = static_cast<uint32>(data.size());
		return first >= ramFirstAddress && first < ramEndAddress && length <= (ramEndAddress - first);
	}


	// Writes an errata register under the unlock sequence of the nrfx driver. The caller is in a critical section.
	static void WriteErrataRegister(uint32 registerAddress, uint32 value) {
		volatile uint32* unlock = reinterpret_cast<volatile uint32*>(errataUnlockAddress);
		volatile uint32* target = reinterpret_cast<volatile uint32*>(registerAddress);
		if (*unlock == 0U) {
			*unlock = errataUnlockKey;
			*target = value;
			*unlock = errataUnlockKey;
		} else {
			*target = value;
		}
	}


	// Errata 187 and 211, the begin and end of the block the nrfx driver guards. The register is set before the enable and cleared
	// at the disable (errata 211 holds it while USBD is on).
	static void Begin187211() {
		System::CriticalSection(true);
		WriteErrataRegister(errata187211Address, errata187211Enable);
		System::CriticalSection(false);
	}


	static void End187211() {
		System::CriticalSection(true);
		WriteErrataRegister(errata187211Address, 0U);
		System::CriticalSection(false);
	}


	// Errata 171, the begin and end of the enable and the disable.
	static void Begin171() {
		System::CriticalSection(true);
		WriteErrataRegister(errata171Address, errata171Enable);
		System::CriticalSection(false);
	}


	static void End171() {
		System::CriticalSection(true);
		WriteErrataRegister(errata171Address, 0U);
		System::CriticalSection(false);
	}


	// Errata 199: while EasyDMA runs, the register at errata199Address holds a pending value, and it is cleared when the DMA ends.
	static void Errata199DmaPending() {
		if (nrf52_errata_199()) {
			*reinterpret_cast<volatile uint32*>(errata199Address) = errata199Pending;
		}
	}


	static void Errata199DmaDone() {
		if (nrf52_errata_199()) {
			*reinterpret_cast<volatile uint32*>(errata199Address) = 0U;
		}
	}


	// Writes the enable of an endpoint number in EPINEN or EPOUTEN. Endpoint 0 is always enabled.
	static void SetEndpointEnable(uint8 endpointAddress, bool enable) {
		uint8 number = UsbEndpoint::Number(endpointAddress);
		uint32 bit = 1UL << number;
		if (UsbEndpoint::IsIn(endpointAddress)) {
			if (enable) {
				NRF_USBD->EPINEN |= bit;
			} else {
				NRF_USBD->EPINEN &= ~bit;
			}
		} else {
			if (enable) {
				NRF_USBD->EPOUTEN |= bit;
			} else {
				NRF_USBD->EPOUTEN &= ~bit;
			}
		}
	}


	// An OUT endpoint of 1 to 7 takes its first packet only after SIZE.EPOUT[n] is written, as nrfx does when it enables an OUT
	// endpoint or clears its halt (nrfx_usbd_transfer_out_drop). The read-back makes sure the write has reached the peripheral.
	static void AcceptOut(uint8 number) {
		NRF_USBD->SIZE.EPOUT[number] = 0U;
		static_cast<void>(NRF_USBD->SIZE.EPOUT[number]);
	}


	// Sets or clears the halt of one endpoint in the hardware. Endpoint 0 uses TASKS_EP0STALL instead.
	static void WriteEndpointStall(uint8 endpointAddress, bool stall) {
		uint32 ioBit = UsbEndpoint::IsIn(endpointAddress) ? USBD_EPSTALL_IO_In : USBD_EPSTALL_IO_Out;
		uint32 stallValue = stall ? USBD_EPSTALL_STALL_Stall : USBD_EPSTALL_STALL_UnStall;
		NRF_USBD->EPSTALL = (stallValue << USBD_EPSTALL_STALL_Pos) | (ioBit << USBD_EPSTALL_IO_Pos) |
			(static_cast<uint32>(UsbEndpoint::Number(endpointAddress)) << USBD_EPSTALL_EP_Pos);
	}


	// Resets the data toggle of an endpoint to DATA0, as the contract asks after an open and a clear.
	static void ResetDataToggle(uint8 endpointAddress) {
		uint32 ioBit = UsbEndpoint::IsIn(endpointAddress) ? USBD_DTOGGLE_IO_In : USBD_DTOGGLE_IO_Out;
		NRF_USBD->DTOGGLE = (USBD_DTOGGLE_VALUE_Data0 << USBD_DTOGGLE_VALUE_Pos) | (ioBit << USBD_DTOGGLE_IO_Pos) |
			static_cast<uint32>(UsbEndpoint::Number(endpointAddress));
	}


	static void ClearUsbdEvents() {
		NRF_USBD->EVENTS_USBRESET = 0U;
		NRF_USBD->EVENTS_STARTED = 0U;
		NRF_USBD->EVENTS_EP0DATADONE = 0U;
		NRF_USBD->EVENTS_EPDATA = 0U;
		NRF_USBD->EVENTS_USBEVENT = 0U;
		NRF_USBD->EVENTS_EP0SETUP = 0U;
		NRF_USBD->EVENTS_SOF = 0U;
		for (uint8 number = 0U; number < hardwareEndpointCount; number++) {
			NRF_USBD->EVENTS_ENDEPIN[number] = 0U;
			NRF_USBD->EVENTS_ENDEPOUT[number] = 0U;
		}
	}


	// Stops the transfer of a slot without an event. A DMA of the slot that is in flight runs to its end, which is then ignored.
	void AbandonSlot(uint8 slot) {
		slots[slot].armed = false;
		slots[slot].awaitingAck = false;
		slots[slot].statusPending = false;
		AbandonChain(slot);
		if (dmaSlot == slot) {
			dmaAbandoned = true;
		}
	}


	// Drops every transfer without an event.
	void AbandonAllSlots() {
		for (uint8 slot = 0U; slot < slotCount; slot++) {
			AbandonSlot(slot);
		}
	}


#ifdef VHAL_NRF52_USBD_PPI_CHAIN
	// True while the chain reserves dmaSlot. ServiceDma() starts another slot's DMA only after the reservation is released.
	bool IsChainArmed() const {
		return chainArmed;
	}


	// True when an EPDATA of this IN endpoint is the chain's: the channel is armed on it, so the ACK has started the next packet.
	bool ChainOwnsAck(uint8 number) const {
		return chainArmed && chainSlot == number;
	}


	// Enables or disables the PPI channel of the chain. The read-back makes sure the write has reached the peripheral (see AcceptOut()).
	void EnableChainChannel(bool enable) {
		uint32 bit = 1UL << ppiChannel;
		if (enable) {
			NRF_PPI->CHENSET = bit;
		} else {
			NRF_PPI->CHENCLR = bit;
		}

		__DSB();
		static_cast<void>(NRF_PPI->CHEN);
	}


	// Turns the chain off. The channel is disabled before anything else, so no later EPDATA starts a DMA.
	void DisarmChain() {
		EnableChainChannel(false);
		chainArmed = false;
	}


	// Clears the ACK of an IN endpoint: its EPDATASTATUS bit and the EPDATA event. The chain is armed only while no other endpoint can
	// raise EPDATA (see ChainCanArm()), so the event belongs to this endpoint.
	static void ClearInAck(uint8 number) {
		NRF_USBD->EPDATASTATUS = 1UL << number;
		NRF_USBD->EVENTS_EPDATA = 0U;
	}


	// The chain's ACK has been seen, and the channel has started the next packet. The ACK of the packet before is accounted for here; the
	// end of the next packet is accounted for by HandleInDmaEnd().
	void ConsumeChainAck(uint8 number) {
		DisarmChain();
		ClearInAck(number);
		slots[number].awaitingAck = false;
	}


	// The ENDEPIN of the chained packet and the ACK of the packet before it can be pending in one interrupt. The ACK must be accounted for
	// first, or the end of the next packet would be taken for the ACK's packet.
	void ServeChainAckBeforeDmaEnd(uint8 number) {
		if (!ChainOwnsAck(number)) {
			return;
		}

		if ((NRF_USBD->EPDATASTATUS & (1UL << number)) == 0U && NRF_USBD->EVENTS_EPDATA == 0U) {
			return;
		}

		ConsumeChainAck(number);
	}


	// The chain can arm on an IN endpoint only when that endpoint is the only source of EPDATA. No other IN endpoint may have a transfer
	// armed, and no OUT endpoint of 1 to 7 may be open, because an open one has SIZE.EPOUT written and takes data (see AcceptOut()).
	// Endpoint 0 is acknowledged by EP0DATADONE, not EPDATA (see HandleEp0DataDone()). The next packet must be a data packet in RAM.
	bool ChainCanArm(uint8 number) const {
		if (number == 0U || chainArmed || dmaSlot != noDmaSlot) {
			return false;
		}

		const Slot& state = slots[number];
		if (!state.armed || !state.awaitingAck || state.stalled || state.offset >= state.total) {
			return false;
		}

		uint32 remaining = state.total - state.offset;
		uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
		if (!IsInRam(std::span<const uint8>(state.inData + state.offset, length))) {
			return false;
		}

		for (uint8 other = 1U; other < hardwareEndpointCount; other++) {
			if (other != number && slots[other].armed) {
				return false;
			}

			if (slots[outSlotBase + other].open) {
				return false;
			}
		}

		// An ACK that is already in is served by the CPU path. The channel would not start the packet for it.
		return NRF_USBD->EVENTS_EPDATA == 0U && (NRF_USBD->EPDATASTATUS & (1UL << number)) == 0U;
	}


	// Arms the chain for the next packet of an IN endpoint, after the packet's DMA has ended and before its host ACK. The channel starts the
	// DMA on EPDATA, so the packet goes out with no CPU. The errata 199 DMA pending value is written here, as the start of that DMA (see
	// Errata199DmaPending()). The packet's registers are latched only by STARTEPIN, so writing them while the packet waits is safe.
	void ArmChain(uint8 number) {
		if (ppiChannel == noPpiChannel || !ChainCanArm(number)) {
			return;
		}

		Slot& state = slots[number];
		uint32 remaining = state.total - state.offset;
		uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
		const uint8* source = state.inData + state.offset;
		NRF_USBD->EVENTS_STARTED = 0U;
		NRF_USBD->EPIN[number].PTR = static_cast<uint32>(reinterpret_cast<uintptr_t>(source));
		NRF_USBD->EPIN[number].MAXCNT = length;
		NRF_PPI->CH[ppiChannel].EEP = static_cast<uint32>(reinterpret_cast<uintptr_t>(&NRF_USBD->EVENTS_EPDATA));
		NRF_PPI->CH[ppiChannel].TEP = static_cast<uint32>(reinterpret_cast<uintptr_t>(&NRF_USBD->TASKS_STARTEPIN[number]));
		Errata199DmaPending();
		chainArmed = true;
		chainSlot = number;
		dmaSlot = number;
		dmaLength = length;
		dmaAbandoned = false;
		EnableChainChannel(true);

		if (NRF_USBD->EVENTS_EPDATA == 0U && (NRF_USBD->EPDATASTATUS & (1UL << number)) == 0U) {
			return;
		}

		// The ACK came in around the enable, so the channel may or may not have started the DMA. The STARTEPIN capture raises
		// EVENTS_STARTED (MDK nrf52840.h, USBD EVENTS_STARTED), and that tells the two apart. The channel is disabled either way.
		bool started = NRF_USBD->EVENTS_STARTED != 0U;
		DisarmChain();
		if (started) {
			ClearInAck(number);
			state.awaitingAck = false;
			return;
		}

		dmaSlot = noDmaSlot;
		dmaLength = 0U;
		Errata199DmaDone();
	}


	// Abandons the chain of a slot (close, stall, bus reset, disconnect, disable). The channel is disabled first. When the channel has
	// started the packet, its DMA runs to its end, and AbandonSlot() marks that DMA abandoned.
	void AbandonChain(uint8 slot) {
		if (!chainArmed || chainSlot != slot) {
			return;
		}

		DisarmChain();
		if (NRF_USBD->EVENTS_STARTED != 0U) {
			ClearInAck(slot);
			return;
		}

		dmaSlot = noDmaSlot;
		dmaLength = 0U;
		Errata199DmaDone();
	}


	// Releases the chain before another DMA of the USBD starts, and before the event sources of EPDATA change (suspend, OUT opened, stall
	// cleared). When the channel has not started the packet, the reservation is dropped, and the packet waits for the CPU path as before.
	// When it has, its ACK is accounted for, and the DMA's end is waited for (bounded), so the slot is free after the call.
	void ReleaseChain() {
		if (!chainArmed) {
			return;
		}

		uint8 slot = chainSlot;
		DisarmChain();
		if (NRF_USBD->EVENTS_STARTED == 0U) {
			dmaSlot = noDmaSlot;
			dmaLength = 0U;
			Errata199DmaDone();
			return;
		}

		ClearInAck(slot);
		slots[slot].awaitingAck = false;
		uint32 poll = 0U;
		while (NRF_USBD->EVENTS_ENDEPIN[slot] == 0U && poll < chainDmaWaitLimit) {
			poll++;
		}

		if (NRF_USBD->EVENTS_ENDEPIN[slot] != 0U) {
			NRF_USBD->EVENTS_ENDEPIN[slot] = 0U;
			static_cast<void>(ConcludeInDma(slot));
			return;
		}

		// The DMA did not end in time. It is abandoned, and its late end is ignored (see ConcludeInDma()).
		dmaAbandoned = true;
	}
#else
	bool IsChainArmed() const {
		return false;
	}


	bool ChainOwnsAck(uint8) const {
		return false;
	}


	void ConsumeChainAck(uint8) {
	}


	void ServeChainAckBeforeDmaEnd(uint8) {
	}


	void ArmChain(uint8) {
	}


	void AbandonChain(uint8) {
	}


	void ReleaseChain() {
	}
#endif


	// Starts the DMA of the next transfer that can run, lowest slot first, so endpoint 0 IN comes first. Only one DMA runs at a time, and
	// an armed chain holds the DMA slot of its endpoint, so the chain is released before another slot's DMA starts.
	void ServiceDma() {
		if (dmaSlot != noDmaSlot && !IsChainArmed()) {
			return;
		}

		for (uint8 slot = 0U; slot < slotCount; slot++) {
			if (CanStartDma(slot)) {
				ReleaseChain();
				if (dmaSlot != noDmaSlot) {
					return;
				}

				StartDma(slot);
				return;
			}
		}
	}


	bool CanStartDma(uint8 slot) const {
		const Slot& state = slots[slot];
		if (!state.armed || state.statusPending) {
			return false;
		}

		if (slot >= outSlotBase) {
			return state.dataReady;
		}

		if (state.awaitingAck) {
			return false;
		}

		if (state.offset < state.total) {
			return true;
		}

		return state.zeroLengthRequired && !state.zeroLengthDone;
	}


	void StartDma(uint8 slot) {
		Slot& state = slots[slot];
		Errata199DmaPending();
		dmaSlot = slot;
		dmaAbandoned = false;

		if (slot < outSlotBase) {
			uint32 remaining = state.total - state.offset;
			uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
			const uint8* source = state.inData + state.offset;
			dmaLength = length;
			// A packet outside RAM (flash) is copied to the bounce buffer, and the DMA reads the copy.
			if (!IsInRam(std::span<const uint8>(source, length))) {
				for (uint32 index = 0U; index < length; index++) {
					inBounce[index] = source[index];
				}

				source = inBounce;
			}

			NRF_USBD->EPIN[slot].PTR = static_cast<uint32>(reinterpret_cast<uintptr_t>(source));
			NRF_USBD->EPIN[slot].MAXCNT = length;
			NRF_USBD->TASKS_STARTEPIN[slot] = USBD_TASKS_STARTEPIN_TASKS_STARTEPIN_Trigger;
			return;
		}

		uint8 number = static_cast<uint8>(slot - outSlotBase);
		state.dataReady = false;
		dmaLength = 0U;
		NRF_USBD->EPOUT[number].PTR = static_cast<uint32>(reinterpret_cast<uintptr_t>(outBounce[number]));
		// The DMA moves the bytes the packet brought, which SIZE.EPOUT[n] holds, as nrfx does (nrfx_usbd_epout_size_get).
		uint32 received = NRF_USBD->SIZE.EPOUT[number];
		NRF_USBD->EPOUT[number].MAXCNT = received < state.maxPacketSize ? received : state.maxPacketSize;
		NRF_USBD->TASKS_STARTEPOUT[number] = USBD_TASKS_STARTEPOUT_TASKS_STARTEPOUT_Trigger;
	}


	// Accounts for the end of the DMA of an IN packet: the packet's length counts once the DMA has run. Returns true when the packet
	// was accounted for, which is the only case in which the next packet may be chained.
	bool ConcludeInDma(uint8 number) {
		Errata199DmaDone();
		if (dmaSlot != number) {
			return false;
		}

		dmaSlot = noDmaSlot;
		if (dmaAbandoned) {
			dmaAbandoned = false;
			return false;
		}

		Slot& state = slots[number];
		if (dmaLength == 0U) {
			state.zeroLengthDone = true;
		} else {
			state.offset += dmaLength;
		}

		state.awaitingAck = true;
		return true;
	}


	// ENDEPIN of an IN endpoint: its packet is in the endpoint's buffer. Then the next packet may start by EPDATA (see ArmChain()).
	void HandleInDmaEnd(uint8 number) {
		if (ConcludeInDma(number)) {
			ArmChain(number);
		}
	}


	// ENDEPOUT of an OUT endpoint: a packet of up to one packet size is in the bounce buffer. It is copied out when it fits. A packet
	// that does not fit is dropped whole with DataOverrun, and the transfer completes with the bytes stored before it.
	void HandleOutDmaEnd(uint8 number) {
		Errata199DmaDone();
		uint8 slot = static_cast<uint8>(outSlotBase + number);
		if (dmaSlot != slot) {
			return;
		}

		dmaSlot = noDmaSlot;
		if (dmaAbandoned) {
			dmaAbandoned = false;
			return;
		}

		Slot& state = slots[slot];
		if (!state.armed) {
			return;
		}

		uint32 amount = NRF_USBD->EPOUT[number].AMOUNT;
		uint32 room = state.total - state.offset;
		if (amount > room) {
			CallError(Error::DataOverrun);
			state.armed = false;
			CallTransferComplete(UsbEndpoint::MakeOut(number), state.offset);
			ServiceDma();
			return;
		}

		for (uint32 index = 0U; index < amount; index++) {
			state.outBuffer[state.offset + index] = outBounce[number][index];
		}

		state.offset += amount;
		if (number == 0U && state.offset < state.total) {
			NRF_USBD->TASKS_EP0RCVOUT = USBD_TASKS_EP0RCVOUT_TASKS_EP0RCVOUT_Trigger;
		}

		if (state.offset == state.total || amount < state.maxPacketSize) {
			state.armed = false;
			CallTransferComplete(UsbEndpoint::MakeOut(number), state.offset);
		}

		ServiceDma();
	}


	// EPDATA for endpoints 1 to 7. An IN bit is the host's acknowledgement of an IN packet: the DMA's end is served first when it has
	// not been, which the nrfx driver does too for the same race. An OUT bit means the host's data has arrived, so that endpoint's
	// OUT slot may start its DMA. The flag is kept until a DMA uses it, because the data can arrive before the transfer is armed.
	void HandleEpData() {
		uint32 status = NRF_USBD->EPDATASTATUS;
		NRF_USBD->EPDATASTATUS = status;
		for (uint8 number = 1U; number < hardwareEndpointCount; number++) {
			if ((status & (1UL << (epDataOutBit + number))) != 0U) {
				slots[outSlotBase + number].dataReady = true;
			}

			if ((status & (1UL << number)) == 0U) {
				continue;
			}

			// The chain's ACK: the channel has started the next packet already, so only the acknowledgement is accounted for. The DMA's
			// end of that packet is served later, by the ENDEPIN of the loop in IrqHandler().
			if (ChainOwnsAck(number)) {
				ConsumeChainAck(number);
				continue;
			}

			if (NRF_USBD->EVENTS_ENDEPIN[number] != 0U) {
				NRF_USBD->EVENTS_ENDEPIN[number] = 0U;
				static_cast<void>(ConcludeInDma(number));
			}

			AcknowledgeIn(number);
		}
	}


	void AcknowledgeIn(uint8 number) {
		Slot& state = slots[number];
		if (!state.armed || !state.awaitingAck) {
			return;
		}

		state.awaitingAck = false;
		if (state.offset == state.total && (!state.zeroLengthRequired || state.zeroLengthDone)) {
			// A transfer ends with its last packet, and no chain is armed for that packet, so this only keeps the release honest.
			ReleaseChain();
			state.armed = false;
			CallTransferComplete(UsbEndpoint::MakeIn(number), state.total);
		}

		ServiceDma();
	}


	// EP0DATADONE. For a host-to-device control request it is the host's data of the OUT stage: the OUT slot is ready for its DMA
	// (a data stage that is not armed yet keeps no flag, as the port does not wait for it). Otherwise it is the acknowledgement of
	// an IN packet. A status stage does not wait for this event: its completion comes from ReportStatusCompletion().
	void HandleEp0DataDone() {
		Slot& outState = slots[outSlotBase];
		if (setupHostToDevice && outState.armed) {
			outState.dataReady = true;
			return;
		}

		AcknowledgeIn(0U);
	}


	void HandleSetup() {
		AbandonSlot(0U);
		AbandonSlot(outSlotBase);
		slots[0].stalled = false;
		slots[outSlotBase].stalled = false;
		slots[outSlotBase].dataReady = false;
		hasPendingAddress = false;

		UsbSetupBytes setup{};
		setup.bytes[0] = static_cast<uint8>(NRF_USBD->BMREQUESTTYPE);
		setup.bytes[1] = static_cast<uint8>(NRF_USBD->BREQUEST);
		setup.bytes[2] = static_cast<uint8>(NRF_USBD->WVALUEL);
		setup.bytes[3] = static_cast<uint8>(NRF_USBD->WVALUEH);
		setup.bytes[4] = static_cast<uint8>(NRF_USBD->WINDEXL);
		setup.bytes[5] = static_cast<uint8>(NRF_USBD->WINDEXH);
		setup.bytes[6] = static_cast<uint8>(NRF_USBD->WLENGTHL);
		setup.bytes[7] = static_cast<uint8>(NRF_USBD->WLENGTHH);

		// SET_ADDRESS is bmRequestType 0x00 and bRequest 0x05. The USBD runs its status stage itself (see StartEp0Status()).
		setupHostToDevice = (setup.bytes[0] & 0x80U) == 0U;
		setAddressSetup = setup.bytes[0] == 0x00U && setup.bytes[1] == 0x05U;
		CallSetup(setup);
	}


	// Starts the endpoint 0 status stage of the slot (0 for IN, outSlotBase for OUT). The stage is sent by TASKS_EP0STATUS, except for
	// SET_ADDRESS: the USBD writes USBADDR for SET_ADDRESS and runs that request's status stage in hardware, which TinyUSB and Zephyr's
	// nRF driver also rely on, and the lead verified it on the board. The completion is not reported here: the interrupt is pended,
	// and ReportStatusCompletion() reports it, so the stack is never re-entered from its own call.
	void StartEp0Status(uint8 slot) {
		slots[slot].statusPending = true;
		if (!setAddressSetup) {
			NRF_USBD->TASKS_EP0STATUS = USBD_TASKS_EP0STATUS_TASKS_EP0STATUS_Trigger;
		}

		NVIC_SetPendingIRQ(USBD_IRQn);
	}


	// Reports the status stage that StartEp0Status() started, as a zero-length transfer on 0x80 or 0x00. A status IN applies the SET_ADDRESS
	// address first, so the address is current when the completion is reported. A SETUP drops a pending status (AbandonSlot()).
	void ReportStatusCompletion() {
		Slot& inState = slots[0];
		if (inState.statusPending) {
			inState.statusPending = false;
			inState.armed = false;
			if (hasPendingAddress) {
				address = pendingAddress;
				hasPendingAddress = false;
			}

			CallTransferComplete(UsbEndpoint::MakeIn(0U), 0U);
			return;
		}

		Slot& outState = slots[outSlotBase];
		if (outState.statusPending) {
			outState.statusPending = false;
			outState.armed = false;
			CallTransferComplete(UsbEndpoint::MakeOut(0U), 0U);
		}
	}


	void HandleBusReset() {
		AbandonAllSlots();
		for (uint8 number = 1U; number < hardwareEndpointCount; number++) {
			slots[number].open = false;
			slots[number].stalled = false;
			slots[outSlotBase + number].open = false;
			slots[outSlotBase + number].stalled = false;
			slots[outSlotBase + number].dataReady = false;
		}

		slots[0].stalled = false;
		slots[outSlotBase].stalled = false;
		slots[outSlotBase].dataReady = false;
		NRF_USBD->EPINEN = 1U;
		NRF_USBD->EPOUTEN = 1U;
		address = 0U;
		hasPendingAddress = false;
		CallBusReset(UsbSpeed::Full);
	}


	void HandleUsbEvent() {
		uint32 cause = NRF_USBD->EVENTCAUSE;
		NRF_USBD->EVENTCAUSE = cause;

		if ((cause & USBD_EVENTCAUSE_READY_Msk) != 0U) {
			usbReady = true;
			ApplyPullUp();
		}

		if ((cause & USBD_EVENTCAUSE_SUSPEND_Msk) != 0U) {
			suspended = true;
			ReleaseChain();
			CallSuspend();
		}

		if ((cause & USBD_EVENTCAUSE_RESUME_Msk) != 0U) {
			suspended = false;
			CallResume();
		}
	}


	void HandleStartOfFrame() {
		if (resumeSignalling) {
			resumeSignalling = false;
			NRF_USBD->TASKS_DPDMNODRIVE = USBD_TASKS_DPDMNODRIVE_TASKS_DPDMNODRIVE_Trigger;
			if (nrf52_errata_171()) {
				WriteErrataRegister(errata171Address, 0U);
			}

			if (!parameters.startOfFrameEvents) {
				NRF_USBD->INTENCLR = USBD_INTENCLR_SOF_Msk;
			}

			CallResume();
		}

		if (parameters.startOfFrameEvents) {
			CallStartOfFrame(static_cast<uint16>(NRF_USBD->FRAMECNTR & 0x7FFU));
		}
	}


	// Applies the pull-up when the request, the power and the peripheral are all ready. Thread or interrupt context.
	void ApplyPullUp() {
		if (!connectRequested || pullUpApplied || !peripheralEnabled || !powerReady || !usbReady) {
			return;
		}

		NRF_USBD->USBPULLUP = USBD_USBPULLUP_CONNECT_Enabled;
		pullUpApplied = true;
	}


	// Drops the pull-up and forgets the request. The core closes the endpoints, so only the transfers are abandoned here.
	void DisconnectNow() {
		connectRequested = false;
		if (pullUpApplied) {
			NRF_USBD->USBPULLUP = USBD_USBPULLUP_CONNECT_Disabled;
			pullUpApplied = false;
		}

		AbandonAllSlots();
	}


	// Enables USBD, once the supply is detected. The errata sequence is the one of the nrfx driver's enable.
	ResultStatus EnablePeripheral() {
		System::CriticalSection(true);
		bool apply187211 = nrf52_errata_187() || nrf52_errata_211();
		if (!EnableUsbdOnce()) {
			System::CriticalSection(false);
			return ResultStatus::notReady;
		}

		// Errata 223: the first enable after a reset is repeated after a disable. It does not apply to the nRF52840.
		if (nrf52_errata_223() && firstEnable) {
			NRF_USBD->ENABLE = USBD_ENABLE_ENABLE_Disabled;
			if (!EnableUsbdOnce()) {
				System::CriticalSection(false);
				return ResultStatus::notReady;
			}
			firstEnable = false;
		}

		// Errata 187 and 211: held over the rest of the enable; errata 211 keeps it until the disable.
		if (apply187211) {
			Begin187211();
		}

		// Errata 166: the isochronous double-buffering registers. The port has no isochronous endpoint, but the nrfx driver writes
		// these on the nRF52840, so the port does too, to keep the peripheral in the state the driver leaves it.
		if (nrf52_errata_166()) {
			*reinterpret_cast<volatile uint32*>(static_cast<uintptr_t>(NRF_USBD_BASE) + errata166Offset) = errata166FirstValue;
			*reinterpret_cast<volatile uint32*>(static_cast<uintptr_t>(NRF_USBD_BASE) + errata166Offset + 4U) = errata166SecondValue;
			__ISB();
			__DSB();
		}

		if (nrf52_errata_187() && !nrf52_errata_211()) {
			End187211();
		}

		peripheralEnabled = true;
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// One enable of the peripheral: errata 187 and 171 around the write to ENABLE, and the READY event polled.
	bool EnableUsbdOnce() {
		if (nrf52_errata_187() || nrf52_errata_211()) {
			Begin187211();
		}

		if (nrf52_errata_171()) {
			Begin171();
		}

		NRF_USBD->EVENTCAUSE = USBD_EVENTCAUSE_READY_Msk;
		NRF_USBD->ENABLE = USBD_ENABLE_ENABLE_Enabled;

		bool ready = false;
		for (uint32 poll = 0U; poll < readyPollLimit && !ready; poll++) {
			ready = (NRF_USBD->EVENTCAUSE & USBD_EVENTCAUSE_READY_Msk) != 0U;
		}

		if (ready) {
			NRF_USBD->EVENTCAUSE = USBD_EVENTCAUSE_READY_Msk;
			usbReady = true;
		}

		if (nrf52_errata_171()) {
			End171();
		}

		if (nrf52_errata_187() && !nrf52_errata_211()) {
			End187211();
		}

		if (!ready) {
			NRF_USBD->ENABLE = USBD_ENABLE_ENABLE_Disabled;
		}

		return ready;
	}


	// Turns USBD off on a detach of the supply. The pull-up goes off, but the request of Connect() stays, so the next supply
	// applies the pull-up again. Transfers are abandoned, and the DMA state is forgotten, because the peripheral stops its DMA with it.
	void DisablePeripheral() {
		if (pullUpApplied) {
			NRF_USBD->USBPULLUP = USBD_USBPULLUP_CONNECT_Disabled;
			pullUpApplied = false;
		}

		AbandonAllSlots();
		for (uint8 slot = outSlotBase; slot < slotCount; slot++) {
			slots[slot].dataReady = false;
		}

		NRF_USBD->ENABLE = USBD_ENABLE_ENABLE_Disabled;
		if (nrf52_errata_211()) {
			End187211();
		}

		Errata199DmaDone();
		dmaSlot = noDmaSlot;
		dmaAbandoned = false;
		peripheralEnabled = false;
		powerReady = false;
		usbReady = false;
		suspended = false;
		resumeSignalling = false;
	}
};
