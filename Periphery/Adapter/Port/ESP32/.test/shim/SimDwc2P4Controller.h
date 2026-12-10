#pragma once
// Software model of the ESP32-P4 OTG HS core (DWC2 4.00a, TRM chapter 44) in device mode, for the host tests on the PC. It is the
// F4 model (Port/STM32/F4/.test/shim/SimDwc2P4Controller.h) with the values the P4 core reads on the chip: 8 IN endpoints, 896 words
// of FIFO RAM, no GCCFG (the offset 0x038 is reserved), and the GUSBCFG bits of the UTMI PHY. The register rules of the DWC2 core are
// the ones the F4 model cites (RM0383 section 22); where the P4 core differs, the comment says so.
//
// The port reaches the model through the register and FIFO hooks of SimDwc2P4Adapter.h, so every access is checked against the
// rules the core follows. A test drives the host side by hand (bus reset, SETUP, IN and OUT tokens, suspend, resume, SOF), and
// reads the registers with Peek(), which has no side effects.
//
// The model keeps the register file as the software sees it, with the rules applied on each access. A rule the port breaks is
// counted in errorCount, and the first message is kept in firstError. A test checks that the count is zero at its end.
//
// Time is the tick of the host tests (SimTick.h): each register read advances it by one millisecond, so a wait loop in the port
// ends by its timeout. The device mode takes effect 25 ms after the FDMOD write, and the remote wake-up window is measured on the
// same tick.
#include <SimTick.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <deque>
#include <span>
#include <vector>


// The answer of the core to one token. None is no answer at all (an endpoint that is not enabled, or a disabled endpoint whose
// disable completes at this token).
enum class SimDwc2P4Handshake : uint8 {
	None,
	Ack,
	Nak,
	Stall
};


// Offsets from the peripheral base (0x50000000), as in the CMSIS header stm32f411xe.h.
struct SimDwc2P4Register {
	static constexpr uint32 Gotgctl = 0x000;
	static constexpr uint32 Gahbcfg = 0x008;
	static constexpr uint32 Gusbcfg = 0x00C;
	static constexpr uint32 Grstctl = 0x010;
	static constexpr uint32 Gintsts = 0x014;
	static constexpr uint32 Gintmsk = 0x018;
	static constexpr uint32 Grxstsr = 0x01C;
	static constexpr uint32 Grxstsp = 0x020;
	static constexpr uint32 Grxfsiz = 0x024;
	static constexpr uint32 Dieptxf0 = 0x028;
	static constexpr uint32 Hnptxsts = 0x02C;
	// GCCFG of the F4 core. The offset is reserved on the P4 (IDF usb_dwc_struct.h, reserved_0x0038): a write has no effect and is counted.
	static constexpr uint32 Reserved038 = 0x038;
	static constexpr uint32 Dieptxf1 = 0x104;
	// The power and clock gating register, at 0xE00 on the P4 core (IDF usb_dwc_struct.h, pcgcctl).
	static constexpr uint32 Pcgcctl = 0xE00;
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
	static constexpr uint32 FifoBase = 0x1000;
	static constexpr uint32 FifoStride = 0x1000;
	// Offsets inside an endpoint's block.
	static constexpr uint32 Ctl = 0x00;
	static constexpr uint32 Int = 0x08;
	static constexpr uint32 Tsiz = 0x10;
	static constexpr uint32 Txfsts = 0x18;
	// DIEPDMA or DOEPDMA of the endpoint block (ST's USB_OTG_INEndpointTypeDef, stm32f4xx.h).
	static constexpr uint32 Dma = 0x14;
};


// Bit positions of the registers the model reads or writes.
struct SimDwc2P4Bit {
	static constexpr uint32 GahbcfgGint = 1U << 0;
	// GAHBCFG.DMAEN: the buffer DMA of the core. The port keeps it clear (slave mode, no DMA in this version).
	static constexpr uint32 GahbcfgDmaen = 1U << 5;
	static constexpr uint32 GusbcfgFhmod = 1U << 29;
	static constexpr uint32 GusbcfgFdmod = 1U << 30;
	// GUSBCFG of the UTMI PHY (IDF usb_dwc_ll.h:228-233): PHYIF is the 16-bit interface, ULPI_UTMI_SEL selects UTMI, PHYSEL the HS PHY.
	static constexpr uint32 GusbcfgPhyif = 1U << 3;
	static constexpr uint32 GusbcfgUlpiUtmiSel = 1U << 4;
	static constexpr uint32 GusbcfgPhysel = 1U << 6;
	static constexpr uint32 GusbcfgToutcalMask = 0x7U;
	static constexpr uint32 GusbcfgTrdtShift = 10;
	static constexpr uint32 GusbcfgTrdtMask = 0xFU;
	// GOTGCTL: the B-session valid override (ST HAL stm32f412cx.h:11640-11643, the same bits on this core).
	static constexpr uint32 GotgctlBvalOvEn = 1U << 6;
	static constexpr uint32 GotgctlBvalOvVal = 1U << 7;
	static constexpr uint32 DcfgDspdMask = 0x3U;
	static constexpr uint32 GrstctlCsrst = 1U << 0;
	static constexpr uint32 GrstctlRxfflsh = 1U << 4;
	static constexpr uint32 GrstctlTxfflsh = 1U << 5;
	static constexpr uint32 GrstctlAhbidl = 1U << 31;
	static constexpr uint32 GintstsCmod = 1U << 0;
	static constexpr uint32 GintstsSof = 1U << 3;
	static constexpr uint32 GintstsRxflvl = 1U << 4;
	static constexpr uint32 GintstsGonakeff = 1U << 7;
	static constexpr uint32 GintstsUsbsusp = 1U << 11;
	static constexpr uint32 GintstsUsbrst = 1U << 12;
	static constexpr uint32 GintstsEnumdne = 1U << 13;
	static constexpr uint32 GintstsIepint = 1U << 18;
	static constexpr uint32 GintstsOepint = 1U << 19;
	static constexpr uint32 GintstsWkupint = 1U << 31;
	static constexpr uint32 DcfgDad = 0x7FU << 4;
	static constexpr uint32 DctlRwusig = 1U << 0;
	static constexpr uint32 DctlSdis = 1U << 1;
	static constexpr uint32 DctlGonsts = 1U << 3;
	static constexpr uint32 DctlSgonak = 1U << 9;
	static constexpr uint32 DctlCgonak = 1U << 10;
	static constexpr uint32 DstsSuspsts = 1U << 0;
	static constexpr uint32 DstsEnumspdMask = 0x3U << 1;
	static constexpr uint32 DstsFnsofShift = 8;
	static constexpr uint32 EpMpsizMask = 0x7FFU;
	static constexpr uint32 EpUsbaep = 1U << 15;
	static constexpr uint32 EpNaksts = 1U << 17;
	static constexpr uint32 EpStall = 1U << 21;
	static constexpr uint32 EpCnak = 1U << 26;
	static constexpr uint32 EpSnak = 1U << 27;
	static constexpr uint32 EpSd0pid = 1U << 28;
	static constexpr uint32 EpEpdis = 1U << 30;
	static constexpr uint32 EpEpena = 1U << 31;
	static constexpr uint32 EpTypeShift = 18;
	static constexpr uint32 EpTxfnumShift = 22;
	static constexpr uint32 EpTxfnumMask = 0xFU;
	static constexpr uint32 EpStableMask = EpMpsizMask | EpUsbaep | (0x3U << EpTypeShift) | EpStall | (EpTxfnumMask << EpTxfnumShift) | EpEpdis | EpEpena;
	static constexpr uint32 IntXfrc = 1U << 0;
	static constexpr uint32 IntEpdisd = 1U << 1;
	static constexpr uint32 IntStup = 1U << 3;
	static constexpr uint32 IntToc = 1U << 3;
	static constexpr uint32 IntItxfe = 1U << 4;
	static constexpr uint32 IntInepne = 1U << 6;
	static constexpr uint32 IntB2bstup = 1U << 6;
	static constexpr uint32 IntTxfe = 1U << 7;
	// DOEPINT.OTEPSPR, the status phase of a control transfer (bit 5).
	static constexpr uint32 IntOtepspr = 1U << 5;
	static constexpr uint32 TsizXfrsizMask = 0x7FFFFU;
	static constexpr uint32 TsizPktcntShift = 19;
	static constexpr uint32 TsizPktcntMask = 0x3FFU;
	static constexpr uint32 TsizStupcntShift = 29;
	static constexpr uint32 TsizStupcntMask = 0x3U;
	static constexpr uint32 Dieptxf0DepthShift = 16;
	static constexpr uint32 Dieptxf0StartMask = 0xFFFFU;
};


