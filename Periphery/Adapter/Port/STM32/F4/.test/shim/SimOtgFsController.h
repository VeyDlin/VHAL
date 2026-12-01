#pragma once
// Software model of the STM32F4 USB OTG FS core (DWC2, RM0383 Rev 4, USB OTG FS chapter, section 22) for the host tests on the PC.
// The port reaches the model through the register and FIFO hooks of SimOtgFsAdapter.h, so every access is checked against the
// rules the core follows. A test drives the host side by hand (bus reset, SETUP, IN and OUT tokens, suspend, resume, SOF), and
// reads the registers with Peek(), which has no side effects.
//
// The model keeps the register file as the software sees it, with the rules of the RM applied on each access. A rule the port
// breaks is counted in errorCount, and the first message is kept in firstError. A test checks that the count is zero at its end.
//
// Time is the tick of the F4 host tests (SimTick.h): each register read advances it by one millisecond, so a wait loop in the
// port ends by its timeout. The device mode takes effect 25 ms after the FDMOD write, and the remote wake-up window is
// measured on the same tick.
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
enum class SimOtgHandshake : uint8 {
	None,
	Ack,
	Nak,
	Stall
};


// Offsets from the peripheral base (0x50000000), as in the CMSIS header stm32f411xe.h.
struct SimOtgFsRegister {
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
	static constexpr uint32 Gccfg = 0x038;
	static constexpr uint32 Dieptxf1 = 0x104;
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
};


// Bit positions of the registers the model reads or writes.
struct SimOtgFsBit {
	static constexpr uint32 GahbcfgGint = 1U << 0;
	static constexpr uint32 GusbcfgFhmod = 1U << 29;
	static constexpr uint32 GusbcfgFdmod = 1U << 30;
	static constexpr uint32 GusbcfgPhysel = 1U << 6;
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
	static constexpr uint32 TsizXfrsizMask = 0x7FFFFU;
	static constexpr uint32 TsizPktcntShift = 19;
	static constexpr uint32 TsizPktcntMask = 0x3FFU;
	static constexpr uint32 TsizStupcntShift = 29;
	static constexpr uint32 TsizStupcntMask = 0x3U;
	static constexpr uint32 Dieptxf0DepthShift = 16;
	static constexpr uint32 Dieptxf0StartMask = 0xFFFFU;
};


// The packet status values of GRXSTSP (PKTSTS, RM 22.16.2 GRXSTSP).
struct SimOtgFsPktsts {
	static constexpr uint32 GlobalOutNak = 0x1;
	static constexpr uint32 OutData = 0x2;
	static constexpr uint32 OutComplete = 0x3;
	static constexpr uint32 SetupComplete = 0x4;
	static constexpr uint32 SetupData = 0x6;
};


// One entry of the receive FIFO: its status and, for a data entry, its bytes.
struct SimOtgRxEntry {
	uint32 pktsts = 0;
	uint32 endpoint = 0;
	uint32 byteCount = 0;
	std::vector<uint8> data;
	std::size_t readOffset = 0;
};


// Software model of the OTG FS core. One instance serves the port through SimOtgFsFamily (SimOtgFsAdapter.h). Current() is the
// instance the hooks reach; Reset() returns it to the state after a power-up.
class SimOtgFsController {
public:
	static constexpr uintptr_t RegisterBase = 0x50000000;
	static constexpr uint32 FifoCount = 4;
	static constexpr uint32 EndpointCount = 4;
	static constexpr uint32 DedicatedFifoWords = 320;
	static constexpr uint32 DeviceModeDelayMs = 25;
	static constexpr uint32 ResetPolls = 2;
	static constexpr uint32 RemoteWakeupMinMs = 1;
	static constexpr uint32 RemoteWakeupMaxMs = 15;
	static constexpr uint32 RemoteWakeupEarlyMs = 5;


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


	static SimOtgFsController& Current() {
		static SimOtgFsController controller;
		return controller;
	}


	void Reset() {
		std::memset(registers, 0, sizeof(registers));
		errorCount = 0;
		firstError = nullptr;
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
		reading = SimOtgRxEntry{};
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
		if (offset == SimOtgFsRegister::Grstctl) {
			return ReadGrstctl();
		}
		if (offset == SimOtgFsRegister::Grxstsp) {
			return PopStatus();
		}
		return Compute(offset);
	}


