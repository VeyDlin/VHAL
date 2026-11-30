#pragma once
#include <Adapter/USBDeviceAdapter.h>
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <cstdint>
#include <span>


// Register-level driver of the Synopsys DesignWare USB 2.0 OTG core in device mode (DWC2; the STM32F4 "OTG_FS" block, RM0383
// section 22). The code lives here once. A family derives the adapter from USBDwc2<Family> and supplies the Family policy:
//   EndpointCount        IN and OUT endpoints of the core, endpoint 0 included (4 on the F4)
//   FifoWords            32-bit words of dedicated FIFO RAM (320 on the F4, RM0383 section 22.1)
//   RxFifoWords          words of the shared receive FIFO that the port sets at initialization (64, section 1.7 of the design)
//   IsClockEnabled()     the peripheral clock is on; the registers cannot be read or written otherwise
//   ReadRegister(address), WriteRegister(address, value)   32-bit register accesses at an absolute address
//   ReadFifo(address), WriteFifo(address, value)           32-bit accesses to the data FIFOs (any FIFO address reads the receive FIFO)
//
// Interrupts: IrqHandler() serves the whole controller; the application calls it from the OTG_FS_IRQn vector only.
//
// This revision implements the core reset, the device mode, the soft connect, the bus reset, the enumeration speed and the
// start-of-frame event. The endpoint and transfer members are not implemented yet and return notSupported.


// Offsets from the peripheral base, in bytes, as in the CMSIS header stm32f411xe.h (USB_OTG_GlobalTypeDef, USB_OTG_DeviceTypeDef,
// USB_OTG_INEndpointTypeDef and USB_OTG_OUTEndpointTypeDef).
struct USBDwc2Register {
	static constexpr uint32 Gotgctl = 0x000;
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
	static constexpr uint32 Daint = 0x818;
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
	static constexpr uint32 GrstctlAhbidl = 1U << 31;
	static constexpr uint32 GusbcfgTrdtShift = 10;
	static constexpr uint32 GusbcfgTrdtMask = 0xFU;
	static constexpr uint32 GusbcfgFdmod = 1U << 30;
	static constexpr uint32 GccfgPwrdwn = 1U << 16;
	static constexpr uint32 GccfgNovbussens = 1U << 21;
	static constexpr uint32 GintstsCmod = 1U << 0;
	static constexpr uint32 GintstsSof = 1U << 3;
	static constexpr uint32 GintstsUsbrst = 1U << 12;
	static constexpr uint32 GintstsEnumdne = 1U << 13;
	static constexpr uint32 DcfgDspdFull48 = 0x3U;
	static constexpr uint32 DcfgDadMask = 0x7FU << 4;
	static constexpr uint32 DctlRwusig = 1U << 0;
	static constexpr uint32 DctlSdis = 1U << 1;
	static constexpr uint32 DstsEnumspdShift = 1;
	static constexpr uint32 DstsEnumspdMask = 0x3U;
	static constexpr uint32 DstsEnumspdFull48 = 0x3U;
	static constexpr uint32 DstsFnsofShift = 8;
	static constexpr uint32 DstsFnsofMask = 0x7FFU;
	static constexpr uint32 EpUsbaep = 1U << 15;
};


// The turnaround time of the USB block for an AHB clock of 90 MHz to 100 MHz (RM0383 Table 132, GUSBCFG.TRDT).
struct USBDwc2Timing {
	static constexpr uint32 TurnaroundAhb96Mhz = 0x6;
	static constexpr uint32 CoreResetTimeoutMs = 10;
	static constexpr uint32 DeviceModeWaitMs = 25;
	// A bounded wait ends after this many register reads even when the tick does not move, so a dead clock gives notReady.
	static constexpr uint32 MaxPolls = 100000;
};


template<typename Family>
class USBDwc2 : public USBDeviceAdapter {
public:
	USBDwc2(uintptr_t registerBase) : base(registerBase) { }