// The packet status values of GRXSTSP (PKTSTS, RM 22.16.2 GRXSTSP).
struct SimDwc2P4Pktsts {
	static constexpr uint32 GlobalOutNak = 0x1;
	static constexpr uint32 OutData = 0x2;
	static constexpr uint32 OutComplete = 0x3;
	static constexpr uint32 SetupComplete = 0x4;
	static constexpr uint32 SetupData = 0x6;
};


// A cache sync or an arm, in the order the port made it. The buffer DMA family records its write-backs and invalidations here, and the core
// records the arm of an endpoint when EPENA is set, so a test can check that the write-back came before the arm.
enum class SimDwc2P4CacheEventKind : uint8 {
	WriteBack,
	Invalidate,
	ArmIn,
	ArmOut
};


struct SimDwc2P4CacheEvent {
	SimDwc2P4CacheEventKind kind = SimDwc2P4CacheEventKind::WriteBack;
	uintptr_t pointer = 0;
	uint32 size = 0;
	uint32 endpoint = 0;
};


// A host buffer and the handle the core is given for it. The core's DMA address register is 32 bits, and a host pointer is not, so each
// buffer gets a handle that the model translates back (the same handle covers the buffer's bytes up to DmaHandleStride).
struct SimDwc2P4Mapping {
	const uint8* pointer = nullptr;
	uint32 handle = 0;
};


// One entry of the receive FIFO: its status and, for a data entry, its bytes.
struct SimDwc2P4RxEntry {
	uint32 pktsts = 0;
	uint32 endpoint = 0;
	uint32 byteCount = 0;
	std::vector<uint8> data;
	std::size_t readOffset = 0;
};


// Software model of the OTG FS core. One instance serves the port through SimOtgFsFamily (SimOtgFsAdapter.h). Current() is the
// instance the hooks reach; Reset() returns it to the state after a power-up.
class SimDwc2P4Controller {
public:
	static constexpr uintptr_t RegisterBase = 0x50000000;
	// The IN endpoints of the core, EP0 included: GHWCFG4.ineps = 7 counts from 0, and TRM 44.3.2 gives 8 IN endpoints active. One TX FIFO each.
	static constexpr uint32 FifoCount = 8;
	// The endpoint numbers the port may open, as the adapter counts them (one count for both directions, as on the F4).
	static constexpr uint32 EndpointCount = 8;
	// GHWCFG3.dfifodepth = 896 words, read on the chip. GDFIFOCFG.epinfobaseaddr = 896 agrees.
	static constexpr uint32 DedicatedFifoWords = 896;
	static constexpr uint32 DeviceModeDelayMs = 25;
	static constexpr uint32 ResetPolls = 2;
	static constexpr uint32 RemoteWakeupMinMs = 1;
	static constexpr uint32 RemoteWakeupMaxMs = 15;
	static constexpr uint32 RemoteWakeupEarlyMs = 5;
	// Buffer DMA: the handles of the mapped buffers start at DmaHandleBase, one DmaHandleStride apart, so a handle plus an offset stays in its
	// buffer's range (a span is at most the 512 KB of an armed transfer, so the stride holds it). The cache line is the P4's (64 bytes).
	static constexpr uint32 DmaHandleBase = 0x20000000;
	static constexpr uint32 DmaHandleStride = 0x00100000;
	static constexpr uintptr_t SimCacheLineBytes = 64;


	// Number of rule violations the port made since Reset(), and the first of them.
	uint32 errorCount = 0;
	const char* firstError = nullptr;
	// Test hook. When set, AHBIDL never becomes 1 after a core reset.
	bool ahbIdleStuck = false;
	// Test hook: the tick advances once per this many register accesses, as on a core whose reads are fast against the tick. The
	// default of 1 advances it on every access. A value of 0 is not allowed.
	uint32 accessesPerTick = 1;
	// Test hook: when non-zero, a core reset takes this many milliseconds to clear CSRST, and a FIFO flush takes this long to clear its
	// bit. Zero clears them at the next read, as before.
	uint32 resetDelayMs = 0;
	uint32 flushDelayMs = 0;
	// The bytes the host received on each IN endpoint, in order, from HostIn().
	std::array<std::vector<uint8>, EndpointCount> hostReceived;
	// One-shot test hook, run before the next write of DCTL is applied (null in normal use).
	void (*beforeDctlWrite)() = nullptr;
	// The flushes the port requested of each TX FIFO (TXFFLSH, with TXFNUM 0x10 counted for every FIFO).
	std::array<uint32, FifoCount> txFlushCount = {};
	// The IN endpoints whose current arm had a transfer size of 0 when enabled: only such an arm sends a zero-length packet.
	std::array<bool, EndpointCount> inZlpArm = {};
	// Register writes since Reset(), and the writes to the reserved offset 0x038, which the P4 core does not have (no effect).
	uint32 writeCount = 0;
	uint32 reservedWriteCount = 0;
	// The soft connects (DCTL.SFTDISCON cleared) since Reset(), and the GOTGCTL value at the last one.
	uint32 softConnectCount = 0;
	uint32 gotgctlAtSoftConnect = 0;
	// Buffer DMA: the handle of each host buffer the port mapped for the core (HandleOf()), and the cache events in their order (see above).
	std::vector<SimDwc2P4Mapping> dmaMappings;
	std::vector<SimDwc2P4CacheEvent> cacheEvents;


	static SimDwc2P4Controller& Current() {
		static SimDwc2P4Controller controller;
		return controller;
	}


	void Reset() {
		std::memset(registers, 0, sizeof(registers));
		errorCount = 0;
		firstError = nullptr;
		writeCount = 0;
		reservedWriteCount = 0;
		softConnectCount = 0;
		gotgctlAtSoftConnect = 0;
		dmaMappings.clear();
		cacheEvents.clear();
		ahbIdleStuck = false;
		resetPending = false;
		resetPolls = 0;
		gonakEffective = false;
		matchedAddress = 0;
		hostAddress = 0;
		accessesPerTick = 1;
		resetDelayMs = 0;
		flushDelayMs = 0;
		accessCount = 0;
		rxFlushStart = 0;
		txFlushStart = 0;
		rxFlushPending = false;
		txFlushPending = false;
		ahbIdle = true;
		suspended = false;
		suspendTick = 0;
		rwusigTick = 0;
		rwusigActive = false;
		frame = 0;
		forceDeviceTick = 0;
		rx.clear();
		reading = SimDwc2P4RxEntry{};
		hasReading = false;
		for (std::size_t n = 0; n < FifoCount; n++) {
			txStart[n] = 0;
			txDepth[n] = 0;
			txWords[n].clear();
			toggle[n] = 0;
			hostReceived[n].clear();
			txFlushCount[n] = 0;
			inZlpArm[n] = false;
		}
		for (std::size_t n = 0; n < EndpointCount; n++) {
			outToggle[n] = 0;
		}
	}


