#pragma once
#include <Adapter/USBDeviceAdapter.h>
#include <Adapter/Port/ESP32/Common/PortBlockSearchESP.h>
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>


// Register-level driver of the Synopsys DesignWare USB 2.0 OTG core of the ESP32-P4 (DWC2 4.00a, the OTG HS block with its UTMI PHY).
// The core runs at high speed when the parameters set highSpeed (DCFG.DSPD 0), and at full speed on the HS PHY otherwise (DCFG.DSPD 1).
// A copy of the F4 core (Port/STM32/Common/USBDwc2.h), changed for the P4 only: no GCCFG, the UTMI GUSBCFG bits, the DCFG.DSPD choice
// between high and full speed, the GOTGCTL B-session override, and a release hook for the PHY and the interrupt (ReleasePeripheral()).
// The code lives here once for the P4. A family supplies the Family policy:
//   EndpointCount        IN and OUT endpoints of the core, endpoint 0 included (8 on the P4, USBDwc2P4Limits.h)
//   FifoWords            32-bit words of dedicated FIFO RAM (896 on the P4)
//   RxFifoWords          words of the shared receive FIFO, at the start of the FIFO RAM (256 on the P4)
//   IsClockEnabled()     the peripheral clock is on; the registers cannot be read or written otherwise
//   ResetPeripheral()    the reset of the instance, when the family has one of its own
//   ReadRegister(address), WriteRegister(address, value)   32-bit register accesses at an absolute address
//   ReadFifo(address), WriteFifo(address, value)           32-bit accesses to the data FIFOs (any FIFO address reads the receive FIFO)
//
// Interrupts: IrqHandler() serves the whole controller; the adapter calls it from the interrupt it allocated (USBDeviceAdapterESP.h).
//
// Implemented: the core reset and the device mode (the 25 ms wait), the soft connect, the bus reset, the enumeration speed, the
// start-of-frame event, the suspend, host resume and driven remote wakeup, endpoint 0 with the SETUP and the control stages, bulk and
// interrupt IN and OUT transfers with the TX FIFO fed from the empty interrupt, the stall and its clear, and the endpoint open and close
// with a first-fit TX FIFO allocation. Isochronous endpoints return notSupported.
//
// The TX FIFO of each IN endpoint is a block of the FIFO RAM above the receive FIFO. It is placed first-fit when the endpoint opens and
// released when the endpoint closes. An armed endpoint is disabled by the core first (the transfer-stop sequence, RM0383 section 22.17),
// so its block is released at the disable completion. A closing OUT endpoint uses the global OUT NAK for that.
//
// Buffer DMA (Family::BufferDma, the family's choice): the core's AHB master moves the packets between the FIFOs and memory, so the CPU
// does no FIFO access (the slave FIFO cost about 80 CPU cycles per word on the P4). The receive FIFO interrupt is masked, as ST does
// (stm32f4xx_ll_usb.c:441). Endpoint 0 always goes through its bounce packets, one at a time (the setup area and the EP0 packets). Another
// endpoint goes zero-copy when its span is word-aligned (IN) or cache-line aligned (OUT) and reachable by the DMA, and otherwise through
// its 512-byte bounce packet. The bounce store is the cost of the mode: 192 + 7 x 2 x 512 = 7360 bytes on the P4, in DMA-capable RAM.
// The cache is synced with the family's CacheWriteBack() before the core reads a buffer and CacheInvalidate() after it wrote one
// (IDF components/usb/hcd_dwc.c:300-320).


// Offsets from the peripheral base, in bytes: the DWC2 layout as IDF's register struct usb_dwc_struct.h gives it for the P4. The F4
// names of the same layout are the CMSIS ones in stm32f411xe.h. GOTGCTL is at 0x000. GCCFG at 0x038 is reserved on the P4, so it is not
// declared here, and the port never writes it. PCGCCTL is at 0xE00.
struct USBDwc2ESPRegister {
	static constexpr uint32 Gotgctl = 0x000;
	static constexpr uint32 Gahbcfg = 0x008;
	static constexpr uint32 Gusbcfg = 0x00C;
	static constexpr uint32 Grstctl = 0x010;
	static constexpr uint32 Gintsts = 0x014;
	static constexpr uint32 Gintmsk = 0x018;
	static constexpr uint32 Grxstsp = 0x020;
	static constexpr uint32 Grxfsiz = 0x024;
	static constexpr uint32 Dieptxf0 = 0x028;
	static constexpr uint32 DieptxfFirst = 0x104;
	static constexpr uint32 Dcfg = 0x800;
	static constexpr uint32 Dctl = 0x804;
	static constexpr uint32 Dsts = 0x808;
	static constexpr uint32 Diepmsk = 0x810;
	static constexpr uint32 Doepmsk = 0x814;
	static constexpr uint32 Daintmsk = 0x81C;
	static constexpr uint32 Diepempmsk = 0x834;
	// The power and clock gating register. Cleared before the device setup (ST HAL stm32f4xx_ll_usb.c:351, "Restart the Phy Clock").
	static constexpr uint32 Pcgcctl = 0xE00;
	static constexpr uint32 InBase = 0x900;
	static constexpr uint32 OutBase = 0xB00;
	static constexpr uint32 EndpointStride = 0x20;
	// Offsets inside an endpoint's block.
	static constexpr uint32 EpCtl = 0x00;
	static constexpr uint32 EpInt = 0x08;
	static constexpr uint32 EpTsiz = 0x10;
	static constexpr uint32 EpTxfsts = 0x18;
	// The DMA address of the endpoint: DIEPDMA or DOEPDMA at 0x14 of the block (ST HAL stm32f4xx_ll_usb.h, DIEPDMA and DOEPDMA of USB_OTG_INEndpointTypeDef).
	static constexpr uint32 EpDma = 0x14;
	// The push/pop base and stride of the F4 core, kept for the P4. TRM 44.4.2.2 gives 4 KB of push/pop space per endpoint, and the
	// offsets are in a register figure that is an image in the TRM text. To be checked on the board.
	static constexpr uint32 FifoBase = 0x1000;
	static constexpr uint32 FifoStride = 0x1000;
};