	void WriteRegister(uint32 offset, uint32 value) {
		StepClock();
		CheckDeviceAccess(offset);
		// A one-shot hook at the write of DCTL: a test runs an interrupt here to model it arriving inside a read-modify-write.
		if (offset == SimOtgFsRegister::Dctl && beforeDctlWrite != nullptr) {
			void (*hook)() = beforeDctlWrite;
			beforeDctlWrite = nullptr;
			hook();
		}
		if (offset == SimOtgFsRegister::Grstctl) {
			WriteGrstctl(value);
			return;
		}
		if (offset == SimOtgFsRegister::Gintsts) {
			// RM0383 GINTSTS: GONAKEFF is cleared by CGONAK (DCTL), not by a write to this register (sections 22.16.2 and 22.17).
			const uint32 readOnly = SimOtgFsBit::GintstsCmod | SimOtgFsBit::GintstsRxflvl | SimOtgFsBit::GintstsIepint | SimOtgFsBit::GintstsOepint | SimOtgFsBit::GintstsGonakeff;
			registers[offset / 4] &= ~(value & ~readOnly);
			return;
		}
		if (offset == SimOtgFsRegister::Gusbcfg) {
			WriteGusbcfg(value);
			return;
		}
		if (offset == SimOtgFsRegister::Dctl) {
			WriteDctl(value);
			return;
		}
		if (offset == SimOtgFsRegister::Dieptxf0) {
			WriteTxfifoRegister(0, value);
			return;
		}
		if (offset >= SimOtgFsRegister::Dieptxf1 && offset < SimOtgFsRegister::Dieptxf1 + 4 * (FifoCount - 1)) {
			WriteTxfifoRegister((offset - SimOtgFsRegister::Dieptxf1) / 4 + 1, value);
			return;
		}
		if (offset >= SimOtgFsRegister::InBase && offset < SimOtgFsRegister::InBase + EndpointCount * SimOtgFsRegister::EndpointStride) {
			WriteInEndpoint(offset, value);
			return;
		}
		if (offset >= SimOtgFsRegister::OutBase && offset < SimOtgFsRegister::OutBase + EndpointCount * SimOtgFsRegister::EndpointStride) {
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
		const uint32 index = (offset - SimOtgFsRegister::FifoBase) / SimOtgFsRegister::FifoStride;
		if (index >= FifoCount) {
			Fail("the port wrote a FIFO that the core does not have");
			return;
		}

		// RM0383, "Generic non-periodic IN data transfers": the core delimits the FIFO packets by the DIEPTSIZ in force, so the transfer
		// is armed (DIEPTSIZ, then DIEPCTL with CNAK and EPENA) before its data is written, and the data is no more than it counts.
		const uint32 ctl = SimOtgFsRegister::InBase + index * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		if ((registers[ctl / 4] & SimOtgFsBit::EpEpena) == 0) {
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
		if ((registers[SimOtgFsRegister::Dctl / 4] & SimOtgFsBit::DctlGonsts) == 0) {
			return;
		}

		gonakEffective = true;
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsGonakeff;
		// RM0383, GRXSTSP: the core pushes a "global OUT NAK" status (PKTSTS 0001) when the NAK takes effect. The port pops it.
		SimOtgRxEntry status;
		status.pktsts = SimOtgFsPktsts::GlobalOutNak;
		PushRx(status);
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


	void HostBusReset() {
		matchedAddress = 0;
		hostAddress = 0;
		registers[SimOtgFsRegister::Dcfg / 4] &= ~SimOtgFsBit::DcfgDad;
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsUsbrst;
		suspended = false;
		rwusigActive = false;
	}


	void HostEnumerationDone(uint32 speed) {
		registers[SimOtgFsRegister::Dsts / 4] = (registers[SimOtgFsRegister::Dsts / 4] & ~SimOtgFsBit::DstsEnumspdMask) | ((speed << 1) & SimOtgFsBit::DstsEnumspdMask);
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsEnumdne;
	}


	void HostSuspend() {
		if (suspended) {
			return;
		}
		suspended = true;
		suspendTick = System::GetTick32();
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsUsbsusp;
	}


	void HostResume() {
		suspended = false;
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsWkupint;
	}


	// Returns false, and does nothing, while the bus is suspended: the core raises no start of frame then.
	bool HostSof() {
		if (suspended) {
			return false;
		}
		frame = (frame + 1) & 0x3FFF;
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsSof;
		return true;
	}


	// Sends a start of frame with the given number, for a test that needs a chosen frame where HostSof() counts on. The frame field
	// keeps its 14 bits, and the SOF flag is raised as HostSof() raises it.
	void HostStartOfFrame(uint32 number) {
		frame = number & 0x3FFF;
		registers[SimOtgFsRegister::Gintsts / 4] |= SimOtgFsBit::GintstsSof;
	}


	bool IsSuspended() const {
		return suspended;
	}


	uint32 FrameNumber() const {
		return frame;
	}


	// A SETUP token with its eight bytes. The core accepts it only while endpoint 0 OUT is enabled.
	SimOtgHandshake HostSetup(std::span<const uint8, 8> setup) {
		if (hostAddress != matchedAddress || (registers[SimOtgFsRegister::Dctl / 4] & SimOtgFsBit::DctlSdis) != 0) {
			return SimOtgHandshake::None;
		}

		// RM0383, "Control OUT" (RM 44545): a SETUP is received irrespective of EPENA and NAK. The count it uses is DOEPTSIZ0's STUPCNT.
		uint32& tsiz = registers[(SimOtgFsRegister::OutBase + SimOtgFsRegister::Tsiz) / 4];
		const uint32 stupcnt = (tsiz >> SimOtgFsBit::TsizStupcntShift) & SimOtgFsBit::TsizStupcntMask;
		if (stupcnt == 0) {
			registers[(SimOtgFsRegister::OutBase + SimOtgFsRegister::Int) / 4] |= SimOtgFsBit::IntB2bstup;
		}
		else {
			tsiz = (tsiz & ~(SimOtgFsBit::TsizStupcntMask << SimOtgFsBit::TsizStupcntShift)) | ((stupcnt - 1) << SimOtgFsBit::TsizStupcntShift);
		}
		SimOtgRxEntry data;
		data.pktsts = SimOtgFsPktsts::SetupData;
		data.byteCount = 8;
		data.data.assign(setup.begin(), setup.end());
		PushRx(data);
		SimOtgRxEntry done;
		done.pktsts = SimOtgFsPktsts::SetupComplete;
		PushRx(done);
		// RM0090 (Rev 22), "Internal data flow": "The core internally sets the IN NAK and OUT NAK bits for the control IN/OUT endpoints
		// on which the SETUP packet was received." Both directions of endpoint 0 hold NAK until the port arms a transfer (CNAK).
		registers[(SimOtgFsRegister::OutBase + SimOtgFsRegister::Ctl) / 4] |= SimOtgFsBit::EpNaksts;
		registers[(SimOtgFsRegister::InBase + SimOtgFsRegister::Ctl) / 4] |= SimOtgFsBit::EpNaksts;
		registers[(SimOtgFsRegister::OutBase + SimOtgFsRegister::Int) / 4] |= SimOtgFsBit::IntStup;
		return SimOtgHandshake::Ack;
	}


	// An IN token on endpoint endpoint. The bytes the core sends are appended to hostReceived[endpoint].
	SimOtgHandshake HostIn(uint32 endpoint) {
		if (hostAddress != matchedAddress || (registers[SimOtgFsRegister::Dctl / 4] & SimOtgFsBit::DctlSdis) != 0) {
			return SimOtgHandshake::None;
		}

		const uint32 ctlOffset = SimOtgFsRegister::InBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		uint32& control = registers[ctlOffset / 4];
		if (!(control & SimOtgFsBit::EpUsbaep)) {
			return SimOtgHandshake::None;
		}
		if ((control & SimOtgFsBit::EpEpdis) && (control & SimOtgFsBit::EpEpena)) {
			CompleteDisable(endpoint, false);
			return SimOtgHandshake::None;
		}
		if (control & SimOtgFsBit::EpStall) {
			return SimOtgHandshake::Stall;
		}
		if (!(control & SimOtgFsBit::EpEpena)) {
			return SimOtgHandshake::None;
		}
		if (control & SimOtgFsBit::EpNaksts) {
			return SimOtgHandshake::Nak;
		}
		uint32& tsiz = registers[(ctlOffset + SimOtgFsRegister::Tsiz - SimOtgFsRegister::Ctl) / 4];
		uint32 xfrsiz = tsiz & SimOtgFsBit::TsizXfrsizMask;
		uint32 packets = (tsiz >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask;
		if (packets == 0) {
			return SimOtgHandshake::Nak;
		}
		// The core sends a zero-length packet only from an arm whose transfer size was 0 when the endpoint was enabled (RM0383, IN data
		// transfers). A count of data packets that has run out of data sends nothing, so the data is never followed by a packet of no
		// data: the port arms that packet on its own (observed on an STM32F411: the CDC function stayed busy).
		if (xfrsiz == 0 && !inZlpArm[endpoint]) {
			Fail("an IN token asked for a zero-length packet from a count that holds no data (the zero-length packet is armed on its own)");
			return SimOtgHandshake::Nak;
		}

		const uint32 maxPacket = MaxPacketOf(control, endpoint);
		const uint32 length = xfrsiz < maxPacket ? xfrsiz : maxPacket;
		const uint32 words = (length + 3) / 4;
		std::deque<uint32>& fifo = txWords[endpoint];
		if (fifo.size() < words) {
			Fail("an IN token read the TX FIFO short of the packet");
			return SimOtgHandshake::Nak;
		}
		for (uint32 i = 0; i < length; i++) {
			const uint32 word = fifo[i / 4];
			hostReceived[endpoint].push_back(static_cast<uint8>(word >> (8 * (i % 4))));
		}
		fifo.erase(fifo.begin(), fifo.begin() + words);
		xfrsiz -= length;
		packets--;
		tsiz = xfrsiz | (packets << SimOtgFsBit::TsizPktcntShift);
		toggle[endpoint] ^= 1;
		if (packets == 0) {
			control &= ~SimOtgFsBit::EpEpena;
			registers[(SimOtgFsRegister::InBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int) / 4] |= SimOtgFsBit::IntXfrc;
			// RM0383, "Endpoint initialization on SetAddress command": the core answers at the address in DCFG.DAD as it is when the
			// SET_ADDRESS status stage (a zero-length IN on endpoint 0) completes. A later write of DCFG.DAD is not applied until the
			// next status stage. The model latches at every zero-length IN on endpoint 0, not only at a SET_ADDRESS status, which the core
			// cannot tell apart: the latch changes the address only when DCFG.DAD differs from it, and the port writes DCFG.DAD only for
			// SET_ADDRESS, so both readings give the same address for every sequence the port produces.
			if (endpoint == 0 && length == 0) {
				matchedAddress = (registers[SimOtgFsRegister::Dcfg / 4] & SimOtgFsBit::DcfgDad) >> 4;
			}
		}
		else if (fifo.size() * 4 < xfrsiz) {
			registers[(SimOtgFsRegister::InBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int) / 4] |= SimOtgFsBit::IntTxfe;
		}
		return SimOtgHandshake::Ack;
	}


	// An OUT token on endpoint endpoint carrying data. The packet is stored in the receive FIFO when the endpoint accepts it.
	SimOtgHandshake HostOut(uint32 endpoint, std::span<const uint8> data) {
		if (hostAddress != matchedAddress || (registers[SimOtgFsRegister::Dctl / 4] & SimOtgFsBit::DctlSdis) != 0) {
			return SimOtgHandshake::None;
		}

		const uint32 ctlOffset = SimOtgFsRegister::OutBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		uint32& control = registers[ctlOffset / 4];
		if (!(control & SimOtgFsBit::EpUsbaep)) {
			return SimOtgHandshake::None;
		}
		if ((control & SimOtgFsBit::EpEpdis) && (control & SimOtgFsBit::EpEpena)) {
			CompleteDisable(endpoint, true);
			return SimOtgHandshake::None;
		}
		if (control & SimOtgFsBit::EpStall) {
			return SimOtgHandshake::Stall;
		}
		if (!(control & SimOtgFsBit::EpEpena) || (control & SimOtgFsBit::EpNaksts) || gonakEffective) {
			return SimOtgHandshake::Nak;
		}
		uint32& tsiz = registers[(ctlOffset + SimOtgFsRegister::Tsiz - SimOtgFsRegister::Ctl) / 4];
		uint32 xfrsiz = tsiz & SimOtgFsBit::TsizXfrsizMask;
		uint32 packets = (tsiz >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask;
		if (packets == 0) {
			return SimOtgHandshake::Nak;
		}
		const uint32 maxPacket = MaxPacketOf(control, endpoint);
		if (data.size() > maxPacket) {
			Fail("an OUT packet is longer than the endpoint's maximum packet size");
			return SimOtgHandshake::Nak;
		}
		if (RxWordsUsed() + 1 + (data.size() + 3) / 4 > RxFifoWords()) {
			Fail("the receive FIFO overflowed");
			return SimOtgHandshake::Nak;
		}
		SimOtgRxEntry packet;
		packet.pktsts = SimOtgFsPktsts::OutData;
		packet.endpoint = endpoint;
		packet.byteCount = static_cast<uint32>(data.size());
		packet.data.assign(data.begin(), data.end());
		PushRx(packet);
		const uint32 length = static_cast<uint32>(data.size());
		xfrsiz = xfrsiz > length ? xfrsiz - length : 0;
		packets--;
		tsiz = xfrsiz | (packets << SimOtgFsBit::TsizPktcntShift);
		outToggle[endpoint] ^= 1;
		if (packets == 0 || length < maxPacket) {
			SimOtgRxEntry done;
			done.pktsts = SimOtgFsPktsts::OutComplete;
			done.endpoint = endpoint;
			PushRx(done);
			control &= ~SimOtgFsBit::EpEpena;
			registers[(SimOtgFsRegister::OutBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int) / 4] |= SimOtgFsBit::IntXfrc;
		}
		return SimOtgHandshake::Ack;
	}


	// The interrupt line: the global interrupt is enabled and a flag is set that its mask lets through.
	bool InterruptPending() const {
		if (simCriticalDepth > 0) {
			return false;
		}

		return (registers[SimOtgFsRegister::Gahbcfg / 4] & SimOtgFsBit::GahbcfgGint) != 0 && (GintstsValue() & registers[SimOtgFsRegister::Gintmsk / 4]) != 0;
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
			bits |= SimOtgFsBit::GrstctlRxfflsh;
		}

		if (txFlushPending && !Ticks::Elapsed(System::GetTick32(), txFlushStart, flushDelayMs)) {
			bits |= SimOtgFsBit::GrstctlTxfflsh;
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
	std::deque<SimOtgRxEntry> rx;
	SimOtgRxEntry reading;
	bool hasReading = false;
	std::array<uint32, FifoCount> txStart = {};
	std::array<uint32, FifoCount> txDepth = {};
	std::array<std::deque<uint32>, FifoCount> txWords;
	std::array<uint32, FifoCount> toggle = {};
	std::array<uint32, EndpointCount> outToggle = {};


	// The FIFO words the armed IN transfer of an endpoint still needs: each packet its DIEPTSIZ counts takes the words of its bytes, so
	// the transfer size and the packet count of the arm decide the total.
	uint32 ArmedWords(uint32 endpoint) const {
		const uint32 ctl = SimOtgFsRegister::InBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		const uint32 tsiz = registers[(ctl + SimOtgFsRegister::Tsiz - SimOtgFsRegister::Ctl) / 4];
		uint32 left = tsiz & SimOtgFsBit::TsizXfrsizMask;
		const uint32 packets = (tsiz >> SimOtgFsBit::TsizPktcntShift) & SimOtgFsBit::TsizPktcntMask;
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
		const uint32 field = control & SimOtgFsBit::EpMpsizMask;
		if (endpoint != 0) {
			return field;
		}

		return 64U >> (field & 0x3U);
	}


	bool DeviceModeNow() const {
		if ((registers[SimOtgFsRegister::Gusbcfg / 4] & SimOtgFsBit::GusbcfgFdmod) == 0) {
			return false;
		}
		return Ticks::Elapsed(System::GetTick32(), forceDeviceTick, DeviceModeDelayMs);
	}


	void CheckDeviceAccess(uint32 offset) {
		if (offset >= SimOtgFsRegister::Dcfg && offset < SimOtgFsRegister::FifoBase && !DeviceModeNow()) {
			Fail("a device register was accessed before the device mode took effect (25 ms after FDMOD)");
		}
	}


	uint32 RxFifoWords() const {
		return registers[SimOtgFsRegister::Grxfsiz / 4] & 0xFFFFU;
	}


	uint32 RxWordsUsed() const {
		uint32 words = 0;
		for (const SimOtgRxEntry& entry : rx) {
			words += 1 + static_cast<uint32>((entry.data.size() + 3) / 4);
		}
		if (hasReading) {
			words += 1 + static_cast<uint32>((reading.data.size() - reading.readOffset + 3) / 4);
		}
		return words;
	}


	void PushRx(const SimOtgRxEntry& entry) {
		if (RxWordsUsed() + 1 + (entry.data.size() + 3) / 4 > RxFifoWords()) {
			Fail("the receive FIFO overflowed");
			return;
		}
		rx.push_back(entry);
	}


	static uint32 StatusWord(const SimOtgRxEntry& entry) {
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
		if (reading.pktsts == SimOtgFsPktsts::SetupComplete) {
			registers[(SimOtgFsRegister::OutBase + SimOtgFsRegister::Ctl) / 4] &= ~SimOtgFsBit::EpEpena;
		}
		return StatusWord(reading);
	}


	void WriteGrstctl(uint32 value) {
		if (value & SimOtgFsBit::GrstctlCsrst) {
			resetPending = true;
			resetPolls = ResetPolls;
			resetStart = System::GetTick32();
			ahbIdle = false;
			return;
		}
		if (value & SimOtgFsBit::GrstctlRxfflsh) {
			rx.clear();
			hasReading = false;
			rxFlushPending = flushDelayMs > 0;
			rxFlushStart = System::GetTick32();
		}
		if (value & SimOtgFsBit::GrstctlTxfflsh) {
			txFlushPending = flushDelayMs > 0;
			txFlushStart = System::GetTick32();
			const uint32 number = (value >> 6) & 0x1FU;
			// RM0383, TXFFLSH: a TX FIFO is flushed once its endpoint is disabled (the transfer-stop sequence flushes after EPDISD, sections
			// 22.17 and 22.16.4), so a flush while the endpoint is enabled is a rule error.
			for (uint32 n = 0; n < EndpointCount; n++) {
				const uint32 ctl = SimOtgFsRegister::InBase + n * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
				if ((number == 0x10 || number == n) && (registers[ctl / 4] & SimOtgFsBit::EpEpena) != 0) {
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

				return SimOtgFsBit::GrstctlCsrst;
			}

			resetPending = false;
			ahbIdle = !ahbIdleStuck;
		}
		return (ahbIdle ? SimOtgFsBit::GrstctlAhbidl : 0U) | PendingFlushBits();
	}


	void WriteGusbcfg(uint32 value) {
		const bool wasForced = (registers[SimOtgFsRegister::Gusbcfg / 4] & SimOtgFsBit::GusbcfgFdmod) != 0;
		if ((value & SimOtgFsBit::GusbcfgFdmod) && !wasForced) {
			forceDeviceTick = System::GetTick32();
		}
		registers[SimOtgFsRegister::Gusbcfg / 4] = value | SimOtgFsBit::GusbcfgPhysel;
	}


	void WriteDctl(uint32 value) {
		// RM0383, DCTL.SGONAK: the request is pending until the core makes the NAK effective (HostGlobalNakEffective()). OUT packets are
		// still accepted until then (RM0383, "Global OUT NAK"), and the effective flag is GINTSTS.GONAKEFF.
		if (value & SimOtgFsBit::DctlSgonak) {
			// RM0383, DCTL.SGONAK (sections 22.16.4 and 22.17): the application checks GONAKEFF before it sets the bit, so a second
			// request while the global NAK is pending or effective is not written.
			if (registers[SimOtgFsRegister::Dctl / 4] & SimOtgFsBit::DctlGonsts) {
				Fail("SGONAK was written while the global OUT NAK was already pending or effective");
			}

			registers[SimOtgFsRegister::Dctl / 4] |= SimOtgFsBit::DctlGonsts;
		}
		if (value & SimOtgFsBit::DctlCgonak) {
			registers[SimOtgFsRegister::Dctl / 4] &= ~SimOtgFsBit::DctlGonsts;
			registers[SimOtgFsRegister::Gintsts / 4] &= ~SimOtgFsBit::GintstsGonakeff;
			gonakEffective = false;
		}
		const bool rwusig = (value & SimOtgFsBit::DctlRwusig) != 0;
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
		const uint32 stored = value & (SimOtgFsBit::DctlSdis | SimOtgFsBit::DctlRwusig);
		registers[SimOtgFsRegister::Dctl / 4] = (registers[SimOtgFsRegister::Dctl / 4] & ~(SimOtgFsBit::DctlSdis | SimOtgFsBit::DctlRwusig)) | stored;
	}


	void WriteTxfifoRegister(uint32 index, uint32 value) {
		const uint32 start = value & SimOtgFsBit::Dieptxf0StartMask;
		const uint32 depth = value >> SimOtgFsBit::Dieptxf0DepthShift;
		if (index > 0 && (registers[(SimOtgFsRegister::InBase + index * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl) / 4] & SimOtgFsBit::EpEpena)) {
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
			registers[SimOtgFsRegister::Dieptxf0 / 4] = value;
		}
		else {
			registers[(SimOtgFsRegister::Dieptxf1 + (index - 1) * 4) / 4] = value;
		}
	}


	void WriteInEndpoint(uint32 offset, uint32 value) {
		WriteEndpoint(offset, value, false);
	}


	void WriteOutEndpoint(uint32 offset, uint32 value) {
		WriteEndpoint(offset, value, true);
	}


	void WriteEndpoint(uint32 offset, uint32 value, bool isOut) {
		const uint32 base = isOut ? SimOtgFsRegister::OutBase : SimOtgFsRegister::InBase;
		const uint32 endpoint = (offset - base) / SimOtgFsRegister::EndpointStride;
		const uint32 field = (offset - base) % SimOtgFsRegister::EndpointStride;
		uint32& stored = registers[offset / 4];
		if (field == SimOtgFsRegister::Ctl) {
			WriteControl(endpoint, isOut, value);
			return;
		}
		if (field == SimOtgFsRegister::Int) {
			stored &= ~value;
			return;
		}
		if (field == SimOtgFsRegister::Tsiz) {
			const uint32 ctlOffset = base + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
			if (registers[ctlOffset / 4] & SimOtgFsBit::EpEpena) {
				Fail(isOut ? "the transfer size was written while the OUT endpoint was enabled" : "the transfer size was written while the IN endpoint was enabled");
			}
		}
		stored = value;
	}


	// The control register. SNAK and CNAK set and clear the NAK status, SD0PID resets the toggle, and EPENA only sets (it is cleared by
	// the completion or the disable). EPDIS is accepted only with EPENA set, and an OUT disable needs the global OUT NAK (RM 22.17).
	void WriteControl(uint32 endpoint, bool isOut, uint32 value) {
		const uint32 offset = (isOut ? SimOtgFsRegister::OutBase : SimOtgFsRegister::InBase) + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		uint32& stored = registers[offset / 4];
		const uint32 old = stored;
		if (value & SimOtgFsBit::EpSd0pid) {
			if (isOut) {
				outToggle[endpoint] = 0;
			}
			else {
				toggle[endpoint] = 0;
			}
		}
		if (value & SimOtgFsBit::EpSnak) {
			stored |= SimOtgFsBit::EpNaksts;
		}
		if (value & SimOtgFsBit::EpCnak) {
			stored &= ~SimOtgFsBit::EpNaksts;
		}
		bool disableRequested = (value & SimOtgFsBit::EpEpdis) != 0;
		if (disableRequested && (old & SimOtgFsBit::EpEpena) == 0) {
			Fail("EPDIS was written with the endpoint not enabled");
			disableRequested = false;
		}
		if (disableRequested && isOut && !gonakEffective) {
			Fail("an OUT endpoint was disabled before the global OUT NAK was effective (GONAKEFF)");
		}
		const uint32 enabled = (old & SimOtgFsBit::EpEpena) | (value & SimOtgFsBit::EpEpena);
		const uint32 pending = (old & SimOtgFsBit::EpEpdis) | (disableRequested ? SimOtgFsBit::EpEpdis : 0);
		const uint32 plain = value & (SimOtgFsBit::EpStableMask & ~(SimOtgFsBit::EpEpdis | SimOtgFsBit::EpEpena));
		if (!isOut && (old & SimOtgFsBit::EpEpena) == 0 && (value & SimOtgFsBit::EpEpena) != 0) {
			inZlpArm[endpoint] = (registers[(offset + SimOtgFsRegister::Tsiz - SimOtgFsRegister::Ctl) / 4] & SimOtgFsBit::TsizXfrsizMask) == 0;
		}
		stored = plain | enabled | pending | (stored & SimOtgFsBit::EpNaksts);
	}


	// The disable completes at the endpoint's next token: EPENA and EPDIS clear and the EPDISD flag is raised. The token gets no answer.
	void CompleteDisable(uint32 endpoint, bool isOut) {
		const uint32 base = isOut ? SimOtgFsRegister::OutBase : SimOtgFsRegister::InBase;
		const uint32 ctlOffset = base + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Ctl;
		registers[ctlOffset / 4] &= ~(SimOtgFsBit::EpEpena | SimOtgFsBit::EpEpdis);
		registers[(ctlOffset + SimOtgFsRegister::Int - SimOtgFsRegister::Ctl) / 4] |= SimOtgFsBit::IntEpdisd;
	}


	uint32 TxFreeWords(uint32 index) const {
		return txDepth[index] - static_cast<uint32>(txWords[index].size());
	}


	bool InEffective(uint32 endpoint) const {
		const uint32 intOffset = SimOtgFsRegister::InBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int;
		uint32 mask = registers[SimOtgFsRegister::Diepmsk / 4];
		if ((registers[SimOtgFsRegister::Diepempmsk / 4] >> endpoint) & 1U) {
			mask |= SimOtgFsBit::IntTxfe;
		}
		return (registers[intOffset / 4] & mask) != 0;
	}


	bool OutEffective(uint32 endpoint) const {
		const uint32 intOffset = SimOtgFsRegister::OutBase + endpoint * SimOtgFsRegister::EndpointStride + SimOtgFsRegister::Int;
		return (registers[intOffset / 4] & registers[SimOtgFsRegister::Doepmsk / 4]) != 0;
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
		uint32 value = registers[SimOtgFsRegister::Gintsts / 4];
		if (!DeviceModeNow()) {
			value |= SimOtgFsBit::GintstsCmod;
		}
		if (!rx.empty()) {
			value |= SimOtgFsBit::GintstsRxflvl;
		}
		const uint32 daint = DaintValue();
		const uint32 mask = registers[SimOtgFsRegister::Daintmsk / 4];
		if (daint & mask & 0xFFFFU) {
			value |= SimOtgFsBit::GintstsIepint;
		}
		if (daint & mask & 0xFFFF0000U) {
			value |= SimOtgFsBit::GintstsOepint;
		}
		return value;
	}


	// The register value with the derived bits and the read side effects left out.
	uint32 Compute(uint32 offset) const {
		if (offset == SimOtgFsRegister::Grstctl) {
			return (ahbIdle ? SimOtgFsBit::GrstctlAhbidl : 0U) | (resetPending ? SimOtgFsBit::GrstctlCsrst : 0U) | PendingFlushBits();
		}
		if (offset == SimOtgFsRegister::Gintsts) {
			return GintstsValue();
		}
		if (offset == SimOtgFsRegister::Grxstsr || offset == SimOtgFsRegister::Grxstsp) {
			return rx.empty() ? 0U : StatusWord(rx.front());
		}
		if (offset == SimOtgFsRegister::Daint) {
			return DaintValue();
		}
		if (offset == SimOtgFsRegister::Dsts) {
			const uint32 speed = registers[offset / 4] & SimOtgFsBit::DstsEnumspdMask;
			return (suspended ? SimOtgFsBit::DstsSuspsts : 0U) | speed | (frame << SimOtgFsBit::DstsFnsofShift);
		}
		if (offset == SimOtgFsRegister::Hnptxsts) {
			return TxFreeWords(0) & 0xFFFFU;
		}
		if (offset >= SimOtgFsRegister::InBase && offset < SimOtgFsRegister::InBase + EndpointCount * SimOtgFsRegister::EndpointStride) {
			const uint32 field = (offset - SimOtgFsRegister::InBase) % SimOtgFsRegister::EndpointStride;
			if (field == SimOtgFsRegister::Txfsts) {
				return TxFreeWords((offset - SimOtgFsRegister::InBase) / SimOtgFsRegister::EndpointStride) & 0xFFFFU;
			}
		}
		return registers[offset / 4];
	}
};