	// Register hooks. The offsets are from RegisterBase.
	uint32 ReadRegister(uint32 offset) {
		StepClock();
		CheckDeviceAccess(offset);
		if (offset == SimDwc2P4Register::Grstctl) {
			return ReadGrstctl();
		}
		if (offset == SimDwc2P4Register::Grxstsp) {
			return PopStatus();
		}
		return Compute(offset);
	}


	void WriteRegister(uint32 offset, uint32 value) {
		StepClock();
		writeCount++;
		if (offset == SimDwc2P4Register::Reserved038) {
			// The P4 core has no GCCFG: the offset is reserved, so the write does nothing and the test requires none of them.
			reservedWriteCount++;
			return;
		}

		CheckDeviceAccess(offset);
		// A one-shot hook at the write of DCTL: a test runs an interrupt here to model it arriving inside a read-modify-write.
		if (offset == SimDwc2P4Register::Dctl && beforeDctlWrite != nullptr) {
			void (*hook)() = beforeDctlWrite;
			beforeDctlWrite = nullptr;
			hook();
		}
		if (offset == SimDwc2P4Register::Grstctl) {
			WriteGrstctl(value);
			return;
		}
		if (offset == SimDwc2P4Register::Gintsts) {
			// RM0383 GINTSTS: GONAKEFF is cleared by CGONAK (DCTL), not by a write to this register (sections 22.16.2 and 22.17).
			const uint32 readOnly = SimDwc2P4Bit::GintstsCmod | SimDwc2P4Bit::GintstsRxflvl | SimDwc2P4Bit::GintstsIepint | SimDwc2P4Bit::GintstsOepint | SimDwc2P4Bit::GintstsGonakeff;
			registers[offset / 4] &= ~(value & ~readOnly);
			return;
		}
		if (offset == SimDwc2P4Register::Gusbcfg) {
			WriteGusbcfg(value);
			return;
		}
		if (offset == SimDwc2P4Register::Dctl) {
			WriteDctl(value);
			return;
		}
		if (offset == SimDwc2P4Register::Dieptxf0) {
			WriteTxfifoRegister(0, value);
			return;
		}
		if (offset >= SimDwc2P4Register::Dieptxf1 && offset < SimDwc2P4Register::Dieptxf1 + 4 * (FifoCount - 1)) {
			WriteTxfifoRegister((offset - SimDwc2P4Register::Dieptxf1) / 4 + 1, value);
			return;
		}
		if (offset >= SimDwc2P4Register::InBase && offset < SimDwc2P4Register::InBase + EndpointCount * SimDwc2P4Register::EndpointStride) {
			WriteInEndpoint(offset, value);
			return;
		}
		if (offset >= SimDwc2P4Register::OutBase && offset < SimDwc2P4Register::OutBase + EndpointCount * SimDwc2P4Register::EndpointStride) {
			WriteOutEndpoint(offset, value);
			return;
		}
		registers[offset / 4] = value;
	}


	uint32 ReadFifo(uint32 offset) {
		(void)offset;
		if (!hasReading || reading.readOffset >= reading.data.size()) {
			Fail("the port read the receive FIFO with no packet data left");
			return 0;
		}
		uint32 word = 0;
		for (std::size_t i = 0; i < 4 && reading.readOffset + i < reading.data.size(); i++) {
			word |= static_cast<uint32>(reading.data[reading.readOffset + i]) << (8 * i);
		}
		reading.readOffset += 4;
		return word;
	}


	void WriteFifo(uint32 offset, uint32 value) {
		const uint32 index = (offset - SimDwc2P4Register::FifoBase) / SimDwc2P4Register::FifoStride;
		if (index >= FifoCount) {
			Fail("the port wrote a FIFO that the core does not have");
			return;
		}

		// RM0383, "Generic non-periodic IN data transfers": the core delimits the FIFO packets by the DIEPTSIZ in force, so the transfer
		// is armed (DIEPTSIZ, then DIEPCTL with CNAK and EPENA) before its data is written, and the data is no more than it counts.
		const uint32 ctl = SimDwc2P4Register::InBase + index * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		if ((registers[ctl / 4] & SimDwc2P4Bit::EpEpena) == 0) {
			Fail("a TX FIFO was written while its IN endpoint was not enabled (the DIEPTSIZ and DIEPCTL arm comes first)");
		}
		else if (txWords[index].size() + 1 > ArmedWords(index)) {
			Fail("a TX FIFO word was written beyond what the armed DIEPTSIZ counts");
		}
		if (txDepth[index] == 0) {
			Fail("the port wrote a TX FIFO with no words allocated");
			return;
		}
		if (txWords[index].size() >= txDepth[index]) {
			Fail("the port overfilled a TX FIFO");
			return;
		}
		txWords[index].push_back(value);
	}


	// Host side. The host drives one event at a time; the port's interrupt is served by the test between two events.
	// The core makes a pending SGONAK effective: GINTSTS.GONAKEFF is raised, and OUT tokens are NAKed from then on.
	void HostGlobalNakEffective() {
		if ((registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlGonsts) == 0) {
			return;
		}

		gonakEffective = true;
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsGonakeff;
		// RM0383, GRXSTSP: the core pushes a "global OUT NAK" status (PKTSTS 0001) when the NAK takes effect. The port pops it. In buffer DMA
		// the receive FIFO is not used, so no entry is made.
		if (!DmaEnabled()) {
			SimDwc2P4RxEntry status;
			status.pktsts = SimDwc2P4Pktsts::GlobalOutNak;
			PushRx(status);
		}
	}


	// The address the core answers at: latched at the SET_ADDRESS status stage (see HostIn()), and 0 after a bus reset.
	uint32 MatchedAddress() const {
		return matchedAddress;
	}


	// The address the host sends its tokens to. A token to any other address is ignored (no answer, no effect). The host is at 0 after
	// a bus reset, and moves to the new address once the status stage of SET_ADDRESS has completed.
	void SetHostAddress(uint32 address) {
		hostAddress = address;
	}


	// A bus reset of the host: USBRST, then the enumeration at the speed the host negotiates (ENUMDNE with DSTS.ENUMSPD). Both flags are
	// set at once, so an interrupt that serves them reports the speed to the port, as the bus does. The default is full speed on the HS PHY.
	void HostBusReset(uint32 enumeratedSpeed = 1) {
		matchedAddress = 0;
		hostAddress = 0;
		registers[SimDwc2P4Register::Dcfg / 4] &= ~SimDwc2P4Bit::DcfgDad;
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsUsbrst;
		suspended = false;
		rwusigActive = false;
		HostEnumerationDone(enumeratedSpeed);
	}


	void HostEnumerationDone(uint32 speed) {
		registers[SimDwc2P4Register::Dsts / 4] = (registers[SimDwc2P4Register::Dsts / 4] & ~SimDwc2P4Bit::DstsEnumspdMask) | ((speed << 1) & SimDwc2P4Bit::DstsEnumspdMask);
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsEnumdne;
	}


	void HostSuspend() {
		if (suspended) {
			return;
		}
		suspended = true;
		suspendTick = System::GetTick32();
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsUsbsusp;
	}


	void HostResume() {
		suspended = false;
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsWkupint;
	}


	// Returns false, and does nothing, while the bus is suspended: the core raises no start of frame then.
	bool HostSof() {
		if (suspended) {
			return false;
		}
		frame = (frame + 1) & 0x3FFF;
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsSof;
		return true;
	}


	// Sends a start of frame with the given number, for a test that needs a chosen frame where HostSof() counts on. The frame field
	// keeps its 14 bits, and the SOF flag is raised as HostSof() raises it.
	void HostStartOfFrame(uint32 number) {
		frame = number & 0x3FFF;
		registers[SimDwc2P4Register::Gintsts / 4] |= SimDwc2P4Bit::GintstsSof;
	}