// Bit positions of the registers the port reads or writes.
struct USBDwc2ESPBit {
	static constexpr uint32 GahbcfgGint = 1U << 0;
	// GAHBCFG.DMAEN, and HBSTLEN 0 (SINGLE) on the P4, as IDF sets them (components/hal/usb_dwc_hal.c:90 and :111, the default burst of
	// set_defaults(); usb_dwc_ll.h has the field positions). The bursts are the board's to try, so the value is named here and nowhere else.
	static constexpr uint32 GahbcfgDmaen = 1U << 5;
	static constexpr uint32 GahbcfgHbstlenSingle = 0x0U << 1;
	static constexpr uint32 GrstctlCsrst = 1U << 0;
	static constexpr uint32 GrstctlRxfflsh = 1U << 4;
	static constexpr uint32 GrstctlTxfflsh = 1U << 5;
	static constexpr uint32 GrstctlTxfnumShift = 6;
	static constexpr uint32 GrstctlAhbidl = 1U << 31;
	// GUSBCFG of the UTMI PHY. PHYIF 1 is the 16-bit interface, ULPI_UTMI_SEL 0 is UTMI, PHYSEL 0 is the HS PHY (IDF usb_dwc_ll.h:228-233,
	// which the host path sets the same way at usb_dwc_hal.c:117-119).
	static constexpr uint32 GusbcfgPhyif = 1U << 3;
	static constexpr uint32 GusbcfgUlpiUtmiSel = 1U << 4;
	static constexpr uint32 GusbcfgPhysel = 1U << 6;
	// TOUTCAL is bits 0 to 2 (IDF usb_dwc_struct.h, gusbcfg toutcal).
	static constexpr uint32 GusbcfgToutcalMask = 0x7U;
	static constexpr uint32 GusbcfgTrdtShift = 10;
	static constexpr uint32 GusbcfgTrdtMask = 0xFU;
	static constexpr uint32 GusbcfgFdmod = 1U << 30;
	// GOTGCTL: the B-session valid override. On the P4 board B-session valid reads 0 with the cable attached (GOTGCTL read on the chip),
	// so the device stays off the bus without the override. The ST HAL sets the same two bits before the soft connect
	// (Periphery/Adapter/Port/STM32/F4/Drivers/HAL/Src/stm32f4xx_ll_usb.c:318-320; the bit positions are in stm32f412cx.h:11640-11643).
	static constexpr uint32 GotgctlBvalOvEn = 1U << 6;
	static constexpr uint32 GotgctlBvalOvVal = 1U << 7;
	static constexpr uint32 GintstsCmod = 1U << 0;
	static constexpr uint32 GintstsSof = 1U << 3;
	static constexpr uint32 GintstsGonakeff = 1U << 7;
	static constexpr uint32 GintstsUsbrst = 1U << 12;
	static constexpr uint32 GintstsEnumdne = 1U << 13;
	static constexpr uint32 GintstsUsbsusp = 1U << 11;
	static constexpr uint32 GintstsWkupint = 1U << 31;
	static constexpr uint32 GintstsIepint = 1U << 18;
	static constexpr uint32 GintstsOepint = 1U << 19;
	// DCFG.DSPD 0 is high speed, and DCFG.DSPD 1 is full speed on the HS PHY (ST HAL stm32f4xx_ll_usb.h:269, USB_OTG_SPEED_HIGH, and
	// :270, USB_OTG_SPEED_HIGH_IN_FULL). The port writes 0 when the parameters set highSpeed, and 1 otherwise.
	static constexpr uint32 DcfgDspdHighSpeed = 0x0U;
	static constexpr uint32 DcfgDspdFullSpeedOnHsPhy = 0x1U;
	static constexpr uint32 DcfgDadShift = 4;
	static constexpr uint32 DcfgDadMask = 0x7FU << DcfgDadShift;
	static constexpr uint32 DctlRwusig = 1U << 0;
	static constexpr uint32 DctlSdis = 1U << 1;
	static constexpr uint32 DctlSgonak = 1U << 9;
	static constexpr uint32 DctlCgonak = 1U << 10;
	static constexpr uint32 DstsEnumspdShift = 1;
	static constexpr uint32 DstsEnumspdMask = 0x3U;
	// DSTS.ENUMSPD 0 is high speed on the HS PHY, and 1 is full speed on a 30/60 MHz PHY (ST HAL stm32f4xx_ll_usb.h:312 and :313,
	// DSTS_ENUMSPD_HS_PHY_30MHZ_OR_60MHZ and DSTS_ENUMSPD_FS_PHY_30MHZ_OR_60MHZ). The enumerated value is the one thing the board must confirm.
	static constexpr uint32 DstsEnumspdHighSpeed = 0x0U;
	static constexpr uint32 DstsEnumspdFullSpeed = 0x1U;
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
	// The setup packet received flag of the OUT endpoint (DOEPINT bit 15): ST clears it before the setup callback (stm32f4xx_hal_pcd.c:2361-2365).
	static constexpr uint32 IntStpktrx = 1U << 15;
	static constexpr uint32 IntEpdisd = 1U << 1;
	static constexpr uint32 IntStup = 1U << 3;
	static constexpr uint32 IntB2bstup = 1U << 6;
	static constexpr uint32 GintstsRxflvl = 1U << 4;
	static constexpr uint32 EpCnak = 1U << 26;
	// The packet count in the transfer size register (PKTCNT starts at bit 19), and the count of one packet.
	static constexpr uint32 TsizPktcntShift = 19;
	static constexpr uint32 TsizPktcntOne = 1U << TsizPktcntShift;
	// XFRSIZ is the low 19 bits of DIEPTSIZ and DOEPTSIZ, and PKTCNT is 10 bits above it (ST's USB_OTG_DIEPTSIZ_XFRSIZ and _PKTCNT, stm32f4xx.h).
	static constexpr uint32 TsizXfrsizMask = 0x7FFFFU;
	static constexpr uint32 DmaPktcntMask = 0x3FFU;
	static constexpr uint32 IntTxfe = 1U << 7;
	// DOEPINT.OTEPSPR: the status phase of a control transfer was received (ST's USB_OTG_DOEPINT_OTEPSPR, stm32f4xx.h bit 5).
	static constexpr uint32 IntOtepspr = 1U << 5;
	// The SETUP transfer size and the STUPCNT of three back-to-back SETUP packets (RM0383 section 22.16.4, DOEPTSIZ0).
	static constexpr uint32 SetupXfrsiz = 24;
	static constexpr uint32 SetupStupcntThree = 3U << 29;
	// The packet status values of GRXSTSP (PKTSTS, RM0383 section 22.16.2).
	static constexpr uint32 PktstsOutData = 0x2;
	static constexpr uint32 PktstsSetupComplete = 0x4;
	static constexpr uint32 PktstsSetupData = 0x6;
};


// GUSBCFG timing for the 16-bit UTMI PHY. TRDT 5 is the reset value of GUSBCFG on the P4 (0x00001408, read on the chip), which is the
// value the core keeps for this PHY width. TOUTCAL 5 is the value IDF sets for the HS PHY in its host path (components/hal/usb_dwc_hal.c:118,
// "5 PHY clocks for our HS PHY"); the device path has no IDF value of its own.
struct USBDwc2ESPTiming {
	static constexpr uint32 TurnaroundUtmi16 = 0x5;
	static constexpr uint32 TimeoutCalUtmi = 0x5;
	static constexpr uint32 CoreResetTimeoutMs = 10;
	static constexpr uint32 DeviceModeWaitMs = 25;
	static constexpr uint32 FifoFlushTimeoutMs = 10;
	// The remote wake-up signalling: the tick ends it when more than this many milliseconds have passed (RM0383 section 22.5.3, 1 to 15 ms).
	static constexpr uint32 DriveResumeMs = 10;
};


// The data payload limits of the endpoint types that depend on the speed, in bytes (USB 2.0 sections 5.6.3 isochronous, 5.7.3 interrupt,
// 5.8.3 bulk). The control maximum is 64 at both speeds (section 5.5.3), so endpoint 0 keeps ControlMaxPacketSize.
struct USBDwc2ESPPacketSize {
	static constexpr uint16 BulkHighSpeed = 512;
	static constexpr uint16 InterruptFullSpeed = 64;
	static constexpr uint16 InterruptHighSpeed = 1024;
	static constexpr uint16 IsochronousFullSpeed = 1023;
	static constexpr uint16 IsochronousHighSpeed = 1024;
};


// The bounce store of buffer DMA, in packets of the core's DMA addresses. The setup area holds the 8-byte SETUP packets the core writes
// (three back-to-back SETUP packets fit, XFRSIZ 24, as ST's USB_EP0_OutStart counts them, stm32f4xx_ll_usb.c:1391-1412). Each endpoint
// has an IN slot and an OUT slot of 512 bytes, the high-speed bulk size; endpoint 0 has 64-byte slots, the control size (USB 2.0 5.5.3).
// Every slot starts on a cache line, so the cache is synced on whole slots.
struct USBDwc2ESPBounce {
	static constexpr uint32 SetupBytes = 64;
	static constexpr uint32 ControlBytes = 64;
	static constexpr uint32 EndpointBytes = USBDwc2ESPPacketSize::BulkHighSpeed;
	static constexpr uint32 Ep0InOffset = SetupBytes;
	static constexpr uint32 Ep0OutOffset = SetupBytes + ControlBytes;
	static constexpr uint32 FirstEndpointOffset = SetupBytes + 2 * ControlBytes;
	static constexpr uint32 EndpointPairBytes = 2 * EndpointBytes;

	// The bytes of the store for an endpoint count: the setup area, the EP0 slots, and one IN and one OUT slot for each endpoint above 0.
	static constexpr uint32 Bytes(uint32 endpointCount) {
		return FirstEndpointOffset + (endpointCount - 1) * EndpointPairBytes;
	}
};


// The store of a buffer DMA family: a cache-line aligned byte array, the core's DMA memory.
template<uint32 Bytes>
struct USBDwc2ESPBounceStore {
	alignas(64) uint8 bytes[Bytes];
};


// The store of a slave family: no bytes, so a slave build holds no DMA buffers.
struct USBDwc2ESPBounceNone {
};


