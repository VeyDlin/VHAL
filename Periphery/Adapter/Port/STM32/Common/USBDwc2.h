#pragma once
#include <Adapter/USBDeviceAdapter.h>
#include <Adapter/Port/STM32/Common/PortBlockSearch.h>
#include <System/System.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Time/Ticks.h>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>


// Register-level driver of the Synopsys DesignWare USB 2.0 OTG core in device mode (DWC2; the STM32F4 "OTG_FS" block, RM0383
// section 22). The code lives here once. A family derives the adapter from USBDwc2<Family> and supplies the Family policy:
//   EndpointCount        IN and OUT endpoints of the core, endpoint 0 included (4 on the F4)
//   FifoWords            32-bit words of dedicated FIFO RAM (320 on the F4, RM0383 section 22.1)
//   RxFifoWords          words of the shared receive FIFO, at the start of the FIFO RAM (64 on the F4)
//   IsClockEnabled()     the peripheral clock is on; the registers cannot be read or written otherwise
//   ReadRegister(address), WriteRegister(address, value)   32-bit register accesses at an absolute address
//   ReadFifo(address), WriteFifo(address, value)           32-bit accesses to the data FIFOs (any FIFO address reads the receive FIFO)
//
// Interrupts: IrqHandler() serves the whole controller; the application calls it from the OTG_FS_IRQn vector only.
//
// Implemented: the core reset and the device mode (the 25 ms wait), the soft connect, the bus reset, the enumeration speed, the
// start-of-frame event, the suspend, host resume and driven remote wakeup, endpoint 0 with the SETUP and the control stages, bulk and
// interrupt IN and OUT transfers with the TX FIFO fed from the empty interrupt, the stall and its clear, and the endpoint open and close
// with a first-fit TX FIFO allocation. Isochronous endpoints return notSupported.
//
// The TX FIFO of each IN endpoint is a block of the FIFO RAM above the receive FIFO. It is placed first-fit when the endpoint opens and
// released when the endpoint closes. An armed endpoint is disabled by the core first (the transfer-stop sequence, RM0383 section 22.17),
// so its block is released at the disable completion. A closing OUT endpoint uses the global OUT NAK for that.


// Offsets from the peripheral base, in bytes, as in the CMSIS header stm32f411xe.h (USB_OTG_GlobalTypeDef, USB_OTG_DeviceTypeDef,
// USB_OTG_INEndpointTypeDef and USB_OTG_OUTEndpointTypeDef).
struct USBDwc2Register {
	static constexpr uint32 Gahbcfg = 0x008;
	static constexpr uint32 Gusbcfg = 0x00C;
	static constexpr uint32 Grstctl = 0x010;
	static constexpr uint32 Gintsts = 0x014;
	static constexpr uint32 Gintmsk = 0x018;
	static constexpr uint32 Grxstsp = 0x020;
	static constexpr uint32 Grxfsiz = 0x024;
	static constexpr uint32 Dieptxf0 = 0x028;
	static constexpr uint32 Gccfg = 0x038;
	static constexpr uint32 DieptxfFirst = 0x104;
	static constexpr uint32 Dcfg = 0x800;
	static constexpr uint32 Dctl = 0x804;
	static constexpr uint32 Dsts = 0x808;
	static constexpr uint32 Diepmsk = 0x810;
	static constexpr uint32 Doepmsk = 0x814;
	static constexpr uint32 Daintmsk = 0x81C;
	static constexpr uint32 Diepempmsk = 0x834;
	static constexpr uint32 InBase = 0x900;
	static constexpr uint32 OutBase = 0xB00;
	static constexpr uint32 EndpointStride = 0x20;
	// Offsets inside an endpoint's block.
	static constexpr uint32 EpCtl = 0x00;
	static constexpr uint32 EpInt = 0x08;
	static constexpr uint32 EpTsiz = 0x10;
	static constexpr uint32 EpTxfsts = 0x18;
	static constexpr uint32 FifoBase = 0x1000;
	static constexpr uint32 FifoStride = 0x1000;
};


// Bit positions of the registers the port reads or writes.
struct USBDwc2Bit {
	static constexpr uint32 GahbcfgGint = 1U << 0;
	static constexpr uint32 GrstctlCsrst = 1U << 0;
	static constexpr uint32 GrstctlRxfflsh = 1U << 4;
	static constexpr uint32 GrstctlTxfflsh = 1U << 5;
	static constexpr uint32 GrstctlTxfnumShift = 6;
	static constexpr uint32 GrstctlAhbidl = 1U << 31;
	static constexpr uint32 GusbcfgTrdtShift = 10;
	static constexpr uint32 GusbcfgTrdtMask = 0xFU;
	static constexpr uint32 GusbcfgFdmod = 1U << 30;
	static constexpr uint32 GccfgPwrdwn = 1U << 16;
	static constexpr uint32 GccfgNovbussens = 1U << 21;
	static constexpr uint32 GintstsCmod = 1U << 0;
	static constexpr uint32 GintstsSof = 1U << 3;
	static constexpr uint32 GintstsGonakeff = 1U << 7;
	static constexpr uint32 GintstsUsbrst = 1U << 12;
	static constexpr uint32 GintstsEnumdne = 1U << 13;
	static constexpr uint32 GintstsUsbsusp = 1U << 11;
	static constexpr uint32 GintstsWkupint = 1U << 31;
	static constexpr uint32 GintstsIepint = 1U << 18;
	static constexpr uint32 GintstsOepint = 1U << 19;
	static constexpr uint32 DcfgDspdFull48 = 0x3U;
	static constexpr uint32 DcfgDadShift = 4;
	static constexpr uint32 DcfgDadMask = 0x7FU << DcfgDadShift;
	static constexpr uint32 DctlRwusig = 1U << 0;
	static constexpr uint32 DctlSdis = 1U << 1;
	static constexpr uint32 DctlSgonak = 1U << 9;
	static constexpr uint32 DctlCgonak = 1U << 10;
	static constexpr uint32 DstsEnumspdShift = 1;
	static constexpr uint32 DstsEnumspdMask = 0x3U;
	static constexpr uint32 DstsEnumspdFull48 = 0x3U;
	static constexpr uint32 DstsFnsofShift = 8;
	static constexpr uint32 DstsFnsofMask = 0x7FFU;
	static constexpr uint32 DieptxfDepthShift = 16;
	// DTXFSTS: the free words of a TX FIFO, in the low 16 bits (INEPTFSAV).
	static constexpr uint32 DtxfstsFreeMask = 0xFFFFU;
	// GRXSTSP: the endpoint number, the byte count and the packet status of the receive FIFO entry at the head.
	static constexpr uint32 GrxstspEpnumMask = 0xFU;
	static constexpr uint32 GrxstspBcntShift = 4;
	static constexpr uint32 GrxstspBcntMask = 0x7FFU;
	static constexpr uint32 GrxstspPktstsShift = 17;
	static constexpr uint32 GrxstspPktstsMask = 0xFU;
	// The TXFNUM value that flushes every TX FIFO.
	static constexpr uint32 FifoSelectAll = 0x10;
	static constexpr uint32 DaintOutShift = 16;
	static constexpr uint32 EpMpsizMask = 0x7FFU;
	static constexpr uint32 EpTypeShift = 18;
	static constexpr uint32 EpUsbaep = 1U << 15;
	static constexpr uint32 EpStall = 1U << 21;
	static constexpr uint32 EpSd0pid = 1U << 28;
	static constexpr uint32 EpTxfnumShift = 22;
	static constexpr uint32 EpSnak = 1U << 27;
	static constexpr uint32 EpEpdis = 1U << 30;
	static constexpr uint32 EpEpena = 1U << 31;
	static constexpr uint32 EpTypeBulk = 0x2U;
	static constexpr uint32 EpTypeInterrupt = 0x3U;
	static constexpr uint32 IntXfrc = 1U << 0;
	static constexpr uint32 IntEpdisd = 1U << 1;
	static constexpr uint32 IntStup = 1U << 3;
	static constexpr uint32 IntB2bstup = 1U << 6;
	static constexpr uint32 GintstsRxflvl = 1U << 4;
	static constexpr uint32 EpCnak = 1U << 26;
	// The packet count in the transfer size register (PKTCNT starts at bit 19), and the count of one packet.
	static constexpr uint32 TsizPktcntShift = 19;
	static constexpr uint32 TsizPktcntOne = 1U << TsizPktcntShift;
	static constexpr uint32 IntTxfe = 1U << 7;
	// The SETUP transfer size and the STUPCNT of three back-to-back SETUP packets (RM0383 section 22.16.4, DOEPTSIZ0).
	static constexpr uint32 SetupXfrsiz = 24;
	static constexpr uint32 SetupStupcntThree = 3U << 29;
	// The packet status values of GRXSTSP (PKTSTS, RM0383 section 22.16.2).
	static constexpr uint32 PktstsOutData = 0x2;
	static constexpr uint32 PktstsSetupComplete = 0x4;
	static constexpr uint32 PktstsSetupData = 0x6;
};