	// The table of the core has a fixed number of endpoints, so the call only validates. It refuses a change while connected.
	virtual ResultStatus SetHighestEndpointNumber(uint8 highest) override {
		if (IsConnected()) {
			return ResultStatus::busy;
		}

		if (highest >= Family::EndpointCount) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// Clears the soft disconnect, so the host sees the device. Thread context.
	virtual ResultStatus Connect() override {
		if (!initialized) {
			return ResultStatus::notReady;
		}

		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) & ~USBDwc2Bit::DctlSdis);
		connected = true;
		return ResultStatus::ok;
	}


	// Sets the soft disconnect. Endpoints stay open; the core closes them.
	virtual ResultStatus Disconnect() override {
		if (!initialized) {
			return ResultStatus::notReady;
		}

		WriteReg(USBDwc2Register::Dctl, ReadReg(USBDwc2Register::Dctl) | USBDwc2Bit::DctlSdis);
		connected = false;
		return ResultStatus::ok;
	}


	virtual bool IsConnected() const override {
		return connected;
	}


	virtual ResultStatus SetAddress(uint8 address) override {
		if (address > 127) {
			return ResultStatus::invalidParameter;
		}

		pendingAddress = address;
		return ResultStatus::ok;
	}


	virtual ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		(void)config;
		return ResultStatus::notSupported;
	}


	virtual ResultStatus CloseEndpoint(uint8 address) override {
		(void)address;
		return ResultStatus::notSupported;
	}


	virtual void CloseAllEndpoints() override { }


	virtual ResultStatus StartInTransfer(uint8 address, std::span<const uint8> data, bool sendZeroLengthPacket) override {
		(void)address;
		(void)data;
		(void)sendZeroLengthPacket;
		return ResultStatus::notSupported;
	}


	virtual ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		(void)address;
		(void)buffer;
		return ResultStatus::notSupported;
	}


	virtual ResultStatus Stall(uint8 address) override {
		(void)address;
		return ResultStatus::notSupported;
	}


	virtual ResultStatus ClearStall(uint8 address) override {
		(void)address;
		return ResultStatus::notSupported;
	}


	virtual bool IsStalled(uint8 address) const override {
		(void)address;
		return false;
	}


	virtual ResultStatus RemoteWakeup() override {
		return ResultStatus::notSupported;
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
	}


protected:
	// Power-up, as the fsdev port does it: the core is reset, the device mode is forced and waited for, the clock and VBUS
	// settings are made, the device is held disconnected, and the interrupts are enabled last.
	virtual ResultStatus Initialization() override {
		initialized = false;
		connected = false;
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

		WriteReg(USBDwc2Register::Gccfg, USBDwc2Bit::GccfgNovbussens | USBDwc2Bit::GccfgPwrdwn);
		WriteReg(USBDwc2Register::Dcfg, USBDwc2Bit::DcfgDspdFull48);
		WriteReg(USBDwc2Register::Dctl, USBDwc2Bit::DctlSdis);
		WriteReg(USBDwc2Register::Gintsts, 0xFFFFFFFFU);
		uint32 mask = USBDwc2Bit::GintstsUsbrst | USBDwc2Bit::GintstsEnumdne;
		if (parameters.startOfFrameEvents) {
			mask |= USBDwc2Bit::GintstsSof;
		}

		WriteReg(USBDwc2Register::Gintmsk, mask);
		WriteReg(USBDwc2Register::Gahbcfg, USBDwc2Bit::GahbcfgGint);
		connected = false;
		initialized = true;
		return AfterInitialization();
	}


	// The bus reset: the address is cleared, endpoint 0 is opened again with its 64-byte buffers, and the port's event follows.
	// The endpoints of the other numbers are closed by the endpoint support of this port.
	void BusReset() {
		WriteReg(USBDwc2Register::Dcfg, ReadReg(USBDwc2Register::Dcfg) & ~USBDwc2Bit::DcfgDadMask);
		pendingAddress = 0;
		WriteReg(USBDwc2Register::InBase + USBDwc2Register::EpCtl, USBDwc2Bit::EpUsbaep);
		WriteReg(USBDwc2Register::OutBase + USBDwc2Register::EpCtl, USBDwc2Bit::EpUsbaep);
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
	uintptr_t base = 0;
	bool initialized = false;
	bool connected = false;
	uint8 pendingAddress = 0;


	uint32 ReadReg(uint32 offset) const {
		return Family::ReadRegister(base + offset);
	}


	void WriteReg(uint32 offset, uint32 value) {
		Family::WriteRegister(base + offset, value);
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
		uint32 polls = 0;
		while (!Ticks::Elapsed(System::GetTick32(), start, USBDwc2Timing::DeviceModeWaitMs)) {
			if (++polls > USBDwc2Timing::MaxPolls) {
				return ResultStatus::notReady;
			}

			ReadReg(USBDwc2Register::Gintsts);
		}

		if ((ReadReg(USBDwc2Register::Gintsts) & USBDwc2Bit::GintstsCmod) != 0) {
			return ResultStatus::notReady;
		}

		return ResultStatus::ok;
	}


	// Reads the register until the bit has the wanted value. False when the timeout passes first, or after a bounded count of reads.
	ResultStatus WaitForBit(uint32 offset, uint32 bit, bool set, uint32 timeoutMs) {
		const uint32 start = System::GetTick32();
		uint32 polls = 0;
		while (((ReadReg(offset) & bit) != 0) != set) {
			if (Ticks::Elapsed(System::GetTick32(), start, timeoutMs) || ++polls > USBDwc2Timing::MaxPolls) {
				return ResultStatus::notReady;
			}
		}

		return ResultStatus::ok;
	}
};