template<typename Family>
class USBDwc2ESP : public USBDeviceAdapter {
public:
	USBDwc2ESP(uintptr_t registerBase) : base(registerBase) { }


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
		WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) & ~USBDwc2ESPBit::DctlSdis);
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
		WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) | USBDwc2ESPBit::DctlSdis);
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
		WriteReg(USBDwc2ESPRegister::Dcfg, (ReadReg(USBDwc2ESPRegister::Dcfg) & ~USBDwc2ESPBit::DcfgDadMask) | (static_cast<uint32>(address) << USBDwc2ESPBit::DcfgDadShift));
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

		// The size limits follow the enumerated speed (USB 2.0 sections 5.6.3, 5.7.3 and 5.8.3). An isochronous endpoint is not implemented on
		// this port, so a size in range is notSupported.
		const bool highSpeed = enumeratedSpeed == USBSpeed::High;
		if (config.type == USBEndpointType::Isochronous) {
			const uint16 isochronousMax = highSpeed ? USBDwc2ESPPacketSize::IsochronousHighSpeed : USBDwc2ESPPacketSize::IsochronousFullSpeed;
			if (config.maxPacketSize == 0 || config.maxPacketSize > isochronousMax) {
				return ResultStatus::invalidParameter;
			}

			return config.doubleBuffer ? ResultStatus::invalidParameter : ResultStatus::notSupported;
		}

		if (config.type == USBEndpointType::Bulk) {
			// Full speed allows 8, 16, 32 and 64 bytes. High speed allows 512 bytes only, so a 64-byte bulk endpoint is refused there.
			const bool sizeFits = highSpeed ? config.maxPacketSize == USBDwc2ESPPacketSize::BulkHighSpeed
				: (config.maxPacketSize == 8 || config.maxPacketSize == 16 || config.maxPacketSize == 32 || config.maxPacketSize == 64);
			if (!sizeFits) {
				return ResultStatus::invalidParameter;
			}

			if (config.doubleBuffer) {
				return ResultStatus::notSupported;
			}
		}
		else {
			const uint16 interruptMax = highSpeed ? USBDwc2ESPPacketSize::InterruptHighSpeed : USBDwc2ESPPacketSize::InterruptFullSpeed;
			if (config.maxPacketSize == 0 || config.maxPacketSize > interruptMax) {
				return ResultStatus::invalidParameter;
			}

			if (config.doubleBuffer) {
				return ResultStatus::invalidParameter;
			}
		}

		// With buffer DMA a packet of an endpoint other than 0 is moved through its 512-byte bounce slot when its span does not qualify, so a
		// larger packet has no slot (USBDwc2ESPBounce). Endpoint 0 is 64 bytes, and never larger than that.
		if constexpr (Family::BufferDma) {
			if (number != 0 && config.maxPacketSize > USBDwc2ESPBounce::EndpointBytes) {
				return ResultStatus::notSupported;
			}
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
			// The TX block holds the packet in words. A bulk block holds two packets, so the next one is written while the host takes the first: 256
			// words at high speed (2 x 128 for 512 bytes) and 32 at full speed (2 x 16 for 64 bytes). The P4 FIFO RAM is 896 words
			// (USBDwc2P4Limits.h), and the TX blocks sit above the receive FIFO and EP0.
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

		WriteReg(USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpCtl, ReadReg(USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpCtl) | USBDwc2ESPBit::EpStall);
		WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpCtl, ReadReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpCtl) | USBDwc2ESPBit::EpStall);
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
		WriteReg(control, (ReadReg(control) & ~USBDwc2ESPBit::EpStall) | USBDwc2ESPBit::EpSd0pid);
		return ResultStatus::ok;
	}


	// True from the call that halts the endpoint, until ClearStall(). Endpoint 0 reports the halt of its control registers.
	virtual bool IsStalled(uint8 address) const override {
		const uint8 number = static_cast<uint8>(address & 0x0FU);
		if (number == 0) {
			return (ReadReg(ControlOffset(false, 0)) & USBDwc2ESPBit::EpStall) != 0;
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
		WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) | USBDwc2ESPBit::DctlRwusig);
		System::CriticalSection(false);
		driving = true;
		resumeStartTick = System::GetTick32();
		return ResultStatus::ok;
	}


	// The port's 1 ms tick, called by the BSP from SysTick. It ends a driven resume once more than DriveResumeMs have passed: RWUSIG
	// clears, the bus is no longer suspended, and onResume is raised. Without a driven resume it does nothing.
	void TickHandler() {
		if (!driving || !Ticks::Exceeded(System::GetTick32(), resumeStartTick, USBDwc2ESPTiming::DriveResumeMs)) {
			return;
		}

		EndDrivenResume();
		suspended = false;
		CallResume();
	}


	// The frame number of the last start-of-frame packet, 11 bits.
	virtual uint16 GetFrameNumber() const override {
		return static_cast<uint16>((ReadReg(USBDwc2ESPRegister::Dsts) >> USBDwc2ESPBit::DstsFnsofShift) & USBDwc2ESPBit::DstsFnsofMask);
	}


	// Serves the flags the mask lets through. The start of frame comes first, so its event precedes the other events of the same
	// interrupt.
	virtual void IrqHandler() override {
		const uint32 flags = ReadReg(USBDwc2ESPRegister::Gintsts) & ReadReg(USBDwc2ESPRegister::Gintmsk);
		if (flags & USBDwc2ESPBit::GintstsSof) {
			WriteReg(USBDwc2ESPRegister::Gintsts, USBDwc2ESPBit::GintstsSof);
			if (parameters.startOfFrameEvents) {
				CallStartOfFrame(GetFrameNumber());
			}
		}

		if (flags & USBDwc2ESPBit::GintstsUsbrst) {
			WriteReg(USBDwc2ESPRegister::Gintsts, USBDwc2ESPBit::GintstsUsbrst);
			BusReset();
		}

		if (flags & USBDwc2ESPBit::GintstsEnumdne) {
			WriteReg(USBDwc2ESPRegister::Gintsts, USBDwc2ESPBit::GintstsEnumdne);
			EnumerationDone();
		}

		if (flags & USBDwc2ESPBit::GintstsUsbsusp) {
			WriteReg(USBDwc2ESPRegister::Gintsts, USBDwc2ESPBit::GintstsUsbsusp);
			suspended = true;
			CallSuspend();
		}

		if (flags & USBDwc2ESPBit::GintstsWkupint) {
			WriteReg(USBDwc2ESPRegister::Gintsts, USBDwc2ESPBit::GintstsWkupint);
			if (driving) {
				EndDrivenResume();
			}

			if (suspended) {
				suspended = false;
				CallResume();
			}
		}

		// GONAKEFF is held until CGONAK clears it, so it is masked once handled and unmasked by the next SGONAK (RM0383, GINTSTS).
		if (flags & USBDwc2ESPBit::GintstsGonakeff) {
			WriteReg(USBDwc2ESPRegister::Gintmsk, ReadReg(USBDwc2ESPRegister::Gintmsk) & ~USBDwc2ESPBit::GintstsGonakeff);
			DisableClosingOutputs();
		}

		if (flags & USBDwc2ESPBit::GintstsRxflvl) {
			ServeReceiveFifo();
		}

		if (flags & USBDwc2ESPBit::GintstsOepint) {
			ServeOutputEndpoints();
		}

		if (flags & USBDwc2ESPBit::GintstsIepint) {
			ServeInputEndpoints();
		}
	}


	// Soft-disconnects from the host first, so the host sees the device detach. Then the adapter releases what it owns beyond the core
	// (ReleasePeripheral(): the interrupt and the PHY), then the family resets the instance. The transfers in flight are abandoned by
	// the disconnect. The clock, the pins and the NVIC line are left to the BSP's afterPeripheryDeinitialization. A failed step returns
	// its status and leaves the state and the after-hook alone.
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

		status = ReleasePeripheral();
		if(status != ResultStatus::ok) {
			return status;
		}

		Family::ResetPeripheral();
		ResetCachedState();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// Power-up, as the fsdev port does it: the core is reset, the device mode is forced and waited for, the FIFO layout and the
	// flushes are set, the B-session override and the PHY clock are set, the device is held disconnected, and the interrupts are
	// enabled last. The P4 adapter enables its own interrupt line after this returns ok.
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

		// The core's AHB master writes the setup area and reads the IN slots, so the store must be DMA-capable RAM (IDF
		// esp_ptr_dma_capable(), checked on the first and the last byte by the family).
		if constexpr (Family::BufferDma) {
			if (!Family::IsDmaReachable(dma.bytes, sizeof(dma.bytes))) {
				return ResultStatus::notReady;
			}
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
		WriteReg(USBDwc2ESPRegister::Grxfsiz, Family::RxFifoWords);
		WriteReg(USBDwc2ESPRegister::Dieptxf0, (static_cast<uint32>(inputs[0].fifoWords) << USBDwc2ESPBit::DieptxfDepthShift) | inputs[0].fifoStart);
		status = FlushRxFifo();
		if (status == ResultStatus::ok) {
			status = FlushTxFifo(USBDwc2ESPBit::FifoSelectAll);
		}

		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			WriteReg(USBDwc2ESPRegister::OutBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpCtl, USBDwc2ESPBit::EpSnak);
		}

		// The B-session override is set before the soft connect, and the PHY clock is restarted before the device setup (ST HAL order,
		// stm32f4xx_ll_usb.c:318-351). There is no GCCFG on the P4: its offset is reserved, and the port never writes it.
		WriteReg(USBDwc2ESPRegister::Gotgctl, ReadReg(USBDwc2ESPRegister::Gotgctl) | USBDwc2ESPBit::GotgctlBvalOvEn | USBDwc2ESPBit::GotgctlBvalOvVal);
		WriteReg(USBDwc2ESPRegister::Pcgcctl, 0);
		// The speed the core asks for at the enumeration: high speed when the parameters set it, full speed on the HS PHY otherwise.
		WriteReg(USBDwc2ESPRegister::Dcfg, parameters.highSpeed ? USBDwc2ESPBit::DcfgDspdHighSpeed : USBDwc2ESPBit::DcfgDspdFullSpeedOnHsPhy);
		WriteReg(USBDwc2ESPRegister::Dctl, USBDwc2ESPBit::DctlSdis);
		WriteReg(USBDwc2ESPRegister::Diepmsk, USBDwc2ESPBit::IntXfrc | USBDwc2ESPBit::IntEpdisd);
		uint32 doepmsk = USBDwc2ESPBit::IntXfrc | USBDwc2ESPBit::IntEpdisd | USBDwc2ESPBit::IntB2bstup;
		// With DMA the SETUP packet is announced by its interrupt (STUP), so the setup-phase mask is set, as ST sets STUPM on endpoint 0 OUT when it
		// starts the device (stm32f4xx_hal_pcd.c:1382). Without DMA the FIFO entry announces it, and the mask is left as it was.
		if constexpr (Family::BufferDma) {
			doepmsk |= USBDwc2ESPBit::IntStup;
		}

		WriteReg(USBDwc2ESPRegister::Doepmsk, doepmsk);
		WriteReg(USBDwc2ESPRegister::Daintmsk, (1U << 0) | (1U << USBDwc2ESPBit::DaintOutShift));
		WriteReg(USBDwc2ESPRegister::Gintsts, 0xFFFFFFFFU);
		uint32 mask = USBDwc2ESPBit::GintstsUsbrst | USBDwc2ESPBit::GintstsEnumdne | USBDwc2ESPBit::GintstsUsbsusp | USBDwc2ESPBit::GintstsWkupint | USBDwc2ESPBit::GintstsIepint | USBDwc2ESPBit::GintstsOepint;
		if (parameters.startOfFrameEvents) {
			mask |= USBDwc2ESPBit::GintstsSof;
		}

		// The receive FIFO is read by the CPU only in slave mode, so its interrupt is masked with DMA (stm32f4xx_ll_usb.c:441).
		uint32 ahbcfg = USBDwc2ESPBit::GahbcfgGint;
		if constexpr (Family::BufferDma) {
			ahbcfg |= USBDwc2ESPBit::GahbcfgDmaen | USBDwc2ESPBit::GahbcfgHbstlenSingle;
		}
		else {
			mask |= USBDwc2ESPBit::GintstsRxflvl;
		}

		WriteReg(USBDwc2ESPRegister::Gintmsk, mask);
		WriteReg(USBDwc2ESPRegister::Gahbcfg, ahbcfg);
		initialized = true;
		return AfterInitialization();
	}


	// The release of what the port owns beyond the core, called by Deinitialization() after the soft disconnect and before the state
	// changes, so a failed release leaves the port initialized. The P4 adapter frees its interrupt and deletes its PHY here. The core
	// itself owns nothing outside its registers, so the default does nothing.
	virtual ResultStatus ReleasePeripheral() {
		return ResultStatus::ok;
	}


	// The bus reset: the address is cleared, the TX FIFOs are flushed and every endpoint except 0 is closed. Endpoint 0 is opened
	// again with its 64-byte buffers. The speed is not known until the enumeration is done, so the event waits for EnumerationDone(),
	// and until then the endpoints are limited to full speed.
	void BusReset() {
		WriteReg(USBDwc2ESPRegister::Dcfg, ReadReg(USBDwc2ESPRegister::Dcfg) & ~USBDwc2ESPBit::DcfgDadMask);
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
			WriteReg(USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpCtl, USBDwc2ESPBit::EpUsbaep);
		}

		if (!IsArmed(false, 0)) {
			WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpCtl, USBDwc2ESPBit::EpUsbaep);
		}
		inputs[0].open = true;
		outputs[0].open = true;
		inputs[0].maxPacketSize = ControlMaxPacketSize;
		outputs[0].maxPacketSize = ControlMaxPacketSize;
		ArmSetupReception();
		enumeratedSpeed = USBSpeed::Full;
	}


	// The enumeration is done (ENUMDNE). The speed field of DSTS gives the speed the core runs at, and the port reports that speed with the
	// bus reset event. 1 is full speed on the HS PHY, which a port with highSpeed set can still enumerate at on a full-speed host or hub. 0 is
	// high speed, which only a port with highSpeed set can see. Another value, or 0 without highSpeed, is an error of the port (as on the
	// F4 core), and no event is raised for it.
	void EnumerationDone() {
		const uint32 speed = (ReadReg(USBDwc2ESPRegister::Dsts) >> USBDwc2ESPBit::DstsEnumspdShift) & USBDwc2ESPBit::DstsEnumspdMask;
		// High speed is reported only when the parameters ask for it: without highSpeed the DSPD field is 1, so an ENUMSPD 0 is an error.
		if (speed == USBDwc2ESPBit::DstsEnumspdHighSpeed && parameters.highSpeed) {
			enumeratedSpeed = USBSpeed::High;
		}
		else if (speed == USBDwc2ESPBit::DstsEnumspdFullSpeed) {
			enumeratedSpeed = USBSpeed::Full;
		}
		else {
			CallError(Error::Unknown);
			return;
		}

		CallBusReset(enumeratedSpeed);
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
		// Buffer DMA: the armed transfer moves the caller's span itself (zero-copy), so no bounce packet holds its data.
		bool dmaSpan = false;
		// Buffer DMA, endpoint 0 OUT: the status packet of a control read lands on the SETUP arm that is already enabled, so its transfer
		// size is not written, and it completes with no data (ST's USB_EPStartXfer with a null buffer, stm32f4xx_ll_usb.c:903-909).
		bool setupStatus = false;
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
	// The speed of the current connection, from the last enumeration. Full until the first one, and again after each bus reset.
	USBSpeed enumeratedSpeed = USBSpeed::Full;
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
	// The DMA bounce store (USBDwc2ESPBounce). A slave family has the empty store, so its build holds no DMA buffers.
	using DmaBounce = std::conditional_t<Family::BufferDma, USBDwc2ESPBounceStore<USBDwc2ESPBounce::Bytes(Family::EndpointCount)>, USBDwc2ESPBounceNone>;
	[[no_unique_address]] DmaBounce dma;


	// Sets the cached state back to that of a fresh adapter: the core is gone, so no address, endpoint or setup stage survives it.
	// The parameters stay.
	void ResetCachedState() {
		initialized = false;
		connected = false;
		pendingAddress = 0;
		committedAddress = 0;
		addressPending = false;
		enumeratedSpeed = USBSpeed::Full;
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
		WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) & ~USBDwc2ESPBit::DctlRwusig);
		driving = false;
	}


	// Clears the halt of endpoint 0 in both directions and the toggle of its IN side.
	void ClearControlHalt() {
		const uint32 inControl = ControlOffset(true, 0);
		const uint32 outControl = ControlOffset(false, 0);
		WriteReg(inControl, (ReadReg(inControl) & ~USBDwc2ESPBit::EpStall) | USBDwc2ESPBit::EpSd0pid);
		WriteReg(outControl, ReadReg(outControl) & ~USBDwc2ESPBit::EpStall);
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

			ParkDmaAddress(input, number);
			const uint32 control = ControlOffset(input, number);
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpStall);
			return ResultStatus::ok;
		}

		state.closing = true;
		state.stallPending = true;
		const uint32 control = ControlOffset(input, number);
		if (input) {
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpdis | USBDwc2ESPBit::EpSnak);
		}
		else {
			SetGlobalOutNak();
		}

		return ResultStatus::ok;
	}


	// DIEPTXF of IN endpoint number (1 to 3). Endpoint 0 has DIEPTXF0 at its own offset, written at initialization.
	static uint32 DieptxfOffset(uint8 number) {
		return USBDwc2ESPRegister::DieptxfFirst + 4 * (number - 1);
	}


	// Gives the TX block of an IN endpoint back to the FIFO RAM. The register is cleared too, so no stale block stays in the core.
	void ReleaseTxBlock(uint8 number) {
		inputs[number].fifoWords = 0;
		WriteReg(DieptxfOffset(number), 0);
	}


	uint32 ControlOffset(bool input, uint8 number) const {
		return (input ? USBDwc2ESPRegister::InBase : USBDwc2ESPRegister::OutBase) + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpCtl;
	}


	bool IsArmed(bool input, uint8 number) const {
		return (ReadReg(ControlOffset(input, number)) & USBDwc2ESPBit::EpEpena) != 0;
	}


	// Lets the endpoint's interrupts through the endpoint mask: bit n for IN n, bit 16 + n for OUT n.
	void EnableEndpointInterrupt(bool input, uint8 number) {
		const uint32 bit = input ? (1U << number) : (1U << (USBDwc2ESPBit::DaintOutShift + number));
		WriteReg(USBDwc2ESPRegister::Daintmsk, ReadReg(USBDwc2ESPRegister::Daintmsk) | bit);
	}


	void DisableEndpointInterrupt(bool input, uint8 number) {
		const uint32 bit = input ? (1U << number) : (1U << (USBDwc2ESPBit::DaintOutShift + number));
		WriteReg(USBDwc2ESPRegister::Daintmsk, ReadReg(USBDwc2ESPRegister::Daintmsk) & ~bit);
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
				WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpdis | USBDwc2ESPBit::EpSnak);
				state.closing = true;
				return;
			}

			FlushTxFifo(number);
			ReleaseTxBlock(number);
			ParkDmaAddress(true, number);
			WriteReg(control, 0);
			DisableEndpointInterrupt(true, number);
			return;
		}

		if (armed) {
			state.closing = true;
			SetGlobalOutNak();
			return;
		}

		ParkDmaAddress(false, number);
		WriteReg(control, USBDwc2ESPBit::EpSnak);
		DisableEndpointInterrupt(false, number);
	}


	// Sets the global OUT NAK (SGONAK). GONAKEFF is unmasked first, so the interrupt reports when the NAK is effective.
	// A request that is pending or effective is not written again (RM0383, DCTL.SGONAK, checked against GONAKEFF).
	void SetGlobalOutNak() {
		if (globalOutNakRequested) {
			return;
		}

		WriteReg(USBDwc2ESPRegister::Gintmsk, ReadReg(USBDwc2ESPRegister::Gintmsk) | USBDwc2ESPBit::GintstsGonakeff);
		WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) | USBDwc2ESPBit::DctlSgonak);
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
			if ((ReadReg(control) & USBDwc2ESPBit::EpEpena) == 0) {
				FinishOutDisable(number);
				continue;
			}

			if ((ReadReg(control) & USBDwc2ESPBit::EpEpdis) == 0) {
				WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpdis);
			}
		}
	}


	// The disable of a closing OUT endpoint is complete: the endpoint is closed, or halted when a stall is pending. The global NAK is
	// cleared with the last closing endpoint.
	void FinishOutDisable(uint8 number) {
		outputs[number].closing = false;
		ParkDmaAddress(false, number);
		const uint32 control = ControlOffset(false, number);
		if (outputs[number].stallPending) {
			outputs[number].stallPending = false;
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpStall);
		}
		else {
			WriteReg(control, USBDwc2ESPBit::EpSnak);
			if (!outputs[number].open) {
				DisableEndpointInterrupt(false, number);
			}
			else if (number == 0) {
				ArmSetupReception();
			}
		}

		if (!AnyOutputClosing()) {
			WriteReg(USBDwc2ESPRegister::Dctl, ReadReg(USBDwc2ESPRegister::Dctl) | USBDwc2ESPBit::DctlCgonak);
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
			const uint32 interruptOffset = USBDwc2ESPRegister::OutBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpInt;
			const uint32 flags = ReadReg(interruptOffset);
			// The status phase marker is cleared when it is seen (ST's PCD_EP_OutXfrComplete_int, stm32f4xx_hal_pcd.c:2261-2263); the status
			// transfer itself completes through XFRC below.
			if constexpr (Family::BufferDma) {
				if ((flags & USBDwc2ESPBit::IntOtepspr) != 0) {
					WriteReg(interruptOffset, USBDwc2ESPBit::IntOtepspr);
				}
			}

			// With buffer DMA the SETUP packet is announced by the STUP interrupt, since the receive FIFO is not read (ST's
			// PCD_EP_OutSetupPacket_int, stm32f4xx_hal_pcd.c:2354-2375, serves the setup stage from the interrupt).
			if constexpr (Family::BufferDma) {
				if (number == 0 && (flags & USBDwc2ESPBit::IntStup) != 0) {
					HandleSetup();
					continue;
				}
			}

			if ((flags & USBDwc2ESPBit::IntXfrc) != 0) {
				WriteReg(interruptOffset, USBDwc2ESPBit::IntXfrc);
				OutSegmentDone(number);
			}

			if ((flags & USBDwc2ESPBit::IntEpdisd) == 0) {
				continue;
			}

			WriteReg(interruptOffset, USBDwc2ESPBit::IntEpdisd);
			if (outputs[number].closing) {
				FinishOutDisable(number);
			}
		}
	}


	void ServeInputEndpoints() {
		for (uint8 number = 0; number < Family::EndpointCount; number++) {
			const uint32 interruptOffset = USBDwc2ESPRegister::InBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpInt;
			const uint32 flags = ReadReg(interruptOffset);
			if ((flags & USBDwc2ESPBit::IntXfrc) != 0) {
				WriteReg(interruptOffset, USBDwc2ESPBit::IntXfrc);
				InSegmentDone(number);
			}

			if ((flags & USBDwc2ESPBit::IntTxfe) != 0) {
				WriteReg(interruptOffset, USBDwc2ESPBit::IntTxfe);
				if (inputs[number].transferActive && number != 0) {
					FeedIn(number);
					SetEmptyInterrupt(number, inputs[number].fed < inputs[number].inData.size());
				}
			}

			if ((flags & USBDwc2ESPBit::IntEpdisd) == 0) {
				continue;
			}

			WriteReg(interruptOffset, USBDwc2ESPBit::IntEpdisd);
			if (inputs[number].closing) {
				inputs[number].closing = false;
				FlushTxFifo(number);
				ParkDmaAddress(true, number);
				if (inputs[number].stallPending) {
					inputs[number].stallPending = false;
					const uint32 control = ControlOffset(true, number);
					WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpStall);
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
		uint32 control = (config.maxPacketSize & USBDwc2ESPBit::EpMpsizMask) | USBDwc2ESPBit::EpUsbaep;
		control |= (config.type == USBEndpointType::Bulk ? USBDwc2ESPBit::EpTypeBulk : USBDwc2ESPBit::EpTypeInterrupt) << USBDwc2ESPBit::EpTypeShift;
		if (input) {
			state.fifoStart = blockStart;
			state.fifoWords = blockWords;
			WriteReg(DieptxfOffset(number), (static_cast<uint32>(blockWords) << USBDwc2ESPBit::DieptxfDepthShift) | blockStart);
			control |= static_cast<uint32>(number) << USBDwc2ESPBit::EpTxfnumShift;
		}
		else {
			control |= USBDwc2ESPBit::EpSnak;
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
		// With DMA, endpoint 0 OUT is armed with EPENA for the SETUP packets while no transfer is in flight (ST's USB_EP0_OutStart). That arm is
		// not a transfer, and the core cannot disable control OUT endpoint 0, so it is left armed.
		if constexpr (Family::BufferDma) {
			if (!input && number == 0 && !state.transferActive) {
				return;
			}
		}

		state.transferActive = false;
		state.zlpArmed = false;
		state.startPending = false;
		if (!IsArmed(input, number)) {
			if (input) {
				SetEmptyInterrupt(number, false);
				FlushTxFifo(number);
			}

			ParkDmaAddress(input, number);
			return;
		}

		if (state.closing) {
			return;
		}

		state.closing = true;
		if (input) {
			const uint32 control = ControlOffset(true, number);
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpdis | USBDwc2ESPBit::EpSnak);
		}
		else {
			SetGlobalOutNak();
		}
	}


	// Starts a transfer that was deferred to a disable, as StartInTransfer() or StartOutTransfer() starts one.
	void BeginIn(uint8 number) {
		if constexpr (Family::BufferDma) {
			const EndpointState& state = inputs[number];
			if (number != 0 && SpanQualifiesIn(state.inData, state.maxPacketSize)) {
				StartBulkInDma(number);
			}
			else {
				ArmNextInBounce(number);
			}

			return;
		}

		if (number == 0 || inputs[number].inData.empty()) {
			ArmNextIn(number);
		}
		else {
			StartBulkIn(number);
		}
	}


	void BeginOut(uint8 number) {
		if constexpr (Family::BufferDma) {
			EndpointState& state = outputs[number];
			state.setupStatus = false;
			// The status packet of a control read (an empty OUT on endpoint 0) lands on the SETUP arm when that arm is still enabled, as it does in
			// ST after an IN data stage. The arm is not rewritten (TSIZ and DOEPDMA stay), and NAK is cleared so the packet is accepted (CNAK, as
			// ST's USB_EPStartXfer sets with EPENA, stm32f4xx_ll_usb.c:923).
			if (number == 0 && state.outBuffer.empty() && IsArmed(false, 0)) {
				state.setupStatus = true;
				state.dmaSpan = false;
				const uint32 control = ControlOffset(false, 0);
				WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpCnak);
				return;
			}

			if (number != 0 && SpanQualifiesOut(state.outBuffer, state.maxPacketSize)) {
				ArmOutSpanDma(number);
			}
			else {
				ArmOutBounce(number);
			}

			return;
		}

		ArmOut(number, number == 0 ? 1 : OutPacketCount(outputs[number]));
	}


	// The control pipe's transfers are dropped at a SETUP, a stall and a bus reset (see AbandonTransfer()).
	void AbandonControlPipe() {
		AbandonTransfer(true, 0);
		AbandonTransfer(false, 0);
	}


	// Arms the next packet of an IN transfer: the data that is not fed yet, or the zero-length packet once the data is all sent.
	void ArmNextIn(uint8 number) {
		if constexpr (Family::BufferDma) {
			ArmNextInBounce(number);
			return;
		}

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
		const uint32 freeOffset = USBDwc2ESPRegister::InBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpTxfsts;
		while (state.fed < size) {
			const uint32 remaining = size - state.fed;
			const uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
			const uint32 words = (length + 3) / 4;
			if ((ReadReg(freeOffset) & USBDwc2ESPBit::DtxfstsFreeMask) < words) {
				return;
			}

			WriteTxFifo(number, state.inData.subspan(state.fed, length));
			state.fed += length;
		}
	}


	// Enables or disables the empty-FIFO interrupt of an IN endpoint (DIEPEMPMSK).
	void SetEmptyInterrupt(uint8 number, bool enabled) {
		const uint32 bit = 1U << number;
		const uint32 value = ReadReg(USBDwc2ESPRegister::Diepempmsk);
		WriteReg(USBDwc2ESPRegister::Diepempmsk, enabled ? (value | bit) : (value & ~bit));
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
		WriteReg(USBDwc2ESPRegister::InBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpTsiz, length | (packets << USBDwc2ESPBit::TsizPktcntShift));
		const uint32 control = ControlOffset(true, number);
		WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpena | USBDwc2ESPBit::EpCnak);
	}


	// Arms packets packets of an OUT endpoint. The transfer size is the packet count times the maximum packet size, so each packet of
	// the buffer has its own room in the core.
	void ArmOut(uint8 number, uint32 packets) {
		const uint32 size = packets * outputs[number].maxPacketSize;
		WriteReg(USBDwc2ESPRegister::OutBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpTsiz, size | (packets << USBDwc2ESPBit::TsizPktcntShift));
		const uint32 control = ControlOffset(false, number);
		WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpEpena | USBDwc2ESPBit::EpCnak);
	}


	// Writes the SETUP count of endpoint 0 OUT: 24 bytes in one packet, with STUPCNT 3 for three back-to-back SETUP packets. This is the
	// HAL's slave-mode shape (USB_EP0_OutStart). The count is written only while the endpoint is disabled, and EPENA is not set here: the
	// core receives a SETUP irrespective of EPENA (RM0383, "Control OUT").
	void ArmSetupReception() {
		const uint32 control = ControlOffset(false, 0);
		if ((ReadReg(control) & USBDwc2ESPBit::EpEpena) != 0) {
			return;
		}

		WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpTsiz, USBDwc2ESPBit::SetupXfrsiz | USBDwc2ESPBit::TsizPktcntOne | USBDwc2ESPBit::SetupStupcntThree);
		if constexpr (Family::BufferDma) {
			// With DMA the core writes the SETUP packets to the setup area, and EPENA is set with the address (ST's USB_EP0_OutStart with
			// dma == 1: DOEPDMA is the setup buffer, then DOEPCTL EPENA and USBAEP, stm32f4xx_ll_usb.c:1391-1412).
			WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpDma, Family::ToDmaAddress(dma.bytes));
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpUsbaep | USBDwc2ESPBit::EpEpena);
			return;
		}

		WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpUsbaep);
	}


	// ---- Buffer DMA (Family::BufferDma). Every function below is empty in a slave build, where no caller reaches it. ----

	// The DMA address register of an endpoint: DIEPDMA or DOEPDMA (the block's offset 0x14).
	static uint32 DmaRegisterOffset(bool input, uint8 number) {
		return (input ? USBDwc2ESPRegister::InBase : USBDwc2ESPRegister::OutBase) + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpDma;
	}


	// The bounce slot of an endpoint's direction: the control slots of endpoint 0, and a 512-byte slot otherwise.
	uint8* BounceOf(bool input, uint8 number) {
		if (number == 0) {
			return dma.bytes + (input ? USBDwc2ESPBounce::Ep0InOffset : USBDwc2ESPBounce::Ep0OutOffset);
		}

		return dma.bytes + USBDwc2ESPBounce::FirstEndpointOffset + (number - 1) * USBDwc2ESPBounce::EndpointPairBytes + (input ? 0 : USBDwc2ESPBounce::EndpointBytes);
	}


	// The bytes of an endpoint's slot: 64 for endpoint 0, 512 otherwise. Both are whole cache lines, so the sync covers the slot.
	static uint32 SlotBytes(uint8 number) {
		return number == 0 ? USBDwc2ESPBounce::ControlBytes : USBDwc2ESPBounce::EndpointBytes;
	}


	// Points the endpoint's DMA address at its bounce slot and drops the span, once the endpoint is disabled. A disabled endpoint holds no
	// caller memory after this, so the caller may reuse its span after the completion, the close or the stall.
	void ParkDmaAddress(bool input, uint8 number) {
		if constexpr (Family::BufferDma) {
			StateOf(input, number).dmaSpan = false;
			// The EP0 OUT address parks at the setup area, not at its bounce slot. The SETUP arm stays enabled after a status packet, and the
			// core writes the next SETUP at this address, so a parked slot would take that SETUP. ST never moves EP0 OUT off hpcd->Setup
			// (stm32f4xx_hal_pcd.c:2285, USB_EP0_OutStart with the setup buffer).
			uint8* target = (!input && number == 0) ? dma.bytes : BounceOf(input, number);
			WriteReg(DmaRegisterOffset(input, number), Family::ToDmaAddress(target));
		}
	}


	// The DMA transfer size limits: the transfer size of a DMA arm has 19 bits (XFRSIZ), and its packet count 10 (PKTCNT). A span that needs
	// more packets than that is moved through the bounce.
	static bool DmaTransferFits(std::size_t size, uint16 maxPacketSize) {
		const std::size_t packets = (size + maxPacketSize - 1) / maxPacketSize;
		return size <= USBDwc2ESPBit::TsizXfrsizMask && packets <= USBDwc2ESPBit::DmaPktcntMask;
	}


	// An IN span qualifies for zero-copy when the core can read it from memory: four-byte aligned (the DMA address of the P4 core is a word
	// address), reachable by the DMA, and within the transfer size limits.
	bool SpanQualifiesIn(std::span<const uint8> data, uint16 maxPacketSize) const {
		if constexpr (Family::BufferDma) {
			const uintptr_t address = reinterpret_cast<uintptr_t>(data.data());
			return !data.empty() && (address % 4) == 0 && DmaTransferFits(data.size(), maxPacketSize) && Family::IsDmaReachable(data.data(), data.size());
		}
		else {
			return false;
		}
	}


	// An OUT span qualifies when its start and its size are cache-line multiples (the invalidation after the receive covers the span whole,
	// and no other data shares its lines), its size is whole packets, and it is reachable by the DMA within the transfer size limits.
	bool SpanQualifiesOut(std::span<uint8> buffer, uint16 maxPacketSize) const {
		if constexpr (Family::BufferDma) {
			const uintptr_t address = reinterpret_cast<uintptr_t>(buffer.data());
			const std::size_t size = buffer.size();
			return size > 0 && (address % Family::CacheLineBytes) == 0 && (size % Family::CacheLineBytes) == 0 && (size % maxPacketSize) == 0 && DmaTransferFits(size, maxPacketSize) && Family::IsDmaReachable(buffer.data(), size);
		}
		else {
			return false;
		}
	}


	// Arms an IN span: the span is written back from the cache, the core is given its address, and the whole transfer is armed at once, as
	// StartBulkIn() arms it. The core reads the span itself, so no TX FIFO is fed and no empty interrupt is enabled (stm32f4xx_ll_usb.c:814-835).
	void StartBulkInDma(uint8 number) {
		EndpointState& state = inputs[number];
		Family::CacheWriteBack(state.inData.data(), state.inData.size());
		WriteReg(DmaRegisterOffset(true, number), Family::ToDmaAddress(state.inData.data()));
		state.dmaSpan = true;
		state.fed = static_cast<uint32>(state.inData.size());
		ArmIn(number, state.fed, InPacketCount(state));
	}


	// Arms the next IN packet through the endpoint's bounce slot: the packet's bytes are copied in, written back from the cache, the core is
	// given the slot, and the packet is armed. A zero-length packet is armed with the slot as its address, as the core needs an address then.
	void ArmNextInBounce(uint8 number) {
		EndpointState& state = inputs[number];
		const uint32 size = static_cast<uint32>(state.inData.size());
		uint8* slot = BounceOf(true, number);
		state.dmaSpan = false;
		if (state.fed < size) {
			const uint32 remaining = size - state.fed;
			const uint32 length = remaining < state.maxPacketSize ? remaining : state.maxPacketSize;
			for (uint32 i = 0; i < length; i++) {
				slot[i] = state.inData[state.fed + i];
			}

			Family::CacheWriteBack(slot, length);
			WriteReg(DmaRegisterOffset(true, number), Family::ToDmaAddress(slot));
			ArmIn(number, length, 1);
			state.fed += length;
			return;
		}

		state.zlpArmed = true;
		WriteReg(DmaRegisterOffset(true, number), Family::ToDmaAddress(slot));
		ArmIn(number, 0, 1);
	}


	// Arms one OUT packet through the endpoint's bounce slot. The slot is written back first, so no dirty line of it can be evicted over the
	// DMA data (the family's rule for OUT buffers).
	void ArmOutBounce(uint8 number) {
		uint8* slot = BounceOf(false, number);
		Family::CacheWriteBack(slot, SlotBytes(number));
		WriteReg(DmaRegisterOffset(false, number), Family::ToDmaAddress(slot));
		outputs[number].dmaSpan = false;
		ArmOut(number, 1);
	}


	// Arms an OUT span: its lines are written back, the core is given the span, and every packet of it is armed at once.
	void ArmOutSpanDma(uint8 number) {
		EndpointState& state = outputs[number];
		Family::CacheWriteBack(state.outBuffer.data(), state.outBuffer.size());
		WriteReg(DmaRegisterOffset(false, number), Family::ToDmaAddress(state.outBuffer.data()));
		state.dmaSpan = true;
		ArmOut(number, static_cast<uint32>(state.outBuffer.size()) / state.maxPacketSize);
	}


	// The packet the core wrote to the bounce slot goes into the buffer. The slot is invalidated first, so the CPU reads what the DMA wrote. The
	// count is the armed size less the XFRSIZ the core left (the count the span path reads). A packet that does not fit is dropped with DataOverrun.
	void StoreBouncePacket(uint8 number) {
		EndpointState& state = outputs[number];
		const uint32 remaining = ReadReg(USBDwc2ESPRegister::OutBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpTsiz) & USBDwc2ESPBit::TsizXfrsizMask;
		const uint32 count = state.maxPacketSize - remaining;
		uint8* slot = BounceOf(false, number);
		Family::CacheInvalidate(slot, SlotBytes(number));
		state.lastLength = count;
		const uint32 room = static_cast<uint32>(state.outBuffer.size()) - state.stored;
		if (count > room) {
			state.overflowed = true;
			CallError(Error::DataOverrun);
			return;
		}

		for (uint32 i = 0; i < count; i++) {
			state.outBuffer[state.stored + i] = slot[i];
		}

		state.stored += count;
	}


	// Copies the SETUP packet the core wrote to the setup area into setupBytes. The area is invalidated first. A SETUP packet is written at the
	// start of the area, and the last of back-to-back packets is the one read (ST passes one setup buffer, psetup, to USB_EP0_OutStart,
	// stm32f4xx_ll_usb.c:1378-1412).
	// The core advances DOEPDMA0 by 8 past each SETUP it writes, so the packet last written is at DOEPDMA0 - 8 (the board showed the second
	// SETUP at the parked address plus 8, with DOEPDMA0 advanced by the write). The slot is taken only when it lies in the three setup slots
	// of the area, and the area is invalidated before the read. A register outside them is refused, and nothing is read.
	bool ReadSetupBounce() {
		constexpr uint32 slotBytes = 8;
		constexpr uint32 setupSlots = 3;
		const uint32 setupArea = Family::ToDmaAddress(dma.bytes);
		const uint32 next = ReadReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpDma);
		if (next < setupArea + slotBytes || next - setupArea > setupSlots * slotBytes) {
			return false;
		}

		const uint32 slot = next - slotBytes - setupArea;
		Family::CacheInvalidate(dma.bytes, USBDwc2ESPBounce::SetupBytes);
		for (uint32 i = 0; i < sizeof(setupBytes.bytes); i++) {
			setupBytes.bytes[i] = dma.bytes[slot + i];
		}

		return true;
	}


	// Writes the bytes into the TX FIFO of an IN endpoint, one word at a time.
	void WriteTxFifo(uint8 number, std::span<const uint8> bytes) {
		const uintptr_t fifo = base + USBDwc2ESPRegister::FifoBase + number * USBDwc2ESPRegister::FifoStride;
		for (std::size_t offset = 0; offset < bytes.size(); offset += 4) {
			uint32 word = 0;
			for (std::size_t i = 0; i < 4 && offset + i < bytes.size(); i++) {
				word |= static_cast<uint32>(bytes[offset + i]) << (8 * i);
			}

			Family::WriteFifo(fifo, word);
		}
	}


	// Reads the bytes of the current receive FIFO entry.
	void ReadRxBytes(std::span<uint8> bytes) {
		for (std::size_t offset = 0; offset < bytes.size(); offset += 4) {
			const uint32 word = Family::ReadFifo(base + USBDwc2ESPRegister::FifoBase);
			for (std::size_t i = 0; i < 4 && offset + i < bytes.size(); i++) {
				bytes[offset + i] = static_cast<uint8>(word >> (8 * i));
			}
		}
	}


	// Pops the words of the current receive FIFO entry without keeping them, so the entry is taken off the FIFO whole.
	void DiscardRxBytes(uint32 count) {
		for (uint32 offset = 0; offset < count; offset += 4) {
			Family::ReadFifo(base + USBDwc2ESPRegister::FifoBase);
		}
	}


	// Drains the receive FIFO. An OUT packet goes to its transfer, a SETUP packet to the setup buffer, and a SETUP completion starts the
	// control request. The entries of the global OUT NAK and of an OUT completion carry nothing the port needs.
	void ServeReceiveFifo() {
		while ((ReadReg(USBDwc2ESPRegister::Gintsts) & USBDwc2ESPBit::GintstsRxflvl) != 0) {
			const uint32 status = ReadReg(USBDwc2ESPRegister::Grxstsp);
			const uint8 number = static_cast<uint8>(status & USBDwc2ESPBit::GrxstspEpnumMask);
			const uint32 count = (status >> USBDwc2ESPBit::GrxstspBcntShift) & USBDwc2ESPBit::GrxstspBcntMask;
			const uint32 pktsts = (status >> USBDwc2ESPBit::GrxstspPktstsShift) & USBDwc2ESPBit::GrxstspPktstsMask;
			if (pktsts == USBDwc2ESPBit::PktstsOutData) {
				OutPacket(number, count);
			}
			else if (pktsts == USBDwc2ESPBit::PktstsSetupData) {
				ReadRxBytes(std::span<uint8>(setupBytes.bytes));
			}
			else if (pktsts == USBDwc2ESPBit::PktstsSetupComplete) {
				HandleSetup();
			}
		}
	}


	// An OUT packet of a transfer: stored when it fits the room left, otherwise dropped with DataOverrun. A packet on an endpoint with no
	// transfer in flight is dropped without an event. The bytes go from the FIFO straight into the buffer, so the port keeps no copy whose
	// size would bound the packet: a bulk packet at high speed is 512 bytes (USB 2.0 section 5.8.3).
	void OutPacket(uint8 number, uint32 count) {
		EndpointState& state = outputs[number];
		if (!state.transferActive) {
			DiscardRxBytes(count);
			return;
		}

		state.lastLength = count;
		const uint32 room = static_cast<uint32>(state.outBuffer.size()) - state.stored;
		if (count > room) {
			state.overflowed = true;
			DiscardRxBytes(count);
			CallError(Error::DataOverrun);
			return;
		}

		ReadRxBytes(state.outBuffer.subspan(state.stored, count));
		state.stored += count;
	}


	// The OUT completion of a transfer. Endpoint 0 arms one packet at a time, so its next packet is armed until the transfer is done.
	// Another endpoint had all its packets armed, so the completion ends its transfer.
	void OutSegmentDone(uint8 number) {
		EndpointState& state = outputs[number];
		if (!state.transferActive) {
			return;
		}

		if constexpr (Family::BufferDma) {
			// The status packet on the SETUP arm carries no data, and the arm's transfer size is not the packet's (see BeginOut()).
			if (state.setupStatus) {
				state.setupStatus = false;
				state.stored = 0;
				FinishOut(number);
				return;
			}

			if (state.dmaSpan) {
				// The core stored the packets into the span. The received count is the armed size less the XFRSIZ it left, and the span is
				// invalidated (aligned by SpanQualifiesOut()) before the CPU reads it (ST's PCD_EP_OutXfrComplete_int, stm32f4xx_hal_pcd.c:2278,
				// xfer_count = xfer_size - DOEPTSIZ.XFRSIZ).
				const uint32 armed = static_cast<uint32>(state.outBuffer.size());
				const uint32 remaining = ReadReg(USBDwc2ESPRegister::OutBase + number * USBDwc2ESPRegister::EndpointStride + USBDwc2ESPRegister::EpTsiz) & USBDwc2ESPBit::TsizXfrsizMask;
				Family::CacheInvalidate(state.outBuffer.data(), armed);
				state.stored = armed - remaining;
				FinishOut(number);
				return;
			}

			// A bounce packet: its count goes into the buffer, and the next packet is armed until the transfer is done (any endpoint, as
			// endpoint 0 does in slave mode).
			StoreBouncePacket(number);
			if (!OutDone(state)) {
				ArmOutBounce(number);
				return;
			}

			FinishOut(number);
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
		// The core has cleared EPENA at the completion, so the DMA address can be parked before the callback can start another transfer.
		ParkDmaAddress(false, number);
		if (number == 0) {
			ArmSetupReception();
		}
		else {
			const uint32 control = ControlOffset(false, number);
			WriteReg(control, ReadReg(control) | USBDwc2ESPBit::EpSnak);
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
		ParkDmaAddress(true, number);
		SetEmptyInterrupt(number, false);
		const uint32 size = static_cast<uint32>(state.inData.size());
		if (number == 0 && size == 0 && addressPending) {
			committedAddress = pendingAddress;
			addressPending = false;
		}

		// With DMA, a zero-length IN on endpoint 0 is a status stage, and the SETUP arm is prepared again before the completion, as ST does
		// (stm32f4xx_hal_pcd.c:1223-1231). The guard in ArmSetupReception() skips it when the arm is still enabled.
		if constexpr (Family::BufferDma) {
			if (number == 0 && size == 0) {
				ArmSetupReception();
			}
		}

		CallTransferComplete(static_cast<uint8>(0x80U | number), size);
	}


	// A SETUP packet has been received. The completions the hardware finished before it are reported first, the other control transfers
	// are dropped, the halt of endpoint 0 is cleared, a pending SET_ADDRESS is discarded, endpoint 0 OUT is armed for the next SETUP, and
	// only then the request is delivered.
	void HandleSetup() {
		// With DMA the setup packet is in the setup area, and the receive FIFO did not carry it (the bytes are read here, not in the FIFO path).
		if constexpr (Family::BufferDma) {
			if (!ReadSetupBounce()) {
				// The DMA address is outside the setup slots, so no packet is read. The error is reported and the SETUP arm is set up again.
				CallError(Error::Unknown);
				ArmSetupReception();
				return;
			}
		}

		const uint32 inInterrupt = ReadReg(USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpInt);
		const uint32 outInterrupt = ReadReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpInt);
		// A data packet of endpoint 0 that completed before the SETUP is stored from its bounce slot first, as the FIFO path stores it
		// (the slave FIFO stores it at its RXFLVL entry).
		if constexpr (Family::BufferDma) {
			if ((outInterrupt & USBDwc2ESPBit::IntXfrc) != 0 && outputs[0].transferActive) {
				StoreBouncePacket(0);
			}
		}

		// The control transfers that are complete are reported first. The ones that are not are stopped before any callback runs, so a
		// request that a completion's callback starts is not stopped by this SETUP.
		const bool inDone = (inInterrupt & USBDwc2ESPBit::IntXfrc) != 0 && inputs[0].transferActive && !InRemains(inputs[0]);
		const bool outDone = (outInterrupt & USBDwc2ESPBit::IntXfrc) != 0 && outputs[0].transferActive && OutDone(outputs[0]);
		WriteReg(USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpInt, inInterrupt & USBDwc2ESPBit::IntXfrc);
		WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpInt, outInterrupt & USBDwc2ESPBit::IntXfrc);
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
		const uint32 inControl = USBDwc2ESPRegister::InBase + USBDwc2ESPRegister::EpCtl;
		const uint32 outControl = USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpCtl;
		WriteReg(inControl, ReadReg(inControl) & ~USBDwc2ESPBit::EpStall);
		WriteReg(outControl, ReadReg(outControl) & ~USBDwc2ESPBit::EpStall);
		WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpInt, USBDwc2ESPBit::IntStup | USBDwc2ESPBit::IntB2bstup | USBDwc2ESPBit::IntXfrc);
		if ((outInterrupt & USBDwc2ESPBit::IntB2bstup) != 0) {
			CallError(Error::Unknown);
		}

		if (addressPending) {
			WriteReg(USBDwc2ESPRegister::Dcfg, (ReadReg(USBDwc2ESPRegister::Dcfg) & ~USBDwc2ESPBit::DcfgDadMask) | (static_cast<uint32>(committedAddress) << USBDwc2ESPBit::DcfgDadShift));
			addressPending = false;
		}

		if constexpr (Family::BufferDma) {
			WriteReg(USBDwc2ESPRegister::OutBase + USBDwc2ESPRegister::EpInt, USBDwc2ESPBit::IntStpktrx);
		}

		// With DMA the setup handler runs first, as in ST's PCD_EP_OutSetupPacket_int (stm32f4xx_hal_pcd.c:2361-2375): it may arm an OUT data
		// stage, and the SETUP arm follows. The guard in ArmSetupReception() skips the arm while EPENA is set, so the data stage is not overwritten.
		if constexpr (Family::BufferDma) {
			CallSetup(setupBytes);
			ArmSetupReception();
			return;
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
		if (!PortBlockSearchESP::FindFirstFit(Family::RxFifoWords, Family::FifoWords, words, 1, &FifoConflictEnd, &search, found)) {
			return false;
		}

		start = static_cast<uint16>(found);
		return true;
	}


	// The search's context: the port, and the IN endpoint whose held blocks are not counted (-1 for none).
	struct FifoSearch {
		const USBDwc2ESP* port;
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
				const uint32 end = PortBlockSearchESP::OverlapEnd(start, size, held.fifoStart, held.fifoWords);
				if (end != 0) {
					return end;
				}
			}

			if (held.openPending && held.pendingFifoWords != 0) {
				const uint32 end = PortBlockSearchESP::OverlapEnd(start, size, held.pendingFifoStart, held.pendingFifoWords);
				if (end != 0) {
					return end;
				}
			}
		}

		return 0;
	}


	// Resets the core and waits for the reset bit to clear and the AHB to be idle. Each wait is bounded by the timeout.
	ResultStatus CoreReset() {
		WriteReg(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlCsrst);
		ResultStatus status = WaitForBit(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlCsrst, false, USBDwc2ESPTiming::CoreResetTimeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		System::DelayUs(1);
		return WaitForBit(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlAhbidl, true, USBDwc2ESPTiming::CoreResetTimeoutMs);
	}


	// Forces the device mode. The mode takes effect 25 ms after the write (RM0383 section 22.16.2, GUSBCFG), so the core is read
	// until that time has passed, and the current mode is checked after it.
	// GUSBCFG is a read-modify-write: the UTMI interface (PHYIF 1, ULPI_UTMI_SEL 0), the HS PHY (PHYSEL 0), the timing fields, and the
	// forced device mode. The fields the P4 sets are cleared first, so no bit of the reset value is left over.
	ResultStatus ForceDeviceMode() {
		const uint32 cleared = (USBDwc2ESPBit::GusbcfgTrdtMask << USBDwc2ESPBit::GusbcfgTrdtShift) | USBDwc2ESPBit::GusbcfgToutcalMask | USBDwc2ESPBit::GusbcfgUlpiUtmiSel | USBDwc2ESPBit::GusbcfgPhysel | USBDwc2ESPBit::GusbcfgPhyif;
		const uint32 selected = USBDwc2ESPBit::GusbcfgPhyif | (USBDwc2ESPTiming::TurnaroundUtmi16 << USBDwc2ESPBit::GusbcfgTrdtShift) | USBDwc2ESPTiming::TimeoutCalUtmi;
		const uint32 gusbcfg = ReadReg(USBDwc2ESPRegister::Gusbcfg);
		WriteReg(USBDwc2ESPRegister::Gusbcfg, (gusbcfg & ~cleared) | selected | USBDwc2ESPBit::GusbcfgFdmod);
		const uint32 start = System::GetTick32();
		while (!Ticks::Elapsed(System::GetTick32(), start, USBDwc2ESPTiming::DeviceModeWaitMs)) {
			ReadReg(USBDwc2ESPRegister::Gintsts);
		}

		if ((ReadReg(USBDwc2ESPRegister::Gintsts) & USBDwc2ESPBit::GintstsCmod) != 0) {
			return ResultStatus::notReady;
		}

		return ResultStatus::ok;
	}


	ResultStatus FlushRxFifo() {
		WriteReg(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlRxfflsh);
		return WaitForBit(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlRxfflsh, false, USBDwc2ESPTiming::FifoFlushTimeoutMs);
	}


	// Flushes the TX FIFO of an IN endpoint, or every TX FIFO with FifoSelectAll. A timeout is reported as Error::Unknown.
	ResultStatus FlushTxFifo(uint32 selector) {
		WriteReg(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlTxfflsh | (selector << USBDwc2ESPBit::GrstctlTxfnumShift));
		const ResultStatus status = WaitForBit(USBDwc2ESPRegister::Grstctl, USBDwc2ESPBit::GrstctlTxfflsh, false, USBDwc2ESPTiming::FifoFlushTimeoutMs);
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