// The turnaround time of the USB block for an AHB clock of 90 MHz to 100 MHz (RM0383 Table 132, GUSBCFG.TRDT).
struct USBDwc2Timing {
	static constexpr uint32 TurnaroundAhb96Mhz = 0x6;
	static constexpr uint32 CoreResetTimeoutMs = 10;
	static constexpr uint32 DeviceModeWaitMs = 25;
	static constexpr uint32 FifoFlushTimeoutMs = 10;
	// The remote wake-up signalling: the tick ends it when more than this many milliseconds have passed (RM0383 section 22.5.3, 1 to 15 ms).
	static constexpr uint32 DriveResumeMs = 10;
};


template<typename Family>
class USBDwc2 : public USBDeviceAdapter {
public:
	USBDwc2(uintptr_t registerBase) : base(registerBase) { }


	// This OTG FS core has no high-speed PHY, so highSpeed is refused with notSupported. The check runs before the base stores or applies anything.
	virtual ResultStatus SetParameters(Parameters val) override {
		if (val.highSpeed) {
			return ResultStatus::notSupported;
		}

		return USBDeviceAdapter::SetParameters(val);
	}


	// The table of the core has a fixed number of endpoints, so the call only validates. It refuses a change while connected or
	// while an endpoint other than 0 is open.
	virtual ResultStatus SetHighestEndpointNumber(uint8) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsConnected()) {
			return ResultStatus::busy;
		}

		// The table is fixed at EndpointCount numbers. A higher value is ignored, as the contract's default does (OpenEndpoint still refuses
		// such a number).
		for (uint8 number = 1; number < Family::EndpointCount; number++) {
			if (inputs[number].open || outputs[number].open) {
				return ResultStatus::busy;
			}
		}

		return ResultStatus::ok;
	}


	// Clears the soft disconnect, so the host sees the device. Thread context.
	virtual ResultStatus Connect() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		// The interrupt also writes DCTL, so the read-modify-write runs with it masked (System::CriticalSection, as the G4 port does).
		System::CriticalSection(true);
		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) & ~USBDwc2Bit::DctlSdis);
		System::CriticalSection(false);
		connected = true;
		return ResultStatus::ok;
	}


	// Sets the soft disconnect. Endpoints stay open; the core closes them.
	virtual ResultStatus Disconnect() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) | USBDwc2Bit::DctlSdis);
		System::CriticalSection(false);
		connected = false;
		// The transfers in flight are abandoned without events (the contract). An armed one is disabled first.
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			if (inputs[number].transferActive) {
				AbandonTransfer(true, number);
			}

			if (outputs[number].transferActive) {
				AbandonTransfer(false, number);
			}
		}

		return ResultStatus::ok;
	}


	virtual bool IsConnected() const override {
		return connected;
	}


	virtual ResultStatus SetAddress(uint8 address) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (address > 127) {
			return ResultStatus::invalidParameter;
		}

		// RM0383, "Endpoint initialization on SetAddress command": DCFG is programmed at once, and the core keeps answering at the committed
		// address until the status stage completes. A SETUP before that restores the committed address (see HandleSetup()).
		pendingAddress = address;
		addressPending = true;
		WriteReg(USBDwc2Register::Dcfg, (ReadReg(USBDwc2Register::Dcfg) & ~USBDwc2Bit::DcfgDadMask) | (static_cast<uint32>(address) << USBDwc2Bit::DcfgDadShift));
		return ResultStatus::ok;
	}


	// Opens the endpoint. A reconfiguration of an open endpoint is refused with busy while the endpoint is armed or closing; an
	// unarmed one is closed and opened again, and its block is kept for the search so a refused search changes nothing.
	virtual ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		const uint8 number = static_cast<uint8>(config.address & 0x0FU);
		const bool input = (config.address & 0x80U) != 0;
		if (!USBEndpoint::IsValid(config.address) || number == 0 || number >= parameters.endpointCount) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == USBEndpointType::Control) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == USBEndpointType::Isochronous) {
			return config.doubleBuffer ? ResultStatus::invalidParameter : ResultStatus::notSupported;
		}

		if (config.maxPacketSize == 0 || config.maxPacketSize > 64) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == USBEndpointType::Bulk) {
			if (config.maxPacketSize != 8 && config.maxPacketSize != 16 && config.maxPacketSize != 32 && config.maxPacketSize != 64) {
				return ResultStatus::invalidParameter;
			}

			if (config.doubleBuffer) {
				return ResultStatus::notSupported;
			}
		}
		else if (config.doubleBuffer) {
			return ResultStatus::invalidParameter;
		}

		EndpointState& state = StateOf(input, number);
		// A disable that is still pending for a transfer in flight (or a stall) refuses the open. A close in progress does not: the open
		// is deferred to its disable (USBDeviceAdapter.h, OpenEndpoint).
		if ((state.open && state.closing) || (state.closing && state.openPending) || (state.open && IsArmed(input, number))) {
			return ResultStatus::busy;
		}

		uint16 blockStart = 0;
		uint16 blockWords = 0;
		if (input) {
			blockWords = static_cast<uint16>((config.maxPacketSize + 3) / 4);
			if (config.type == USBEndpointType::Bulk) {
				blockWords = static_cast<uint16>(blockWords * 2);
			}

			if (!FindFifoBlock(blockWords, blockStart, state.open ? number : -1)) {
				return ResultStatus::outOfMemory;
			}
		}

		if (state.closing) {
			// The close is still in progress: the open is applied at its disable, and its block is reserved now.
			state.openPending = true;
			state.pendingConfig = config;
			state.pendingFifoStart = blockStart;
			state.pendingFifoWords = blockWords;
			return ResultStatus::ok;
		}

		if (state.open) {
			CloseNow(input, number);
		}

		ApplyOpen(input, number, config, blockStart, blockWords);
		return ResultStatus::ok;
	}


	// Closes an endpoint. Never busy: an unarmed endpoint is closed at the call, and an armed one is disabled and closed when the core
	// completes the disable (see the class comment). Returns invalidParameter for endpoint 0 and notExist when the endpoint is not open.
	virtual ResultStatus CloseEndpoint(uint8 address) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		const uint8 number = static_cast<uint8>(address & 0x0FU);
		const bool input = (address & 0x80U) != 0;
		if (number == 0) {
			return ResultStatus::invalidParameter;
		}

		if (number >= Family::EndpointCount || !StateOf(input, number).open) {
			return ResultStatus::notExist;
		}

		CloseNow(input, number);
		return ResultStatus::ok;
	}


	virtual void CloseAllEndpoints() override {
		for (uint8 number = 1; number < Family::EndpointCount; number++) {
			if (inputs[number].open) {
				CloseNow(true, number);
			}

			if (outputs[number].open) {
				CloseNow(false, number);
			}
		}
	}


	// Starts an IN transfer. The data goes out one packet at a time: the next packet is armed when the previous one completes. An
	// empty span is one zero-length packet, and sendZeroLengthPacket adds one after a whole number of packets.
	virtual ResultStatus StartInTransfer(uint8 address, std::span<const uint8> data, bool sendZeroLengthPacket) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		const uint8 number = static_cast<uint8>(address & 0x0FU);
		if ((address & 0x80U) == 0) {
			return ResultStatus::invalidParameter;
		}

		// An open that is deferred to the disable of a close counts as open: OpenEndpoint() returned ok for it (USBDeviceAdapter.h).
		if (number >= Family::EndpointCount || !inputs[number].Accepts()) {
			return ResultStatus::notExist;
		}

		if (!connected) {
			return ResultStatus::notReady;
		}

		EndpointState& state = inputs[number];
		// The disable of an abandoned transfer does not refuse the new one: the new one starts at that disable (EPDISD).
		const bool deferred = state.closing && state.Accepts() && !state.stallPending;
		if (state.transferActive || (state.closing && !deferred)) {
			return ResultStatus::busy;
		}

		state.transferActive = true;
		state.zlpArmed = false;
		state.zeroLength = sendZeroLengthPacket;
		state.inData = data;
		state.fed = 0;
		// An empty span, and endpoint 0, arm one packet at a time: the empty span is the zero-length packet, armed with a transfer size of 0.
		state.startPending = deferred;
		if (!deferred) {
			BeginIn(number);
		}

		return ResultStatus::ok;
	}


	// Starts an OUT transfer. One packet is armed at a time, and a packet that does not fit the buffer is dropped with DataOverrun.
	virtual ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		const uint8 number = static_cast<uint8>(address & 0x0FU);
		if ((address & 0x80U) != 0) {
			return ResultStatus::invalidParameter;
		}

		// An open that is deferred to the disable of a close counts as open: OpenEndpoint() returned ok for it (USBDeviceAdapter.h).
		if (number >= Family::EndpointCount || !outputs[number].Accepts()) {
			return ResultStatus::notExist;
		}

		if (!connected) {
			return ResultStatus::notReady;
		}

		EndpointState& state = outputs[number];
		const bool deferred = state.closing && state.Accepts() && !state.stallPending;
		if (state.transferActive || (state.closing && !deferred)) {
			return ResultStatus::busy;
		}

		state.transferActive = true;
		state.outBuffer = buffer;
		state.stored = 0;
		state.lastLength = 0;
		state.overflowed = false;
		state.startPending = deferred;
		if (!deferred) {
			BeginOut(number);
		}

		return ResultStatus::ok;
	}


	// Halts an endpoint: the next token gets STALL. A transfer in flight is abandoned without an event. Endpoint 0 halts both directions
	// at once. For another endpoint, an armed one is disabled first (see StallEndpoint()).
	virtual ResultStatus Stall(uint8 address) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		const uint8 number = static_cast<uint8>(address & 0x0FU);
		if (number != 0) {
			return StallEndpoint((address & 0x80U) != 0, number);
		}

		if (!StateOf((address & 0x80U) != 0, 0).open) {
			return ResultStatus::notExist;
		}

		WriteReg(USBDwc2Register::InBase + USBDwc2Register::EpCtl, ReadReg(USBDwc2Register::InBase + USBDwc2Register::EpCtl) | USBDwc2Bit::EpStall);
		WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpCtl, ReadReg(USBDwc2Register::OutBase + USBDwc2Register::EpCtl) | USBDwc2Bit::EpStall);
		AbandonControlPipe();
		return ResultStatus::ok;
	}


	// Clears the halt and resets the data toggle to DATA0. A pending halt (an armed endpoint still being disabled) is left alone.
	virtual ResultStatus ClearStall(uint8 address) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		const uint8 number = static_cast<uint8>(address & 0x0FU);
		const bool input = (address & 0x80U) != 0;
		if (number >= Family::EndpointCount || !StateOf(input, number).open) {
			return ResultStatus::notExist;
		}

		if (number == 0) {
			ClearControlHalt();
			return ResultStatus::ok;
		}

		// A pending disable of an armed endpoint is the halt's: ClearStall cancels the halt it would apply, and the endpoint stays open.
		EndpointState& state = StateOf(input, number);
		state.stallPending = false;
		state.stalled = false;
		const uint32 control = ControlOffset(input, number);
		WriteReg(control, (ReadReg(control) & ~USBDwc2Bit::EpStall) | USBDwc2Bit::EpSd0pid);
		return ResultStatus::ok;
	}


	// True from the call that halts the endpoint, until ClearStall(). Endpoint 0 reports the halt of its control registers.
	virtual bool IsStalled(uint8 address) const override {
		const uint8 number = static_cast<uint8>(address & 0x0FU);
		if (number == 0) {
			return (ReadReg(ControlOffset(false, 0)) & USBDwc2Bit::EpStall) != 0;
		}

		if (number >= Family::EndpointCount) {
			return false;
		}

		return StateOf((address & 0x80U) != 0, number).stalled;
	}


	// Starts resume signalling: RWUSIG is set, and TickHandler() ends it after DriveResumeMs. Returns notReady unless the bus is
	// suspended. The caller waits 5 ms after the suspend before the call (see the contract).
	virtual ResultStatus RemoteWakeup() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!suspended) {
			return ResultStatus::notReady;
		}

		if (driving) {
			return ResultStatus::ok;
		}

		System::CriticalSection(true);
		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) | USBDwc2Bit::DctlRwusig);
		System::CriticalSection(false);
		driving = true;
		resumeStartTick = System::GetTick32();
		return ResultStatus::ok;
	}


	// The port's 1 ms tick, called by the BSP from SysTick. It ends a driven resume once more than DriveResumeMs have passed: RWUSIG
	// clears, the bus is no longer suspended, and onResume is raised. Without a driven resume it does nothing.
	void TickHandler() {
		if (!driving || !Ticks::Exceeded(System::GetTick32(), resumeStartTick, USBDwc2Timing::DriveResumeMs)) {
			return;
		}

		EndDrivenResume();
		suspended = false;
		CallResume();
	}


	// The frame number of the last start-of-frame packet, 11 bits.
	virtual uint16 GetFrameNumber() const override {
		return static_cast<uint16>((ReadReg(USBDwc2Register::Dsts) >> USBDwc2Bit::DstsFnsofShift) & USBDwc2Bit::DstsFnsofMask);
	}


	// Serves the flags the mask lets through. The start of frame comes first, so its event precedes the other events of the same
	// interrupt.
	virtual void IrqHandler() override {
		const uint32 flags = ReadReg(USBDwc2Register::Gintsts) & ReadReg(USBDwc2Register::Gintmsk);
		if (flags & USBDwc2Bit::GintstsSof) {
			WriteReg(USBDwc2Register::Gintsts, USBDwc2Bit::GintstsSof);
			if (parameters.startOfFrameEvents) {
				CallStartOfFrame(GetFrameNumber());
			}
		}

		if (flags & USBDwc2Bit::GintstsUsbrst) {
			WriteReg(USBDwc2Register::Gintsts, USBDwc2Bit::GintstsUsbrst);
			BusReset();
		}

		if (flags & USBDwc2Bit::GintstsEnumdne) {
			WriteReg(USBDwc2Register::Gintsts, USBDwc2Bit::GintstsEnumdne);
			EnumerationDone();
		}

		if (flags & USBDwc2Bit::GintstsUsbsusp) {
			WriteReg(USBDwc2Register::Gintsts, USBDwc2Bit::GintstsUsbsusp);
			suspended = true;
			CallSuspend();
		}

		if (flags & USBDwc2Bit::GintstsWkupint) {
			WriteReg(USBDwc2Register::Gintsts, USBDwc2Bit::GintstsWkupint);
			if (driving) {
				EndDrivenResume();
			}

			if (suspended) {
				suspended = false;
				CallResume();
			}
		}

		// GONAKEFF is held until CGONAK clears it, so it is masked once handled and unmasked by the next SGONAK (RM0383, GINTSTS).
		if (flags & USBDwc2Bit::GintstsGonakeff) {
			WriteReg(USBDwc2Register::Gintmsk, ReadReg(USBDwc2Register::Gintmsk) & ~USBDwc2Bit::GintstsGonakeff);
			DisableClosingOutputs();
		}

		if (flags & USBDwc2Bit::GintstsRxflvl) {
			ServeReceiveFifo();
		}

		if (flags & USBDwc2Bit::GintstsOepint) {
			ServeOutputEndpoints();
		}

		if (flags & USBDwc2Bit::GintstsIepint) {
			ServeInputEndpoints();
		}
	}


	// Soft-disconnects from the host first, so the host sees the device detach, then resets the instance through its own RCC reset
	// bit (Family::ResetPeripheral). The transfers in flight are abandoned by the disconnect. The clock, the pins and the NVIC line
	// are left to the BSP's afterPeripheryDeinitialization. A failed step returns its status and leaves the state and the after-hook alone.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if (initialized) {
			status = Disconnect();
			if(status != ResultStatus::ok) {
				return status;
			}
		}

		Family::ResetPeripheral();
		ResetCachedState();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// Power-up, as the fsdev port does it: the core is reset, the device mode is forced and waited for, the FIFO layout and the
	// flushes are set, the clock and VBUS settings are made, the device is held disconnected, and the interrupts are enabled last.
	virtual ResultStatus Initialization() override {
		initialized = false;
		connected = false;
		suspended = false;
		driving = false;
		globalOutNakRequested = false;
		if (!Family::IsClockEnabled()) {
			return ResultStatus::notReady;
		}

		if (parameters.endpointCount == 0 || parameters.endpointCount > Family::EndpointCount) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CoreReset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ForceDeviceMode();
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			inputs[number] = EndpointState{};
			outputs[number] = EndpointState{};
		}

		// Endpoint 0 IN has its block from the start of the TX area: 16 words, a 64-byte control packet.
		inputs[0].fifoStart = Family::RxFifoWords;
		inputs[0].fifoWords = Ep0FifoWords;
		inputs[0].maxPacketSize = ControlMaxPacketSize;
		WriteReg(USBDwc2Register::Grxfsiz, Family::RxFifoWords);
		WriteReg(USBDwc2Register::Dieptxf0, (static_cast<uint32>(inputs[0].fifoWords) << USBDwc2Bit::DieptxfDepthShift) | inputs[0].fifoStart);
		status = FlushRxFifo();
		if (status == ResultStatus::ok) {
			status = FlushTxFifo(USBDwc2Bit::FifoSelectAll);
		}

		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			WriteReg(USBDwc2Register::OutBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpCtl, USBDwc2Bit::EpSnak);
		}

		WriteReg(USBDwc2Register::Gccfg, USBDwc2Bit::GccfgNovbussens | USBDwc2Bit::GccfgPwrdwn);
		WriteReg(USBDwc2Register::Dcfg, USBDwc2Bit::DcfgDspdFull48);
		WriteReg(USBDwc2Register::Dctl, USBDwc2Bit::DctlSdis);
		WriteReg(USBDwc2Register::Diepmsk, USBDwc2Bit::IntXfrc | USBDwc2Bit::IntEpdisd);
		WriteReg(USBDwc2Register::Doepmsk, USBDwc2Bit::IntXfrc | USBDwc2Bit::IntEpdisd | USBDwc2Bit::IntB2bstup);
		WriteReg(USBDwc2Register::Daintmsk, (1U << 0) | (1U << USBDwc2Bit::DaintOutShift));
		WriteReg(USBDwc2Register::Gintsts, 0xFFFFFFFFU);
		uint32 mask = USBDwc2Bit::GintstsUsbrst | USBDwc2Bit::GintstsEnumdne | USBDwc2Bit::GintstsUsbsusp | USBDwc2Bit::GintstsWkupint | USBDwc2Bit::GintstsRxflvl | USBDwc2Bit::GintstsIepint | USBDwc2Bit::GintstsOepint;
		if (parameters.startOfFrameEvents) {
			mask |= USBDwc2Bit::GintstsSof;
		}

		WriteReg(USBDwc2Register::Gintmsk, mask);
		WriteReg(USBDwc2Register::Gahbcfg, USBDwc2Bit::GahbcfgGint);
		initialized = true;
		return AfterInitialization();
	}


	// The bus reset: the address is cleared, the TX FIFOs are flushed and every endpoint except 0 is closed. Endpoint 0 is opened
	// again with its 64-byte buffers, and the port's event follows.
	void BusReset() {
		WriteReg(USBDwc2Register::Dcfg, ReadReg(USBDwc2Register::Dcfg) & ~USBDwc2Bit::DcfgDadMask);
		pendingAddress = 0;
		committedAddress = 0;
		addressPending = false;
		// The FIFOs of the endpoints that are not enabled are flushed now. An armed endpoint is disabled first (CloseAllEndpoints() and
		// AbandonControlPipe() start that), and its FIFO is flushed at its EPDISD (RM0383, "Transfer Stop Programming").
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			if (!IsArmed(true, number)) {
				FlushTxFifo(number);
			}

			inputs[number].openPending = false;
			outputs[number].openPending = false;
		}

		CloseAllEndpoints();
		AbandonControlPipe();
		if (!IsArmed(true, 0)) {
			WriteReg(USBDwc2Register::InBase + USBDwc2Register::EpCtl, USBDwc2Bit::EpUsbaep);
		}

		if (!IsArmed(false, 0)) {
			WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpCtl, USBDwc2Bit::EpUsbaep);
		}
		inputs[0].open = true;
		outputs[0].open = true;
		inputs[0].maxPacketSize = ControlMaxPacketSize;
		outputs[0].maxPacketSize = ControlMaxPacketSize;
		ArmSetupReception();
		CallBusReset(USBSpeed::Full);
	}


	// The enumeration is done at full speed when the speed field reads 0b11. Another speed is an error of the port.
	void EnumerationDone() {
		const uint32 speed = (ReadReg(USBDwc2Register::Dsts) >> USBDwc2Bit::DstsEnumspdShift) & USBDwc2Bit::DstsEnumspdMask;
		if (speed != USBDwc2Bit::DstsEnumspdFull48) {
			CallError(Error::Unknown);
		}
	}