	bool IsSuspended() const {
		return suspended;
	}


	uint32 FrameNumber() const {
		return frame;
	}


	// A SETUP token with its eight bytes. The core accepts it only while endpoint 0 OUT is enabled.
	SimDwc2P4Handshake HostSetup(std::span<const uint8, 8> setup) {
		if (hostAddress != matchedAddress || (registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlSdis) != 0) {
			return SimDwc2P4Handshake::None;
		}

		// RM0383, "Control OUT" (RM 44545): a SETUP is received irrespective of EPENA and NAK. The count it uses is DOEPTSIZ0's STUPCNT.
		uint32& tsiz = registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Tsiz) / 4];
		const uint32 stupcnt = (tsiz >> SimDwc2P4Bit::TsizStupcntShift) & SimDwc2P4Bit::TsizStupcntMask;
		if (stupcnt == 0) {
			registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntB2bstup;
		}
		else {
			tsiz = (tsiz & ~(SimDwc2P4Bit::TsizStupcntMask << SimDwc2P4Bit::TsizStupcntShift)) | ((stupcnt - 1) << SimDwc2P4Bit::TsizStupcntShift);
		}
		if (DmaEnabled()) {
			// Buffer DMA: the packet goes to the setup area, and the core clears EPENA of control OUT 0 at the setup completion (RM0090,
			// "SETUP transactions", step 5), as it does for the FIFO entry.
			WriteDmaSetup(setup);
			registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Ctl) / 4] &= ~SimDwc2P4Bit::EpEpena;
		}
		else {
			SimDwc2P4RxEntry data;
			data.pktsts = SimDwc2P4Pktsts::SetupData;
			data.byteCount = 8;
			data.data.assign(setup.begin(), setup.end());
			PushRx(data);
			SimDwc2P4RxEntry done;
			done.pktsts = SimDwc2P4Pktsts::SetupComplete;
			PushRx(done);
		}
		// RM0090 (Rev 22), "Internal data flow": "The core internally sets the IN NAK and OUT NAK bits for the control IN/OUT endpoints
		// on which the SETUP packet was received." Both directions of endpoint 0 hold NAK until the port arms a transfer (CNAK).
		registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Ctl) / 4] |= SimDwc2P4Bit::EpNaksts;
		registers[(SimDwc2P4Register::InBase + SimDwc2P4Register::Ctl) / 4] |= SimDwc2P4Bit::EpNaksts;
		registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntStup;
		return SimDwc2P4Handshake::Ack;
	}


	// An IN token on endpoint endpoint. The bytes the core sends are appended to hostReceived[endpoint].
	SimDwc2P4Handshake HostIn(uint32 endpoint) {
		if (hostAddress != matchedAddress || (registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlSdis) != 0) {
			return SimDwc2P4Handshake::None;
		}

		const uint32 ctlOffset = SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		uint32& control = registers[ctlOffset / 4];
		if (!(control & SimDwc2P4Bit::EpUsbaep)) {
			return SimDwc2P4Handshake::None;
		}
		if ((control & SimDwc2P4Bit::EpEpdis) && (control & SimDwc2P4Bit::EpEpena)) {
			CompleteDisable(endpoint, false);
			return SimDwc2P4Handshake::None;
		}
		if (control & SimDwc2P4Bit::EpStall) {
			return SimDwc2P4Handshake::Stall;
		}
		if (!(control & SimDwc2P4Bit::EpEpena)) {
			return SimDwc2P4Handshake::None;
		}
		if (control & SimDwc2P4Bit::EpNaksts) {
			return SimDwc2P4Handshake::Nak;
		}
		uint32& tsiz = registers[(ctlOffset + SimDwc2P4Register::Tsiz - SimDwc2P4Register::Ctl) / 4];
		uint32 xfrsiz = tsiz & SimDwc2P4Bit::TsizXfrsizMask;
		uint32 packets = (tsiz >> SimDwc2P4Bit::TsizPktcntShift) & SimDwc2P4Bit::TsizPktcntMask;
		if (packets == 0) {
			return SimDwc2P4Handshake::Nak;
		}
		// The core sends a zero-length packet only from an arm whose transfer size was 0 when the endpoint was enabled (RM0383, IN data
		// transfers). A count of data packets that has run out of data sends nothing, so the data is never followed by a packet of no
		// data: the port arms that packet on its own (observed on an STM32F411: the CDC function stayed busy).
		if (xfrsiz == 0 && !inZlpArm[endpoint]) {
			Fail("an IN token asked for a zero-length packet from a count that holds no data (the zero-length packet is armed on its own)");
			return SimDwc2P4Handshake::Nak;
		}

		const uint32 maxPacket = MaxPacketOf(control, endpoint);
		const uint32 length = xfrsiz < maxPacket ? xfrsiz : maxPacket;
		if (DmaEnabled()) {
			if (!ReadDmaPacket(endpoint, length)) {
				return SimDwc2P4Handshake::Nak;
			}
		}
		else {
			const uint32 words = (length + 3) / 4;
			std::deque<uint32>& fifo = txWords[endpoint];
			if (fifo.size() < words) {
				Fail("an IN token read the TX FIFO short of the packet");
				return SimDwc2P4Handshake::Nak;
			}
			for (uint32 i = 0; i < length; i++) {
				const uint32 word = fifo[i / 4];
				hostReceived[endpoint].push_back(static_cast<uint8>(word >> (8 * (i % 4))));
			}
			fifo.erase(fifo.begin(), fifo.begin() + words);
		}
		xfrsiz -= length;
		packets--;
		tsiz = xfrsiz | (packets << SimDwc2P4Bit::TsizPktcntShift);
		toggle[endpoint] ^= 1;
		if (packets == 0) {
			control &= ~SimDwc2P4Bit::EpEpena;
			registers[(SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntXfrc;
			// RM0383, "Endpoint initialization on SetAddress command": the core answers at the address in DCFG.DAD as it is when the
			// SET_ADDRESS status stage (a zero-length IN on endpoint 0) completes. A later write of DCFG.DAD is not applied until the
			// next status stage. The model latches at every zero-length IN on endpoint 0, not only at a SET_ADDRESS status, which the core
			// cannot tell apart: the latch changes the address only when DCFG.DAD differs from it, and the port writes DCFG.DAD only for
			// SET_ADDRESS, so both readings give the same address for every sequence the port produces.
			if (endpoint == 0 && length == 0) {
				matchedAddress = (registers[SimDwc2P4Register::Dcfg / 4] & SimDwc2P4Bit::DcfgDad) >> 4;
			}
		}
		else if (!DmaEnabled() && txWords[endpoint].size() * 4 < xfrsiz) {
			registers[(SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntTxfe;
		}
		return SimDwc2P4Handshake::Ack;
	}


	// An OUT token on endpoint endpoint carrying data. The packet is stored in the receive FIFO when the endpoint accepts it.
	SimDwc2P4Handshake HostOut(uint32 endpoint, std::span<const uint8> data) {
		if (hostAddress != matchedAddress || (registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlSdis) != 0) {
			return SimDwc2P4Handshake::None;
		}

		const uint32 ctlOffset = SimDwc2P4Register::OutBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		uint32& control = registers[ctlOffset / 4];
		if (!(control & SimDwc2P4Bit::EpUsbaep)) {
			return SimDwc2P4Handshake::None;
		}
		if ((control & SimDwc2P4Bit::EpEpdis) && (control & SimDwc2P4Bit::EpEpena)) {
			CompleteDisable(endpoint, true);
			return SimDwc2P4Handshake::None;
		}
		if (control & SimDwc2P4Bit::EpStall) {
			return SimDwc2P4Handshake::Stall;
		}
		if (!(control & SimDwc2P4Bit::EpEpena) || (control & SimDwc2P4Bit::EpNaksts) || gonakEffective) {
			return SimDwc2P4Handshake::Nak;
		}
		uint32& tsiz = registers[(ctlOffset + SimDwc2P4Register::Tsiz - SimDwc2P4Register::Ctl) / 4];
		uint32 xfrsiz = tsiz & SimDwc2P4Bit::TsizXfrsizMask;
		uint32 packets = (tsiz >> SimDwc2P4Bit::TsizPktcntShift) & SimDwc2P4Bit::TsizPktcntMask;
		if (packets == 0) {
			return SimDwc2P4Handshake::Nak;
		}
		const uint32 maxPacket = MaxPacketOf(control, endpoint);
		if (data.size() > maxPacket) {
			Fail("an OUT packet is longer than the endpoint's maximum packet size");
			return SimDwc2P4Handshake::Nak;
		}
		if (DmaEnabled()) {
			if (!WriteDmaPacket(endpoint, data)) {
				return SimDwc2P4Handshake::Nak;
			}
		}
		else {
			if (RxWordsUsed() + 1 + (data.size() + 3) / 4 > RxFifoWords()) {
				Fail("the receive FIFO overflowed");
				return SimDwc2P4Handshake::Nak;
			}
			SimDwc2P4RxEntry packet;
			packet.pktsts = SimDwc2P4Pktsts::OutData;
			packet.endpoint = endpoint;
			packet.byteCount = static_cast<uint32>(data.size());
			packet.data.assign(data.begin(), data.end());
			PushRx(packet);
		}
		const uint32 length = static_cast<uint32>(data.size());
		xfrsiz = xfrsiz > length ? xfrsiz - length : 0;
		packets--;
		// The SETUP count (STUPCNT) of a control OUT 0 arm stays with the arm, as the board showed: this packet rewrites the transfer size and
		// the packet count only.
		const uint32 stupBits = tsiz & (SimDwc2P4Bit::TsizStupcntMask << SimDwc2P4Bit::TsizStupcntShift);
		tsiz = stupBits | xfrsiz | (packets << SimDwc2P4Bit::TsizPktcntShift);
		outToggle[endpoint] ^= 1;
		if (packets == 0 || length < maxPacket) {
			// Buffer DMA: an empty packet on control OUT 0 is the status phase of a control transfer, and the core marks it OTEPSPR (the port
			// clears it). The status packet of a control read lands on the enabled SETUP arm (STUPCNT is still set), and the core leaves that
			// arm enabled: the board showed EPENA still set after the status packet (DOEPCTL0 0x80028000 with XFRC set).
			const bool statusOnSetupArm = endpoint == 0 && length == 0 && DmaEnabled() && stupBits != 0;
			if (endpoint == 0 && length == 0 && DmaEnabled()) {
				registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntOtepspr;
			}

			if (!DmaEnabled()) {
				SimDwc2P4RxEntry done;
				done.pktsts = SimDwc2P4Pktsts::OutComplete;
				done.endpoint = endpoint;
				PushRx(done);
			}
			if (!statusOnSetupArm) {
				control &= ~SimDwc2P4Bit::EpEpena;
			}
			registers[(SimDwc2P4Register::OutBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Int) / 4] |= SimDwc2P4Bit::IntXfrc;
		}
		return SimDwc2P4Handshake::Ack;
	}


	// The interrupt line: the global interrupt is enabled and a flag is set that its mask lets through.
	bool InterruptPending() const {
		if (simCriticalDepth > 0) {
			return false;
		}

		return (registers[SimDwc2P4Register::Gahbcfg / 4] & SimDwc2P4Bit::GahbcfgGint) != 0 && (GintstsValue() & registers[SimDwc2P4Register::Gintmsk / 4]) != 0;
	}


	// Buffer DMA. The core runs in buffer DMA when GAHBCFG.DMAEN is set. Its packets are then moved to and from the buffers at the endpoint's
	// DMA address, not through the FIFOs, so no receive FIFO entry is made for them.
	bool DmaEnabled() const {
		return (registers[SimDwc2P4Register::Gahbcfg / 4] & SimDwc2P4Bit::GahbcfgDmaen) != 0;
	}


	// The handle of a host buffer, given to the core. The first call for a buffer maps it; later calls give the same handle.
	uint32 HandleOf(const void* pointer) {
		const uint8* bytes = static_cast<const uint8*>(pointer);
		for (const SimDwc2P4Mapping& mapping : dmaMappings) {
			if (mapping.pointer == bytes) {
				return mapping.handle;
			}
		}

		const uint32 handle = DmaHandleBase + static_cast<uint32>(dmaMappings.size()) * DmaHandleStride;
		dmaMappings.push_back(SimDwc2P4Mapping{ bytes, handle });
		return handle;
	}


	// The host bytes at a DMA address, or null when no mapping holds it. It does not fail: the arm log uses it.
	const uint8* Lookup(uint32 address) const {
		for (const SimDwc2P4Mapping& mapping : dmaMappings) {
			if (address >= mapping.handle && address - mapping.handle < DmaHandleStride) {
				return mapping.pointer + (address - mapping.handle);
			}
		}

		return nullptr;
	}


	// The host bytes for a count of bytes at a DMA address. An address that is not four-byte aligned, or names no buffer, is a rule violation.
	uint8* CheckedHost(uint32 address) {
		if ((address & 3U) != 0) {
			Fail("a buffer DMA address is not four-byte aligned");
			return nullptr;
		}

		const uint8* host = Lookup(address);
		if (host == nullptr) {
			Fail("a buffer DMA address names no mapped buffer");
			return nullptr;
		}

		return const_cast<uint8*>(host);
	}


	// Buffer DMA, an IN packet: the core reads length bytes at DIEPDMA and advances the address past them.
	bool ReadDmaPacket(uint32 endpoint, uint32 length) {
		if (length == 0) {
			return true;
		}

		uint32& address = registers[(SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Dma) / 4];
		const uint8* host = CheckedHost(address);
		if (host == nullptr) {
			return false;
		}

		hostReceived[endpoint].insert(hostReceived[endpoint].end(), host, host + length);
		address += length;
		return true;
	}


	// Buffer DMA, an OUT packet: the core writes the data at DOEPDMA and advances the address past it.
	bool WriteDmaPacket(uint32 endpoint, std::span<const uint8> data) {
		if (data.empty()) {
			return true;
		}

		uint32& address = registers[(SimDwc2P4Register::OutBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Dma) / 4];
		uint8* host = CheckedHost(address);
		if (host == nullptr) {
			return false;
		}

		std::memcpy(host, data.data(), data.size());
		address += static_cast<uint32>(data.size());
		return true;
	}


	// Buffer DMA, a SETUP packet: the core writes the eight bytes at the endpoint 0 OUT DMA address, the current one, and advances the address
	// by 8, so a back-to-back packet goes to the next slot (the board showed this on the P4: the DOEPDMA0 of the second SETUP was 8 past
	// the first, and it moved when the port parked the register).
	void WriteDmaSetup(std::span<const uint8, 8> setup) {
		uint32& dma = registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Dma) / 4];
		uint8* host = CheckedHost(dma);
		if (host != nullptr) {
			std::memcpy(host, setup.data(), setup.size());
		}

		dma += setup.size();
	}


	// Records a cache sync of the buffer family. An invalidation of a range that is not cache-line aligned is a rule violation of the port.
	void RecordCacheEvent(SimDwc2P4CacheEventKind kind, const void* pointer, std::size_t size) {
		const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
		if (kind == SimDwc2P4CacheEventKind::Invalidate && ((address % SimCacheLineBytes) != 0 || (size % SimCacheLineBytes) != 0)) {
			Fail("CacheInvalidate was given a range that is not cache-line aligned");
		}

		cacheEvents.push_back(SimDwc2P4CacheEvent{ kind, address, static_cast<uint32>(size), 0 });
	}


	// The register as the software would read it, without a tick, a rule check or a side effect.
	uint32 Peek(uint32 offset) const {
		return Compute(offset);
	}


	uint32 PeekFifoWords(uint32 endpoint) const {
		return static_cast<uint32>(txWords[endpoint].size());
	}


	uint32 ToggleOf(uint32 endpoint) const {
		return toggle[endpoint];
	}


	uint32 OutToggleOf(uint32 endpoint) const {
		return outToggle[endpoint];
	}


	void Fail(const char* message) {
		errorCount++;
		if (firstError == nullptr) {
			firstError = message;
		}
	}


private:
	// The registers below 0x1000 as the software reads and writes them. The fields that the core changes itself are kept here too,
	// and Compute() reports the derived bits.
	uint32 registers[0x1000 / 4] = {};
	bool resetPending = false;
	uint32 resetPolls = 0;
	bool gonakEffective = false;
	uint32 matchedAddress = 0;
	uint32 hostAddress = 0;
	uint32 resetStart = 0;
	uint32 accessCount = 0;
	uint32 rxFlushStart = 0;
	uint32 txFlushStart = 0;
	bool rxFlushPending = false;
	bool txFlushPending = false;


	// One register access. The tick advances once per accessesPerTick accesses; the count is taken before the check, so a count of
	// 1 advances on the first access, and a count that is never reached never advances the tick.
	void StepClock() {
		accessCount++;
		if (accessCount % accessesPerTick == 0) {
			SimStepTick();
		}
	}


	// The flush bits the core still shows. A flush with a delay keeps its bit set until the delay has passed.
	uint32 PendingFlushBits() const {
		uint32 bits = 0;
		if (rxFlushPending && !Ticks::Elapsed(System::GetTick32(), rxFlushStart, flushDelayMs)) {
			bits |= SimDwc2P4Bit::GrstctlRxfflsh;
		}

		if (txFlushPending && !Ticks::Elapsed(System::GetTick32(), txFlushStart, flushDelayMs)) {
			bits |= SimDwc2P4Bit::GrstctlTxfflsh;
		}

		return bits;
	}
	bool ahbIdle = true;
	bool suspended = false;
	uint32 suspendTick = 0;
	uint32 rwusigTick = 0;
	bool rwusigActive = false;
	uint32 frame = 0;
	uint32 forceDeviceTick = 0;
	std::deque<SimDwc2P4RxEntry> rx;
	SimDwc2P4RxEntry reading;
	bool hasReading = false;
	std::array<uint32, FifoCount> txStart = {};
	std::array<uint32, FifoCount> txDepth = {};
	std::array<std::deque<uint32>, FifoCount> txWords;
	std::array<uint32, FifoCount> toggle = {};
	std::array<uint32, EndpointCount> outToggle = {};


	// The FIFO words the armed IN transfer of an endpoint still needs: each packet its DIEPTSIZ counts takes the words of its bytes, so
	// the transfer size and the packet count of the arm decide the total.
	uint32 ArmedWords(uint32 endpoint) const {
		const uint32 ctl = SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		const uint32 tsiz = registers[(ctl + SimDwc2P4Register::Tsiz - SimDwc2P4Register::Ctl) / 4];
		uint32 left = tsiz & SimDwc2P4Bit::TsizXfrsizMask;
		const uint32 packets = (tsiz >> SimDwc2P4Bit::TsizPktcntShift) & SimDwc2P4Bit::TsizPktcntMask;
		const uint32 maxPacket = MaxPacketOf(registers[ctl / 4], endpoint);
		uint32 words = 0;
		for (uint32 i = 0; i < packets && left > 0; i++) {
			const uint32 length = left < maxPacket ? left : maxPacket;
			words += (length + 3) / 4;
			left -= length;
		}

		return words;
	}


	// The maximum packet size of an endpoint. Endpoint 0 has a two-bit code (RM0383 section 22.16.4, DIEPCTL0): 00 is 64 bytes, and each
	// step halves it.
	static uint32 MaxPacketOf(uint32 control, uint32 endpoint) {
		const uint32 field = control & SimDwc2P4Bit::EpMpsizMask;
		if (endpoint != 0) {
			return field;
		}

		return 64U >> (field & 0x3U);
	}


	bool DeviceModeNow() const {
		if ((registers[SimDwc2P4Register::Gusbcfg / 4] & SimDwc2P4Bit::GusbcfgFdmod) == 0) {
			return false;
		}
		return Ticks::Elapsed(System::GetTick32(), forceDeviceTick, DeviceModeDelayMs);
	}


	void CheckDeviceAccess(uint32 offset) {
		if (offset >= SimDwc2P4Register::Dcfg && offset < SimDwc2P4Register::FifoBase && !DeviceModeNow()) {
			Fail("a device register was accessed before the device mode took effect (25 ms after FDMOD)");
		}
	}


	uint32 RxFifoWords() const {
		return registers[SimDwc2P4Register::Grxfsiz / 4] & 0xFFFFU;
	}


	uint32 RxWordsUsed() const {
		uint32 words = 0;
		for (const SimDwc2P4RxEntry& entry : rx) {
			words += 1 + static_cast<uint32>((entry.data.size() + 3) / 4);
		}
		if (hasReading) {
			words += 1 + static_cast<uint32>((reading.data.size() - reading.readOffset + 3) / 4);
		}
		return words;
	}


	void PushRx(const SimDwc2P4RxEntry& entry) {
		if (RxWordsUsed() + 1 + (entry.data.size() + 3) / 4 > RxFifoWords()) {
			Fail("the receive FIFO overflowed");
			return;
		}
		rx.push_back(entry);
	}


	static uint32 StatusWord(const SimDwc2P4RxEntry& entry) {
		return (entry.endpoint & 0xFU) | ((entry.byteCount & 0x7FFU) << 4) | ((entry.pktsts & 0xFU) << 17);
	}


	uint32 PopStatus() {
		if (hasReading && reading.readOffset < reading.data.size()) {
			Fail("the port popped the next status before it read the packet data");
		}
		if (rx.empty()) {
			hasReading = false;
			return 0;
		}
		reading = rx.front();
		rx.pop_front();
		hasReading = true;
		// RM0090 (Rev 22), "SETUP transactions", internal data flow, step 5: "When the application pops the Setup stage done word from the
		// receive FIFO, the core interrupts the application with an STUP interrupt ... The core clears the endpoint enable bit for control
		// OUT endpoints." The abandoned OUT data stage of endpoint 0 is therefore not enabled, and it needs no disable: the core cannot
		// disable control OUT endpoint 0 (RM0090, DOEPCTL0 EPDIS: "The application cannot disable control OUT endpoint 0").
		if (reading.pktsts == SimDwc2P4Pktsts::SetupComplete) {
			registers[(SimDwc2P4Register::OutBase + SimDwc2P4Register::Ctl) / 4] &= ~SimDwc2P4Bit::EpEpena;
		}
		return StatusWord(reading);
	}


	void WriteGrstctl(uint32 value) {
		if (value & SimDwc2P4Bit::GrstctlCsrst) {
			resetPending = true;
			resetPolls = ResetPolls;
			resetStart = System::GetTick32();
			ahbIdle = false;
			return;
		}
		if (value & SimDwc2P4Bit::GrstctlRxfflsh) {
			rx.clear();
			hasReading = false;
			rxFlushPending = flushDelayMs > 0;
			rxFlushStart = System::GetTick32();
		}
		if (value & SimDwc2P4Bit::GrstctlTxfflsh) {
			txFlushPending = flushDelayMs > 0;
			txFlushStart = System::GetTick32();
			const uint32 number = (value >> 6) & 0x1FU;
			// RM0383, TXFFLSH: a TX FIFO is flushed once its endpoint is disabled (the transfer-stop sequence flushes after EPDISD, sections
			// 22.17 and 22.16.4), so a flush while the endpoint is enabled is a rule error.
			for (uint32 n = 0; n < EndpointCount; n++) {
				const uint32 ctl = SimDwc2P4Register::InBase + n * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
				if ((number == 0x10 || number == n) && (registers[ctl / 4] & SimDwc2P4Bit::EpEpena) != 0) {
					Fail("a TX FIFO was flushed while its IN endpoint was enabled (flush after EPDISD)");
				}
			}

			if (number == 0x10) {
				for (std::size_t n = 0; n < FifoCount; n++) {
					txWords[n].clear();
					txFlushCount[n]++;
				}
			}
			else if (number < FifoCount) {
				txWords[number].clear();
				txFlushCount[number]++;
			}
			else {
				Fail("the port flushed a TX FIFO that the core does not have");
			}
		}
	}


	uint32 ReadGrstctl() {
		if (resetPending) {
			const bool busy = resetDelayMs == 0 ? resetPolls > 0 : !Ticks::Elapsed(System::GetTick32(), resetStart, resetDelayMs);
			if (busy) {
				if (resetDelayMs == 0) {
					resetPolls--;
				}

				return SimDwc2P4Bit::GrstctlCsrst;
			}

			resetPending = false;
			ahbIdle = !ahbIdleStuck;
		}
		return (ahbIdle ? SimDwc2P4Bit::GrstctlAhbidl : 0U) | PendingFlushBits();
	}


	void WriteGusbcfg(uint32 value) {
		const bool wasForced = (registers[SimDwc2P4Register::Gusbcfg / 4] & SimDwc2P4Bit::GusbcfgFdmod) != 0;
		if ((value & SimDwc2P4Bit::GusbcfgFdmod) && !wasForced) {
			forceDeviceTick = System::GetTick32();
		}
		// The F4 model forces PHYSEL (the FS PHY) here. The P4 port writes PHYSEL itself, 0 for the HS PHY, and the model stores the value.
		registers[SimDwc2P4Register::Gusbcfg / 4] = value;
	}


	void WriteDctl(uint32 value) {
		// RM0383, DCTL.SGONAK: the request is pending until the core makes the NAK effective (HostGlobalNakEffective()). OUT packets are
		// still accepted until then (RM0383, "Global OUT NAK"), and the effective flag is GINTSTS.GONAKEFF.
		if (value & SimDwc2P4Bit::DctlSgonak) {
			// RM0383, DCTL.SGONAK (sections 22.16.4 and 22.17): the application checks GONAKEFF before it sets the bit, so a second
			// request while the global NAK is pending or effective is not written.
			if (registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlGonsts) {
				Fail("SGONAK was written while the global OUT NAK was already pending or effective");
			}

			registers[SimDwc2P4Register::Dctl / 4] |= SimDwc2P4Bit::DctlGonsts;
		}
		if (value & SimDwc2P4Bit::DctlCgonak) {
			registers[SimDwc2P4Register::Dctl / 4] &= ~SimDwc2P4Bit::DctlGonsts;
			registers[SimDwc2P4Register::Gintsts / 4] &= ~SimDwc2P4Bit::GintstsGonakeff;
			gonakEffective = false;
		}
		const bool rwusig = (value & SimDwc2P4Bit::DctlRwusig) != 0;
		if (rwusig && !rwusigActive) {
			if (suspended && !Ticks::Elapsed(System::GetTick32(), suspendTick, RemoteWakeupEarlyMs)) {
				Fail("remote wake-up signalling started less than 5 ms after the suspend");
			}
			rwusigTick = System::GetTick32();
			rwusigActive = true;
		}
		else if (!rwusig && rwusigActive) {
			rwusigActive = false;
			const uint32 held = System::GetTick32() - rwusigTick;
			if (held < RemoteWakeupMinMs || held > RemoteWakeupMaxMs) {
				Fail("remote wake-up signalling was held outside 1 to 15 ms");
			}
		}
		// A soft connect is DCTL.SFTDISCON cleared. The GOTGCTL value at that moment is kept for the test of the B-session override.
		if ((registers[SimDwc2P4Register::Dctl / 4] & SimDwc2P4Bit::DctlSdis) != 0 && (value & SimDwc2P4Bit::DctlSdis) == 0) {
			softConnectCount++;
			gotgctlAtSoftConnect = registers[SimDwc2P4Register::Gotgctl / 4];
		}

		const uint32 stored = value & (SimDwc2P4Bit::DctlSdis | SimDwc2P4Bit::DctlRwusig);
		registers[SimDwc2P4Register::Dctl / 4] = (registers[SimDwc2P4Register::Dctl / 4] & ~(SimDwc2P4Bit::DctlSdis | SimDwc2P4Bit::DctlRwusig)) | stored;
	}


	void WriteTxfifoRegister(uint32 index, uint32 value) {
		const uint32 start = value & SimDwc2P4Bit::Dieptxf0StartMask;
		const uint32 depth = value >> SimDwc2P4Bit::Dieptxf0DepthShift;
		if (index > 0 && (registers[(SimDwc2P4Register::InBase + index * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl) / 4] & SimDwc2P4Bit::EpEpena)) {
			Fail("a TX FIFO was allocated while its endpoint was enabled");
		}
		if (start + depth > DedicatedFifoWords) {
			Fail("a TX FIFO runs past the dedicated RAM");
		}
		const uint32 rxWords = RxFifoWords();
		if (depth > 0 && start < rxWords) {
			Fail("a TX FIFO overlaps the receive FIFO");
		}
		for (std::size_t n = 0; n < FifoCount; n++) {
			if (n == index || txDepth[n] == 0 || depth == 0) {
				continue;
			}
			if (start < txStart[n] + txDepth[n] && txStart[n] < start + depth) {
				Fail("two TX FIFOs overlap");
			}
		}
		txStart[index] = start;
		txDepth[index] = depth;
		if (index == 0) {
			registers[SimDwc2P4Register::Dieptxf0 / 4] = value;
		}
		else {
			registers[(SimDwc2P4Register::Dieptxf1 + (index - 1) * 4) / 4] = value;
		}
	}


	void WriteInEndpoint(uint32 offset, uint32 value) {
		WriteEndpoint(offset, value, false);
	}


	void WriteOutEndpoint(uint32 offset, uint32 value) {
		WriteEndpoint(offset, value, true);
	}


	void WriteEndpoint(uint32 offset, uint32 value, bool isOut) {
		const uint32 base = isOut ? SimDwc2P4Register::OutBase : SimDwc2P4Register::InBase;
		const uint32 endpoint = (offset - base) / SimDwc2P4Register::EndpointStride;
		const uint32 field = (offset - base) % SimDwc2P4Register::EndpointStride;
		uint32& stored = registers[offset / 4];
		if (field == SimDwc2P4Register::Ctl) {
			WriteControl(endpoint, isOut, value);
			return;
		}
		if (field == SimDwc2P4Register::Int) {
			stored &= ~value;
			return;
		}
		if (field == SimDwc2P4Register::Tsiz) {
			const uint32 ctlOffset = base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
			if (registers[ctlOffset / 4] & SimDwc2P4Bit::EpEpena) {
				Fail(isOut ? "the transfer size was written while the OUT endpoint was enabled" : "the transfer size was written while the IN endpoint was enabled");
			}
		}
		stored = value;
	}


	// The control register. SNAK and CNAK set and clear the NAK status, SD0PID resets the toggle, and EPENA only sets (it is cleared by
	// the completion or the disable). EPDIS is accepted only with EPENA set, and an OUT disable needs the global OUT NAK (RM 22.17).
	void WriteControl(uint32 endpoint, bool isOut, uint32 value) {
		const uint32 offset = (isOut ? SimDwc2P4Register::OutBase : SimDwc2P4Register::InBase) + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		uint32& stored = registers[offset / 4];
		const uint32 old = stored;
		if (value & SimDwc2P4Bit::EpSd0pid) {
			if (isOut) {
				outToggle[endpoint] = 0;
			}
			else {
				toggle[endpoint] = 0;
			}
		}
		if (value & SimDwc2P4Bit::EpSnak) {
			stored |= SimDwc2P4Bit::EpNaksts;
		}
		if (value & SimDwc2P4Bit::EpCnak) {
			stored &= ~SimDwc2P4Bit::EpNaksts;
		}
		bool disableRequested = (value & SimDwc2P4Bit::EpEpdis) != 0;
		if (disableRequested && (old & SimDwc2P4Bit::EpEpena) == 0) {
			Fail("EPDIS was written with the endpoint not enabled");
			disableRequested = false;
		}
		if (disableRequested && isOut && !gonakEffective) {
			Fail("an OUT endpoint was disabled before the global OUT NAK was effective (GONAKEFF)");
		}
		const uint32 enabled = (old & SimDwc2P4Bit::EpEpena) | (value & SimDwc2P4Bit::EpEpena);
		const uint32 pending = (old & SimDwc2P4Bit::EpEpdis) | (disableRequested ? SimDwc2P4Bit::EpEpdis : 0);
		const uint32 plain = value & (SimDwc2P4Bit::EpStableMask & ~(SimDwc2P4Bit::EpEpdis | SimDwc2P4Bit::EpEpena));
		if (!isOut && (old & SimDwc2P4Bit::EpEpena) == 0 && (value & SimDwc2P4Bit::EpEpena) != 0) {
			inZlpArm[endpoint] = (registers[(offset + SimDwc2P4Register::Tsiz - SimDwc2P4Register::Ctl) / 4] & SimDwc2P4Bit::TsizXfrsizMask) == 0;
		}

		// The arm of an endpoint is logged with its DMA buffer and transfer size, for the cache-order checks of the buffer DMA tests.
		if ((old & SimDwc2P4Bit::EpEpena) == 0 && (value & SimDwc2P4Bit::EpEpena) != 0) {
			const uint32 base = isOut ? SimDwc2P4Register::OutBase : SimDwc2P4Register::InBase;
			const uint32 dmaAddress = registers[(base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Dma) / 4];
			const uint32 xfrsiz = registers[(base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Tsiz) / 4] & SimDwc2P4Bit::TsizXfrsizMask;
			const SimDwc2P4CacheEventKind kind = isOut ? SimDwc2P4CacheEventKind::ArmOut : SimDwc2P4CacheEventKind::ArmIn;
			cacheEvents.push_back(SimDwc2P4CacheEvent{ kind, reinterpret_cast<uintptr_t>(Lookup(dmaAddress)), xfrsiz, endpoint });
		}
		stored = plain | enabled | pending | (stored & SimDwc2P4Bit::EpNaksts);
	}


	// The disable completes at the endpoint's next token: EPENA and EPDIS clear and the EPDISD flag is raised. The token gets no answer.
	void CompleteDisable(uint32 endpoint, bool isOut) {
		const uint32 base = isOut ? SimDwc2P4Register::OutBase : SimDwc2P4Register::InBase;
		const uint32 ctlOffset = base + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Ctl;
		registers[ctlOffset / 4] &= ~(SimDwc2P4Bit::EpEpena | SimDwc2P4Bit::EpEpdis);
		registers[(ctlOffset + SimDwc2P4Register::Int - SimDwc2P4Register::Ctl) / 4] |= SimDwc2P4Bit::IntEpdisd;
	}


	uint32 TxFreeWords(uint32 index) const {
		return txDepth[index] - static_cast<uint32>(txWords[index].size());
	}


	bool InEffective(uint32 endpoint) const {
		const uint32 intOffset = SimDwc2P4Register::InBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Int;
		uint32 mask = registers[SimDwc2P4Register::Diepmsk / 4];
		if ((registers[SimDwc2P4Register::Diepempmsk / 4] >> endpoint) & 1U) {
			mask |= SimDwc2P4Bit::IntTxfe;
		}
		return (registers[intOffset / 4] & mask) != 0;
	}


	bool OutEffective(uint32 endpoint) const {
		const uint32 intOffset = SimDwc2P4Register::OutBase + endpoint * SimDwc2P4Register::EndpointStride + SimDwc2P4Register::Int;
		return (registers[intOffset / 4] & registers[SimDwc2P4Register::Doepmsk / 4]) != 0;
	}


	// DAINT: bit n for an IN endpoint with an interrupt its mask lets through, bit 16 + n for an OUT endpoint.
	uint32 DaintValue() const {
		uint32 value = 0;
		for (uint32 n = 0; n < EndpointCount; n++) {
			if (InEffective(n)) {
				value |= 1U << n;
			}
			if (OutEffective(n)) {
				value |= 1U << (16 + n);
			}
		}
		return value;
	}


	uint32 GintstsValue() const {
		uint32 value = registers[SimDwc2P4Register::Gintsts / 4];
		if (!DeviceModeNow()) {
			value |= SimDwc2P4Bit::GintstsCmod;
		}
		if (!rx.empty()) {
			value |= SimDwc2P4Bit::GintstsRxflvl;
		}
		const uint32 daint = DaintValue();
		const uint32 mask = registers[SimDwc2P4Register::Daintmsk / 4];
		if (daint & mask & 0xFFFFU) {
			value |= SimDwc2P4Bit::GintstsIepint;
		}
		if (daint & mask & 0xFFFF0000U) {
			value |= SimDwc2P4Bit::GintstsOepint;
		}
		return value;
	}


	// The register value with the derived bits and the read side effects left out.
	uint32 Compute(uint32 offset) const {
		if (offset == SimDwc2P4Register::Grstctl) {
			return (ahbIdle ? SimDwc2P4Bit::GrstctlAhbidl : 0U) | (resetPending ? SimDwc2P4Bit::GrstctlCsrst : 0U) | PendingFlushBits();
		}
		if (offset == SimDwc2P4Register::Gintsts) {
			return GintstsValue();
		}
		if (offset == SimDwc2P4Register::Grxstsr || offset == SimDwc2P4Register::Grxstsp) {
			return rx.empty() ? 0U : StatusWord(rx.front());
		}
		if (offset == SimDwc2P4Register::Daint) {
			return DaintValue();
		}
		if (offset == SimDwc2P4Register::Dsts) {
			const uint32 speed = registers[offset / 4] & SimDwc2P4Bit::DstsEnumspdMask;
			return (suspended ? SimDwc2P4Bit::DstsSuspsts : 0U) | speed | (frame << SimDwc2P4Bit::DstsFnsofShift);
		}
		if (offset == SimDwc2P4Register::Hnptxsts) {
			return TxFreeWords(0) & 0xFFFFU;
		}
		if (offset >= SimDwc2P4Register::InBase && offset < SimDwc2P4Register::InBase + EndpointCount * SimDwc2P4Register::EndpointStride) {
			const uint32 field = (offset - SimDwc2P4Register::InBase) % SimDwc2P4Register::EndpointStride;
			if (field == SimDwc2P4Register::Txfsts) {
				return TxFreeWords((offset - SimDwc2P4Register::InBase) / SimDwc2P4Register::EndpointStride) & 0xFFFFU;
			}
		}
		return registers[offset / 4];
	}
};