private:
	// The state the port keeps of one endpoint direction. A block is held from the open until the release, which an armed endpoint
	// defers to its disable completion; closing marks that disable.
	struct EndpointState {
		bool open = false;
		bool closing = false;
		USBEndpointType type = USBEndpointType::Control;
		uint16 maxPacketSize = 0;
		uint16 fifoStart = 0;
		uint16 fifoWords = 0;
		// The transfer in flight. An IN transfer sends inData and counts the bytes written to the TX FIFO in fed; zlpArmed records that
		// the zero-length packet is armed. An OUT transfer stores into outBuffer and counts the bytes in stored. lastLength is the length
		// of the last OUT packet, and overflowed records that a packet did not fit and was dropped.
		bool transferActive = false;
		bool zlpArmed = false;
		bool zeroLength = false;
		bool overflowed = false;
		// The halt of the endpoint: stalled is set from the call, and stallPending marks a halt that the disable (closing) sets at its end.
		bool stalled = false;
		bool stallPending = false;
		// A transfer started while the endpoint's disable of an abandoned transfer is pending: it is armed at that disable.
		bool startPending = false;
		// An open that arrived while the endpoint was closing: applied at the disable that ends the close, with the block reserved now.
		bool openPending = false;
		EndpointConfig pendingConfig;
		uint16 pendingFifoStart = 0;
		uint16 pendingFifoWords = 0;
		std::span<const uint8> inData;
		std::span<uint8> outBuffer;
		uint32 fed = 0;
		uint32 stored = 0;
		uint32 lastLength = 0;


		// An endpoint accepts a transfer when it is open, or when its open is deferred to the disable of a close.
		bool Accepts() const {
			return open || openPending;
		}
	};


	// The TX block of endpoint 0 IN holds one control packet: ControlMaxPacketSize bytes, in FIFO words.
	static constexpr uint16 Ep0FifoWords = ControlMaxPacketSize / 4;
	uintptr_t base = 0;
	bool initialized = false;
	bool connected = false;
	uint8 pendingAddress = 0;
	// The address the core answers at: the last SET_ADDRESS whose status stage completed, or 0 after a bus reset.
	uint8 committedAddress = 0;
	bool addressPending = false;
	USBSetupBytes setupBytes;
	bool suspended = false;
	// A driven resume is running: RWUSIG is set, and the tick clears it after DriveResumeMs.
	bool driving = false;
	uint32 resumeStartTick = 0;
	// The global OUT NAK has been requested (SGONAK) and not yet cleared (CGONAK).
	bool globalOutNakRequested = false;
	// Index 0 is endpoint 0. The IN side of endpoint 0 holds the first TX block, and it is never released.
	EndpointState inputs[Family::EndpointCount];
	EndpointState outputs[Family::EndpointCount];


	// Sets the cached state back to that of a fresh adapter: the core is gone, so no address, endpoint or setup stage survives it.
	// The parameters stay.
	void ResetCachedState() {
		initialized = false;
		connected = false;
		pendingAddress = 0;
		committedAddress = 0;
		addressPending = false;
		setupBytes = USBSetupBytes{};
		suspended = false;
		driving = false;
		resumeStartTick = 0;
		globalOutNakRequested = false;
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			inputs[number] = EndpointState{};
			outputs[number] = EndpointState{};
		}
	}


	uint32 ReadReg(uint32 offset) const {
		return Family::ReadRegister(base + offset);
	}


	void WriteReg(uint32 offset, uint32 value) {
		Family::WriteRegister(base + offset, value);
	}


	EndpointState& StateOf(bool input, uint8 number) {
		return input ? inputs[number] : outputs[number];
	}


	const EndpointState& StateOf(bool input, uint8 number) const {
		return input ? inputs[number] : outputs[number];
	}


	// Ends a driven resume: RWUSIG clears and the driven state is dropped. The tick and the host resume both come here.
	void EndDrivenResume() {
		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) & ~USBDwc2Bit::DctlRwusig);
		driving = false;
	}


	// Clears the halt of endpoint 0 in both directions and the toggle of its IN side.
	void ClearControlHalt() {
		const uint32 inControl = ControlOffset(true, 0);
		const uint32 outControl = ControlOffset(false, 0);
		WriteReg(inControl, (ReadReg(inControl) & ~USBDwc2Bit::EpStall) | USBDwc2Bit::EpSd0pid);
		WriteReg(outControl, ReadReg(outControl) & ~USBDwc2Bit::EpStall);
		inputs[0].stalled = false;
		outputs[0].stalled = false;
	}


	// Halts an endpoint other than 0. An unarmed one is halted at once, after its transfer is dropped. An armed one is disabled the way
	// a close disables it (EPDIS with SNAK for IN; the global OUT NAK, then EPDIS in its interrupt, for OUT), and the halt is set when
	// the disable completes. The transfer is dropped without an event, and stalled reports the halt from this call.
	ResultStatus StallEndpoint(bool input, uint8 number) {
		EndpointState& state = StateOf(input, number);
		if (!state.open) {
			return ResultStatus::notExist;
		}

		state.stalled = true;
		state.transferActive = false;
		state.zlpArmed = false;
		state.startPending = false;
		if (!IsArmed(input, number)) {
			if (input) {
				SetEmptyInterrupt(number, false);
				FlushTxFifo(number);
			}

			const uint32 control = ControlOffset(input, number);
			WriteReg(control, ReadReg(control) | USBDwc2Bit::EpStall);
			return ResultStatus::ok;
		}

		state.closing = true;
		state.stallPending = true;
		const uint32 control = ControlOffset(input, number);
		if (input) {
			WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpdis | USBDwc2Bit::EpSnak);
		}
		else {
			SetGlobalOutNak();
		}

		return ResultStatus::ok;
	}


	// DIEPTXF of IN endpoint number (1 to 3). Endpoint 0 has DIEPTXF0 at its own offset, written at initialization.
	static uint32 DieptxfOffset(uint8 number) {
		return USBDwc2Register::DieptxfFirst + 4 * (number - 1);
	}


	// Gives the TX block of an IN endpoint back to the FIFO RAM. The register is cleared too, so no stale block stays in the core.
	void ReleaseTxBlock(uint8 number) {
		inputs[number].fifoWords = 0;
		WriteReg(DieptxfOffset(number), 0);
	}


	uint32 ControlOffset(bool input, uint8 number) const {
		return (input ? USBDwc2Register::InBase : USBDwc2Register::OutBase) + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpCtl;
	}


	bool IsArmed(bool input, uint8 number) const {
		return (ReadReg(ControlOffset(input, number)) & USBDwc2Bit::EpEpena) != 0;
	}


	// Lets the endpoint's interrupts through the endpoint mask: bit n for IN n, bit 16 + n for OUT n.
	void EnableEndpointInterrupt(bool input, uint8 number) {
		const uint32 bit = input ? (1U << number) : (1U << (USBDwc2Bit::DaintOutShift + number));
		WriteReg(USBDwc2Register::Daintmsk, ReadReg(USBDwc2Register::Daintmsk) | bit);
	}


	void DisableEndpointInterrupt(bool input, uint8 number) {
		const uint32 bit = input ? (1U << number) : (1U << (USBDwc2Bit::DaintOutShift + number));
		WriteReg(USBDwc2Register::Daintmsk, ReadReg(USBDwc2Register::Daintmsk) & ~bit);
	}


	// Closes an open endpoint. An unarmed IN endpoint is flushed and its block released at once. An armed one is disabled (EPDIS
	// with SNAK), and its release waits for the EPDISD interrupt. An unarmed OUT endpoint is set to NAK. An armed OUT endpoint
	// sets the global OUT NAK first, and the disable follows in the interrupt once that NAK is effective.
	void CloseNow(bool input, uint8 number) {
		EndpointState& state = StateOf(input, number);
		const uint32 control = ControlOffset(input, number);
		const bool armed = IsArmed(input, number);
		state.open = false;
		state.transferActive = false;
		state.zlpArmed = false;
		state.startPending = false;
		state.stallPending = false;
		state.stalled = false;
		if (input) {
			if (armed) {
				WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpdis | USBDwc2Bit::EpSnak);
				state.closing = true;
				return;
			}

			FlushTxFifo(number);
			ReleaseTxBlock(number);
			WriteReg(control, 0);
			DisableEndpointInterrupt(true, number);
			return;
		}

		if (armed) {
			state.closing = true;
			SetGlobalOutNak();
			return;
		}

		WriteReg(control, USBDwc2Bit::EpSnak);
		DisableEndpointInterrupt(false, number);
	}


	// Sets the global OUT NAK (SGONAK). GONAKEFF is unmasked first, so the interrupt reports when the NAK is effective.
	// A request that is pending or effective is not written again (RM0383, DCTL.SGONAK, checked against GONAKEFF).
	void SetGlobalOutNak() {
		if (globalOutNakRequested) {
			return;
		}

		WriteReg(USBDwc2Register::Gintmsk, ReadReg(USBDwc2Register::Gintmsk) | USBDwc2Bit::GintstsGonakeff);
		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) | USBDwc2Bit::DctlSgonak);
		globalOutNakRequested = true;
	}


	// The global OUT NAK is effective: each closing OUT endpoint is disabled. Its EPDIS stays set until the disable completes.
	// RM0383, DOEPCTL.EPDIS: the application sets the bit only while endpoint enable is set. A transfer that ended in the window between
	// SGONAK and GONAKEFF has cleared EPENA already, so that endpoint is finished here without a disable.
	void DisableClosingOutputs() {
		for (uint8 number = 1; number < Family::EndpointCount; number++) {
			if (!outputs[number].closing) {
				continue;
			}

			const uint32 control = ControlOffset(false, number);
			if ((ReadReg(control) & USBDwc2Bit::EpEpena) == 0) {
				FinishOutDisable(number);
				continue;
			}

			if ((ReadReg(control) & USBDwc2Bit::EpEpdis) == 0) {
				WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpdis);
			}
		}
	}


	// The disable of a closing OUT endpoint is complete: the endpoint is closed, or halted when a stall is pending. The global NAK is
	// cleared with the last closing endpoint.
	void FinishOutDisable(uint8 number) {
		outputs[number].closing = false;
		const uint32 control = ControlOffset(false, number);
		if (outputs[number].stallPending) {
			outputs[number].stallPending = false;
			WriteReg(control, ReadReg(control) | USBDwc2Bit::EpStall);
		}
		else {
			WriteReg(control, USBDwc2Bit::EpSnak);
			if (!outputs[number].open) {
				DisableEndpointInterrupt(false, number);
			}
			else if (number == 0) {
				ArmSetupReception();
			}
		}

		if (!AnyOutputClosing()) {
			WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) | USBDwc2Bit::DctlCgonak);
			globalOutNakRequested = false;
		}

		if (outputs[number].openPending) {
			ApplyOpen(false, number, outputs[number].pendingConfig, 0, 0);
		}

		if (outputs[number].startPending) {
			outputs[number].startPending = false;
			BeginOut(number);
		}
	}


	void ServeOutputEndpoints() {
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			const uint32 interruptOffset = USBDwc2Register::OutBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpInt;
			const uint32 flags = ReadReg(interruptOffset);
			if ((flags & USBDwc2Bit::IntXfrc) != 0) {
				WriteReg(interruptOffset, USBDwc2Bit::IntXfrc);
				OutSegmentDone(number);
			}

			if ((flags & USBDwc2Bit::IntEpdisd) == 0) {
				continue;
			}

			WriteReg(interruptOffset, USBDwc2Bit::IntEpdisd);
			if (outputs[number].closing) {
				FinishOutDisable(number);
			}
		}
	}


	void ServeInputEndpoints() {
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			const uint32 interruptOffset = USBDwc2Register::InBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpInt;
			const uint32 flags = ReadReg(interruptOffset);
			if ((flags & USBDwc2Bit::IntXfrc) != 0) {
				WriteReg(interruptOffset, USBDwc2Bit::IntXfrc);
				InSegmentDone(number);
			}

			if ((flags & USBDwc2Bit::IntTxfe) != 0) {
				WriteReg(interruptOffset, USBDwc2Bit::IntTxfe);
				if (inputs[number].transferActive && number != 0) {
					FeedIn(number);
					SetEmptyInterrupt(number, inputs[number].fed < inputs[number].inData.size());
				}
			}

			if ((flags & USBDwc2Bit::IntEpdisd) == 0) {
				continue;
			}

			WriteReg(interruptOffset, USBDwc2Bit::IntEpdisd);
			if (inputs[number].closing) {
				inputs[number].closing = false;
				FlushTxFifo(number);
				if (inputs[number].stallPending) {
					inputs[number].stallPending = false;
					const uint32 control = ControlOffset(true, number);
					WriteReg(control, ReadReg(control) | USBDwc2Bit::EpStall);
				}
				else if (!inputs[number].open) {
					ReleaseTxBlock(number);
					WriteReg(ControlOffset(true, number), 0);
					DisableEndpointInterrupt(true, number);
					if (inputs[number].openPending) {
						ApplyOpen(true, number, inputs[number].pendingConfig, inputs[number].pendingFifoStart, inputs[number].pendingFifoWords);
					}
				}
			}

			if (inputs[number].startPending) {
				inputs[number].startPending = false;
				BeginIn(number);
			}
		}
	}


	// Writes an open of an endpoint: the TX block of an IN endpoint (DIEPTXFn, with the endpoint disabled), the control register, and the
	// endpoint's interrupts.
	void ApplyOpen(bool input, uint8 number, const EndpointConfig& config, uint16 blockStart, uint16 blockWords) {
		EndpointState& state = StateOf(input, number);
		uint32 control = (config.maxPacketSize & USBDwc2Bit::EpMpsizMask) | USBDwc2Bit::EpUsbaep;
		control |= (config.type == USBEndpointType::Bulk ? USBDwc2Bit::EpTypeBulk : USBDwc2Bit::EpTypeInterrupt) << USBDwc2Bit::EpTypeShift;
		if (input) {
			state.fifoStart = blockStart;
			state.fifoWords = blockWords;
			WriteReg(DieptxfOffset(number), (static_cast<uint32>(blockWords) << USBDwc2Bit::DieptxfDepthShift) | blockStart);
			control |= static_cast<uint32>(number) << USBDwc2Bit::EpTxfnumShift;
		}
		else {
			control |= USBDwc2Bit::EpSnak;
		}

		WriteReg(ControlOffset(input, number), control);
		EnableEndpointInterrupt(input, number);
		state.open = true;
		state.openPending = false;
		state.type = config.type;
		state.maxPacketSize = config.maxPacketSize;
	}


	// The transfer-stop sequence (RM0383, "Transfer Stop Programming"). The transfer of an endpoint is dropped without an event. An armed
	// endpoint is disabled first: EPDIS with SNAK for IN, and the global OUT NAK for OUT. Its IN FIFO is flushed at the EPDISD, and the
	// endpoint stays open. An endpoint that is not armed has its IN FIFO flushed at once.
	void AbandonTransfer(bool input, uint8 number) {
		EndpointState& state = StateOf(input, number);
		state.transferActive = false;
		state.zlpArmed = false;
		state.startPending = false;
		if (!IsArmed(input, number)) {
			if (input) {
				SetEmptyInterrupt(number, false);
				FlushTxFifo(number);
			}

			return;
		}

		if (state.closing) {
			return;
		}

		state.closing = true;
		if (input) {
			const uint32 control = ControlOffset(true, number);
			WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpdis | USBDwc2Bit::EpSnak);
		}
		else {
			SetGlobalOutNak();
		}
	}


	// Starts a transfer that was deferred to a disable, as StartInTransfer() or StartOutTransfer() starts one.
	void BeginIn(uint8 number) {
		if (number == 0 || inputs[number].inData.empty()) {
			ArmNextIn(number);
		}
		else {
			StartBulkIn(number);
		}
	}


	void BeginOut(uint8 number) {
		ArmOut(number, number == 0 ? 1 : OutPacketCount(outputs[number]));
	}


	// The control pipe's transfers are dropped at a SETUP, a stall and a bus reset (see AbandonTransfer()).
	void AbandonControlPipe() {
		AbandonTransfer(true, 0);
		AbandonTransfer(false, 0);
	}


	// Arms the next packet of an IN transfer: the data that is not fed yet, or the zero-length packet once the data is all sent.
	void ArmNextIn(uint8 number) {
		EndpointState& state = inputs[number];
		const uint32 size = static_cast<uint32>(state.inData.size());
		if (state.fed < size) {
			// RM0383, "Generic non-periodic IN data transfers": the packet is armed first, then its data is written.
			const uint32 remaining = size - state.fed;
			const uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
			ArmIn(number, length, 1);
			WriteTxFifo(number, state.inData.subspan(state.fed, length));
			state.fed += length;
			return;
		}

		state.zlpArmed = true;
		ArmIn(number, 0, 1);
	}


	// The data packets of a transfer: the span in whole packets. The zero-length packet that follows a whole number of packets is not
	// counted here: the core sends a packet only from FIFO data, so it is armed on its own after the data completes (RM0383, "Generic
	// non-periodic IN data transfers"; see InSegmentDone()).
	static uint32 InPacketCount(const EndpointState& state) {
		const uint32 size = static_cast<uint32>(state.inData.size());
		return (size + state.maxPacketSize - 1) / state.maxPacketSize;
	}


	// The packets of an OUT buffer: one for an empty buffer, otherwise the buffer size in whole packets.
	static uint32 OutPacketCount(const EndpointState& state) {
		const uint32 size = static_cast<uint32>(state.outBuffer.size());
		if (size == 0) {
			return 1;
		}

		return (size + state.maxPacketSize - 1) / state.maxPacketSize;
	}


	// Starts an IN transfer of an endpoint other than 0: the packets that fit the FIFO are written, and the rest is fed from the empty
	// interrupt. All the packets are armed at once, so the core sends them one after another.
	void StartBulkIn(uint8 number) {
		EndpointState& state = inputs[number];
		// The transfer is armed before its data is written (RM0383, "Generic non-periodic IN data transfers").
		ArmIn(number, static_cast<uint32>(state.inData.size()), InPacketCount(state));
		FeedIn(number);
		SetEmptyInterrupt(number, state.fed < state.inData.size());
	}


	// Writes whole packets of the IN data into the TX FIFO while the FIFO has room for each one.
	void FeedIn(uint8 number) {
		EndpointState& state = inputs[number];
		const uint32 size = static_cast<uint32>(state.inData.size());
		const uint32 freeOffset = USBDwc2Register::InBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpTxfsts;
		while (state.fed < size) {
			const uint32 remaining = size - state.fed;
			const uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
			const uint32 words = (length + 3) / 4;
			if ((ReadReg(freeOffset) & USBDwc2Bit::DtxfstsFreeMask) < words) {
				return;
			}

			WriteTxFifo(number, state.inData.subspan(state.fed, length));
			state.fed += length;
		}
	}


	// Enables or disables the empty-FIFO interrupt of an IN endpoint (DIEPEMPMSK).
	void SetEmptyInterrupt(uint8 number, bool enabled) {
		const uint32 bit = 1U << number;
		const uint32 value = ReadReg(USBDwc2Register::Diepempmsk);
		WriteReg(USBDwc2Register::Diepempmsk, enabled ? (value | bit) : (value & ~bit));
	}


	// True when an IN transfer has a packet to send after the one that completed: data not fed yet, or the zero-length packet that a
	// whole number of packets asks for.
	static bool InRemains(const EndpointState& state) {
		const uint32 size = static_cast<uint32>(state.inData.size());
		if (state.fed < size) {
			return true;
		}

		return !state.zlpArmed && size > 0 && state.zeroLength && size % state.maxPacketSize == 0;
	}


	// True when the OUT transfer has received its last packet: a short packet, a full buffer, or a packet that did not fit.
	static bool OutDone(const EndpointState& state) {
		return state.overflowed || state.lastLength < state.maxPacketSize || state.stored >= state.outBuffer.size();
	}


	// Arms an IN endpoint for length bytes in packets packets. The transfer size is the byte count, and the count is the packet count.
	void ArmIn(uint8 number, uint32 length, uint32 packets) {
		WriteReg(USBDwc2Register::InBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpTsiz, length | (packets << USBDwc2Bit::TsizPktcntShift));
		const uint32 control = ControlOffset(true, number);
		WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpena | USBDwc2Bit::EpCnak);
	}


	// Arms packets packets of an OUT endpoint. The transfer size is the packet count times the maximum packet size, so each packet of
	// the buffer has its own room in the core.
	void ArmOut(uint8 number, uint32 packets) {
		const uint32 size = packets * outputs[number].maxPacketSize;
		WriteReg(USBDwc2Register::OutBase + number * USBDwc2Register::EndpointStride + USBDwc2Register::EpTsiz, size | (packets << USBDwc2Bit::TsizPktcntShift));
		const uint32 control = ControlOffset(false, number);
		WriteReg(control, ReadReg(control) | USBDwc2Bit::EpEpena | USBDwc2Bit::EpCnak);
	}


	// Writes the SETUP count of endpoint 0 OUT: 24 bytes in one packet, with STUPCNT 3 for three back-to-back SETUP packets. This is the
	// HAL's slave-mode shape (USB_EP0_OutStart). The count is written only while the endpoint is disabled, and EPENA is not set here: the
	// core receives a SETUP irrespective of EPENA (RM0383, "Control OUT").
	void ArmSetupReception() {
		const uint32 control = ControlOffset(false, 0);
		if ((ReadReg(control) & USBDwc2Bit::EpEpena) != 0) {
			return;
		}

		WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpTsiz, USBDwc2Bit::SetupXfrsiz | USBDwc2Bit::TsizPktcntOne | USBDwc2Bit::SetupStupcntThree);
		WriteReg(control, ReadReg(control) | USBDwc2Bit::EpUsbaep);
	}


	// Writes the bytes into the TX FIFO of an IN endpoint, one word at a time.
	void WriteTxFifo(uint8 number, std::span<const uint8> bytes) {
		const uintptr_t fifo = base + USBDwc2Register::FifoBase + number * USBDwc2Register::FifoStride;
		for (std::size_t offset = 0; offset < bytes.size(); offset += 4) {
			uint32 word = 0;
			for (std::size_t i = 0; i < 4 && offset + i < bytes.size(); i++) {
				word |= static_cast<uint32>(bytes[offset + i]) << (8 * i);
			}

			Family::WriteFifo(fifo, word);
		}
	}


	// Reads the bytes of the current receive FIFO entry.
	// The FIFO is read by 32-bit words. A whole word is stored as it is, which puts its first byte first on a little-endian core (the
	// F4 is one); the last word of a length that is not a multiple of 4 gives its bytes one by one, and the bytes past the length stay
	// unwritten.
	void ReadRxBytes(std::span<uint8> bytes) {
		static_assert(std::endian::native == std::endian::little, "The FIFO words are stored whole, so the core must be little-endian");

		std::size_t offset = 0;
		for (; bytes.size() - offset >= 4; offset += 4) {
			const uint32 word = Family::ReadFifo(base + USBDwc2Register::FifoBase);
			__builtin_memcpy(bytes.data() + offset, &word, 4);
		}

		if (offset < bytes.size()) {
			const uint32 word = Family::ReadFifo(base + USBDwc2Register::FifoBase);
			for (std::size_t i = 0; offset + i < bytes.size(); i++) {
				bytes[offset + i] = static_cast<uint8>(word >> (8 * i));
			}
		}
	}


	// Drains the receive FIFO. An OUT packet goes to its transfer, a SETUP packet to the setup buffer, and a SETUP completion starts the
	// control request. The entries of the global OUT NAK and of an OUT completion carry nothing the port needs.
	void ServeReceiveFifo() {
		while ((ReadReg(USBDwc2Register::Gintsts) & USBDwc2Bit::GintstsRxflvl) != 0) {
			const uint32 status = ReadReg(USBDwc2Register::Grxstsp);
			const uint8 number = static_cast<uint8>(status & USBDwc2Bit::GrxstspEpnumMask);
			const uint32 count = (status >> USBDwc2Bit::GrxstspBcntShift) & USBDwc2Bit::GrxstspBcntMask;
			const uint32 pktsts = (status >> USBDwc2Bit::GrxstspPktstsShift) & USBDwc2Bit::GrxstspPktstsMask;
			if (pktsts == USBDwc2Bit::PktstsOutData) {
				// Not zeroed: ReadRxBytes writes the length, and OutPacket reads that length only.
				uint8 packet[ControlMaxPacketSize];
				const uint32 length = count < sizeof(packet) ? count : static_cast<uint32>(sizeof(packet));
				ReadRxBytes(std::span<uint8>(packet, length));
				OutPacket(number, std::span<const uint8>(packet, length));
			}
			else if (pktsts == USBDwc2Bit::PktstsSetupData) {
				ReadRxBytes(std::span<uint8>(setupBytes.bytes));
			}
			else if (pktsts == USBDwc2Bit::PktstsSetupComplete) {
				HandleSetup();
			}
		}
	}


	// An OUT packet of a transfer: stored when it fits the room left, otherwise dropped with DataOverrun. A packet on an endpoint with no
	// transfer in flight is dropped without an event.
	void OutPacket(uint8 number, std::span<const uint8> bytes) {
		EndpointState& state = outputs[number];
		if (!state.transferActive) {
			return;
		}

		state.lastLength = static_cast<uint32>(bytes.size());
		const uint32 room = static_cast<uint32>(state.outBuffer.size()) - state.stored;
		if (bytes.size() > room) {
			state.overflowed = true;
			CallError(Error::DataOverrun);
			return;
		}

		CopyBytes(state.outBuffer.data() + state.stored, bytes.data(), bytes.size());
		state.stored += static_cast<uint32>(bytes.size());
	}


	// The OUT completion of a transfer. Endpoint 0 arms one packet at a time, so its next packet is armed until the transfer is done.
	// Another endpoint had all its packets armed, so the completion ends its transfer.
	void OutSegmentDone(uint8 number) {
		EndpointState& state = outputs[number];
		if (!state.transferActive) {
			return;
		}

		if (number == 0 && !OutDone(state)) {
			ArmOut(number, 1);
			return;
		}

		FinishOut(number);
	}


	// Ends an OUT transfer. Endpoint 0 is enabled for the next SETUP again; another endpoint is set to NAK until it is armed.
	void FinishOut(uint8 number) {
		EndpointState& state = outputs[number];
		state.transferActive = false;
		if (number == 0) {
			ArmSetupReception();
		}
		else {
			const uint32 control = ControlOffset(false, number);
			WriteReg(control, ReadReg(control) | USBDwc2Bit::EpSnak);
		}

		CallTransferComplete(number, state.stored);
	}


	// The IN completion of a transfer. The data is all sent when the completion comes, so what remains is the zero-length packet of a
	// whole number of packets: it is armed on its own (XFRSIZ 0, PKTCNT 1) and its completion ends the transfer. Endpoint 0 arms its data
	// one packet at a time, so its next data packet is armed here while data remains.
	void InSegmentDone(uint8 number) {
		EndpointState& state = inputs[number];
		if (!state.transferActive) {
			return;
		}

		if (InRemains(state)) {
			ArmNextIn(number);
			return;
		}

		FinishIn(number);
	}


	// Ends an IN transfer. The status stage of a SET_ADDRESS request is the zero-length IN packet of endpoint 0: the address is written
	// to DCFG before the completion, so the completion sees the new address.
	void FinishIn(uint8 number) {
		EndpointState& state = inputs[number];
		state.transferActive = false;
		SetEmptyInterrupt(number, false);
		const uint32 size = static_cast<uint32>(state.inData.size());
		if (number == 0 && size == 0 && addressPending) {
			committedAddress = pendingAddress;
			addressPending = false;
		}

		CallTransferComplete(static_cast<uint8>(0x80U | number), size);
	}


	// A SETUP packet has been received. The completions the hardware finished before it are reported first, the other control transfers
	// are dropped, the halt of endpoint 0 is cleared, a pending SET_ADDRESS is discarded, endpoint 0 OUT is armed for the next SETUP, and
	// only then the request is delivered.
	void HandleSetup() {
		const uint32 inInterrupt = ReadReg(USBDwc2Register::InBase + USBDwc2Register::EpInt);
		const uint32 outInterrupt = ReadReg(USBDwc2Register::OutBase + USBDwc2Register::EpInt);
		// The control transfers that are complete are reported first. The ones that are not are stopped before any callback runs, so a
		// request that a completion's callback starts is not stopped by this SETUP.
		const bool inDone = (inInterrupt & USBDwc2Bit::IntXfrc) != 0 && inputs[0].transferActive && !InRemains(inputs[0]);
		const bool outDone = (outInterrupt & USBDwc2Bit::IntXfrc) != 0 && outputs[0].transferActive && OutDone(outputs[0]);
		WriteReg(USBDwc2Register::InBase + USBDwc2Register::EpInt, inInterrupt & USBDwc2Bit::IntXfrc);
		WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpInt, outInterrupt & USBDwc2Bit::IntXfrc);
		if (!inDone) {
			AbandonTransfer(true, 0);
		}

		if (!outDone) {
			AbandonTransfer(false, 0);
		}

		if (inDone) {
			FinishIn(0);
		}

		if (outDone) {
			FinishOut(0);
		}
		const uint32 inControl = USBDwc2Register::InBase + USBDwc2Register::EpCtl;
		const uint32 outControl = USBDwc2Register::OutBase + USBDwc2Register::EpCtl;
		WriteReg(inControl, ReadReg(inControl) & ~USBDwc2Bit::EpStall);
		WriteReg(outControl, ReadReg(outControl) & ~USBDwc2Bit::EpStall);
		WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpInt, USBDwc2Bit::IntStup | USBDwc2Bit::IntB2bstup | USBDwc2Bit::IntXfrc);
		if ((outInterrupt & USBDwc2Bit::IntB2bstup) != 0) {
			CallError(Error::Unknown);
		}

		if (addressPending) {
			WriteReg(USBDwc2Register::Dcfg, (ReadReg(USBDwc2Register::Dcfg) & ~USBDwc2Bit::DcfgDadMask) | (static_cast<uint32>(committedAddress) << USBDwc2Bit::DcfgDadShift));
			addressPending = false;
		}

		ArmSetupReception();
		CallSetup(setupBytes);
	}


	bool AnyOutputClosing() const {
		for (uint8 number = 1; number < Family::EndpointCount; number++) {
			if (outputs[number].closing) {
				return true;
			}
		}

		return false;
	}


	// First fit over the FIFO RAM above the receive FIFO. A held block of an IN endpoint is skipped; skip names the IN endpoint whose
	// block is not held (a reconfiguration), or -1. Returns false when no gap is large enough.
	bool FindFifoBlock(uint16 words, uint16& start, int skip) const {
		const FifoSearch search{this, skip};
		uint32 found = 0;
		if (!PortBlockSearch::FindFirstFit(Family::RxFifoWords, Family::FifoWords, words, 1, &FifoConflictEnd, &search, found)) {
			return false;
		}

		start = static_cast<uint16>(found);
		return true;
	}


	// The search's context: the port, and the IN endpoint whose held blocks are not counted (-1 for none).
	struct FifoSearch {
		const USBDwc2* port;
		int skip;
	};


	// The held blocks of the IN endpoints, and the blocks their deferred opens reserve, are the conflicts of a candidate.
	static uint32 FifoConflictEnd(const void* context, uint32 start, uint32 size) {
		const FifoSearch& search = *static_cast<const FifoSearch*>(context);
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			if (static_cast<int>(number) == search.skip) {
				continue;
			}

			const EndpointState& held = search.port->inputs[number];
			if (held.fifoWords != 0) {
				const uint32 end = PortBlockSearch::OverlapEnd(start, size, held.fifoStart, held.fifoWords);
				if (end != 0) {
					return end;
				}
			}

			if (held.openPending && held.pendingFifoWords != 0) {
				const uint32 end = PortBlockSearch::OverlapEnd(start, size, held.pendingFifoStart, held.pendingFifoWords);
				if (end != 0) {
					return end;
				}
			}
		}

		return 0;
	}


	// Resets the core and waits for the reset bit to clear and the AHB to be idle. Each wait is bounded by the timeout.
	ResultStatus CoreReset() {
		WriteReg(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlCsrst);
		ResultStatus status = WaitForBit(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlCsrst, false, USBDwc2Timing::CoreResetTimeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		System::DelayUs(1);
		return WaitForBit(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlAhbidl, true, USBDwc2Timing::CoreResetTimeoutMs);
	}


	// Forces the device mode. The mode takes effect 25 ms after the write (RM0383 section 22.16.2, GUSBCFG), so the core is read
	// until that time has passed, and the current mode is checked after it.
	ResultStatus ForceDeviceMode() {
		const uint32 gusbcfg = ReadReg(USBDwc2Register::Gusbcfg);
		const uint32 trdt = USBDwc2Timing::TurnaroundAhb96Mhz << USBDwc2Bit::GusbcfgTrdtShift;
		WriteReg(USBDwc2Register::Gusbcfg, (gusbcfg & ~(USBDwc2Bit::GusbcfgTrdtMask << USBDwc2Bit::GusbcfgTrdtShift)) | trdt | USBDwc2Bit::GusbcfgFdmod);
		const uint32 start = System::GetTick32();
		while (!Ticks::Elapsed(System::GetTick32(), start, USBDwc2Timing::DeviceModeWaitMs)) {
			ReadReg(USBDwc2Register::Gintsts);
		}

		if ((ReadReg(USBDwc2Register::Gintsts) & USBDwc2Bit::GintstsCmod) != 0) {
			return ResultStatus::notReady;
		}

		return ResultStatus::ok;
	}


	ResultStatus FlushRxFifo() {
		WriteReg(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlRxfflsh);
		return WaitForBit(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlRxfflsh, false, USBDwc2Timing::FifoFlushTimeoutMs);
	}


	// Flushes the TX FIFO of an IN endpoint, or every TX FIFO with FifoSelectAll. A timeout is reported as Error::Unknown.
	ResultStatus FlushTxFifo(uint32 selector) {
		WriteReg(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlTxfflsh | (selector << USBDwc2Bit::GrstctlTxfnumShift));
		const ResultStatus status = WaitForBit(USBDwc2Register::Grstctl, USBDwc2Bit::GrstctlTxfflsh, false, USBDwc2Timing::FifoFlushTimeoutMs);
		if (status != ResultStatus::ok) {
			CallError(Error::Unknown);
		}

		return status;
	}


	// Reads the register until the bit has the wanted value. False when the timeout passes first. The waits end on their time bound alone,
	// as the ENS adapters do.
	ResultStatus WaitForBit(uint32 offset, uint32 bit, bool set, uint32 timeoutMs) {
		const uint32 start = System::GetTick32();
		while (((ReadReg(offset) & bit) != 0) != set) {
			if (Ticks::Elapsed(System::GetTick32(), start, timeoutMs)) {
				return ResultStatus::notReady;
			}
		}

		return ResultStatus::ok;
	}
};
