#pragma once
#include <Adapter/UsbDeviceAdapter.h>
#include <Adapter/Utilities/UsbTypes.h>
#include <Adapter/Port/STM32/Common/PortBlockSearch.h>
#include <System/System.h>
#include <Utilities/Data/ByteConverter.h>
#include <concepts>
#include <cstdint>
#include <span>


// Register-level driver of the full-speed USB device peripheral "fsdev" on the STM32F103 (RM0008, USB chapter, section 23).
// This file is the F1 copy of Port/STM32/Common/UsbFsdev.h, which serves the G4 and the G0 ports. The F1 owns its copy, so a
// change here does not reach the other families, and a change there does not reach F1. The differences from the G4 code:
//   - there is no BCDR register, so the D+ pull-up is not on the chip. The board's pull-up is a fixed resistor, and
//     Connect() and Disconnect() report notSupported (see the F1 port's wiki page);
//   - the packet memory is 512 bytes on a 32-bit stride;
//   - the USB and the CAN share the 512-byte packet memory and cannot run at the same time (RM0008 section 23.2), so
//     Initialization() refuses with busy while the CAN1 clock is on;
//   - the errata of the part are handled here: ES096 2.12.1 and 2.12.2 (ES0340 2.15.1 and 2.15.2) in HandleSuspend() and
//     the remote wakeup, and ES096 2.12.4 (ES0340 2.15.4) by the clock the BSP gives the bus (see the wiki page).
// A family file derives from UsbFsdev<Family> and supplies the Family policy:
//   PmaBase                address of the packet memory (USB_PMAADDR)
//   PmaSize                bytes of packet memory the buffer table and the buffer addresses can reach (512 on F1)
//   PmaElementStride       bytes between two consecutive 16-bit packet memory elements (4 on F1: the memory is written as
//                          32-bit words, and each halfword is in the low 16 bits of its word)
//   HardwareEndpointCount  endpoint registers of the peripheral (8)
//   IsClockEnabled()       the peripheral clock is on; the registers cannot be read or written otherwise
//   IsSharedSramInUse()    the CAN1 clock is on; the CAN then uses the same packet memory
//
// The register offsets and bit positions are the same on the families that share the block, so they are used from the
// peripheral base directly. Interrupts: IrqHandler() serves the whole controller; the application calls it from the vector
// that the family file names.
//
// Packet memory access: the buffer table and the buffer addresses are byte offsets from PmaBase. A 16-bit element at byte
// offset n is at PmaBase + (n / 2) * PmaElementStride.


// Offsets from the peripheral base, in bytes. The endpoint registers EPnR are 16-bit at 4 * n.
struct UsbFsdevRegister {
	static constexpr uint32 EpBase = 0x00;
	static constexpr uint32 Cntr = 0x40;
	static constexpr uint32 Istr = 0x44;
	static constexpr uint32 Fnr = 0x48;
	static constexpr uint32 Daddr = 0x4C;
	static constexpr uint32 Btable = 0x50;
};


// EPnR. Writing a bit in the CTR group clears it only when the bit is written as 0 (rc_w0). The STAT and DTOG fields are
// toggled by writing 1, so a write must carry the XOR with the current value (see UsbFsdev::EprWrite()). The HAL writes the
// same way: the CTR clear keeps the other CTR bit by writing it as 1 (stm32f1xx_hal_pcd.h, PCD_CLEAR_RX_EP_CTR(), line 697),
// and the STAT and DTOG writes toggle only the bits set in the new value (PCD_SET_EP_TX_STATUS() line 481, PCD_SET_EP_RX_STATUS()
// line 506).
struct UsbFsdevEpr {
	static constexpr uint16 CtrRx = 0x8000;
	static constexpr uint16 DtogRx = 0x4000;
	static constexpr uint16 RxStatus = 0x3000;
	static constexpr uint16 Setup = 0x0800;
	static constexpr uint16 Type = 0x0600;
	static constexpr uint16 Kind = 0x0100;
	static constexpr uint16 CtrTx = 0x0080;
	static constexpr uint16 DtogTx = 0x0040;
	static constexpr uint16 TxStatus = 0x0030;
	static constexpr uint16 Address = 0x000F;
	// The fields a plain write keeps: address, type and kind.
	static constexpr uint16 Stable = static_cast<uint16>(Address | Type | Kind);
	static constexpr uint16 TypeBulk = 0x0000;
	static constexpr uint16 TypeControl = 0x0200;
	static constexpr uint16 TypeIsochronous = 0x0400;
	static constexpr uint16 TypeInterrupt = 0x0600;
	static constexpr uint16 TxDisabled = 0x0000;
	static constexpr uint16 TxStall = 0x0010;
	static constexpr uint16 TxNak = 0x0020;
	static constexpr uint16 TxValid = 0x0030;
	static constexpr uint16 RxDisabled = 0x0000;
	static constexpr uint16 RxStall = 0x1000;
	static constexpr uint16 RxNak = 0x2000;
	static constexpr uint16 RxValid = 0x3000;
};


struct UsbFsdevIstr {
	static constexpr uint16 EpId = 0x000F;
	static constexpr uint16 Dir = 0x0010;
	static constexpr uint16 Esof = 0x0100;
	static constexpr uint16 Sof = 0x0200;
	static constexpr uint16 Reset = 0x0400;
	static constexpr uint16 Susp = 0x0800;
	static constexpr uint16 Wkup = 0x1000;
	static constexpr uint16 Err = 0x2000;
	static constexpr uint16 PmaOvr = 0x4000;
	static constexpr uint16 CorrectTransfer = 0x8000;
};


struct UsbFsdevCntr {
	static constexpr uint16 FRes = 0x0001;
	static constexpr uint16 LpMode = 0x0004;
	static constexpr uint16 FSusp = 0x0008;
	static constexpr uint16 Resume = 0x0010;
	static constexpr uint16 EsofM = 0x0100;
	static constexpr uint16 SofM = 0x0200;
	static constexpr uint16 ResetM = 0x0400;
	static constexpr uint16 SuspM = 0x0800;
	static constexpr uint16 WkupM = 0x1000;
	static constexpr uint16 ErrM = 0x2000;
	static constexpr uint16 PmaOvrM = 0x4000;
	static constexpr uint16 CtrM = 0x8000;
};


struct UsbFsdevDaddr {
	static constexpr uint16 Ef = 0x0080;
	static constexpr uint16 AddressMask = 0x007F;
};


struct UsbFsdevFnr {
	static constexpr uint16 FrameMask = 0x07FF;
};


// Buffer descriptor of one endpoint, eight bytes at Table + 8 * number. The ADDR fields are packet memory byte offsets.
// COUNT_RX also carries the block size of its buffer: BlockSize32 selects 32-byte blocks, and the count of blocks is
// in bits 14..10 (2-byte blocks when BlockSize32 is clear).
struct UsbFsdevBuffer {
	static constexpr uint32 Table = 0;
	static constexpr uint32 EntrySize = 8;
	static constexpr uint32 AddrTx = 0;
	static constexpr uint32 CountTx = 2;
	static constexpr uint32 AddrRx = 4;
	static constexpr uint32 CountRx = 6;
	static constexpr uint16 CountMask = 0x03FF;
	static constexpr uint16 BlockSize32 = 0x8000;
	static constexpr uint16 NumBlockShift = 10;
};


// A family may route the register accesses through its own functions. The host tests do, to model the controller. The STM32
// families do not, and their accesses are 16-bit volatile accesses at the address.
template <typename Family>
concept UsbFsdevRegisterHooks = requires(uintptr_t address, uint16 value) {
	{ Family::ReadRegister(address) } -> std::convertible_to<uint16>;
	Family::WriteRegister(address, value);
};


template <typename Family>
class UsbFsdev : public UsbDeviceAdapter {
public:
	// Software state of one endpoint number. The two directions share the EPnR (type and double-buffer bits), so both are
	// kept here. A double-buffered endpoint serves one direction and uses both buffers of its descriptor: buffer 0 is the
	// ADDR_TX buffer and buffer 1 the ADDR_RX buffer.
	struct EndpointState {
		bool txOpen = false;
		bool rxOpen = false;
		// Two buffers for the direction: a double-buffered bulk endpoint (EP_KIND set), or an isochronous endpoint, which has them
		// without EP_KIND. The STAT copies below serve both.
		bool doubleBuffer = false;
		bool txStalled = false;
		bool rxStalled = false;
		bool txActive = false;
		bool rxActive = false;
		bool txZeroLengthRequested = false;
		bool txZeroLengthQueued = false;
		// Isochronous IN. txDeferred: the packet of StartInTransfer() is not in a buffer yet; the next CTR_TX writes it (see
		// HandleIsoInCompletion()). txCompleting: the completion callback of this endpoint is running, so a call from it arms at once.
		bool txDeferred = false;
		bool txCompleting = false;
		UsbEndpointType type = UsbEndpointType::Bulk;
		uint16 txPacketSize = 0;
		uint16 rxPacketSize = 0;
		// Packet memory blocks: pmaTx is ADDR_TX, pmaRx is ADDR_RX. A size of 0 means the block is not reserved.
		uint16 pmaTx = 0;
		uint16 pmaRx = 0;
		uint16 sizeTx = 0;
		uint16 sizeRx = 0;
		// STAT of each direction as the adapter last left it, in EPnR bit positions. A double-buffered endpoint is toggled from
		// these copies (see KnownEpr()); every EPnR write updates them, so they match the hardware after each write.
		uint16 txStatus = 0;
		uint16 rxStatus = 0;
		// Double-buffered IN. txArmed is the packet in the buffer the hardware sends next, already released to it. txPrefilled is
		// the packet in the other buffer: copied, not yet released, and released by the completion of txArmed. txConfirmed counts
		// the bytes of the packets the host acknowledged, so ClearStall() can restart from the first one it has not acknowledged.
		std::span<const uint8> txArmed;
		std::span<const uint8> txPrefilled;
		bool txHasPrefilled = false;
		std::span<const uint8> txData;
		uint32 txSize = 0;
		uint32 txQueued = 0;
		uint32 txConfirmed = 0;
		std::span<uint8> rxBuffer;
		uint32 rxDone = 0;
		// Double-buffered OUT. A packet that arrived while no transfer was active stays in its buffer, ADDR_RX when rxHeldBuffer1
		// is set, with rxHeldCount bytes, until StartOutTransfer() copies it out.
		bool rxHeld = false;
		bool rxHeldBuffer1 = false;
		uint32 rxHeldCount = 0;
	};


	// Packet memory below the buffer table is not available to buffers. The table has an entry for each endpoint number up to the
	// highest one in use (SetHighestEndpointNumber()), and for every hardware number when that is not set (BufferTableSize()).
	static constexpr uint32 BufferAlignment = 4;
	// The K state of a remote wakeup is 1 to 15 ms (USB 2.0 section 7.1.7.7); the ESOF interrupt ticks every millisecond while it
	// runs. 10 ms sits in the middle of that window, away from both limits, so the host sees a valid resume whatever the exact
	// timer error.
	static constexpr uint8 RemoteWakeupTicks = 10;
	// ES096 2.12.2 (ES0340 2.15.2): the SUSP interrupt is kept off for the first 3 ms of a resume, so the host has its full
	// 3 ms for the first SOF. The ESOF ticks of the resume count these milliseconds.
	static constexpr uint8 SuspendMaskTicks = 3;
	// Polls of ISTR for the RESET flag that FRES raises (ClearPendingResume()). The bound keeps the wait finite.
	static constexpr uint32 ResetFlagPollLimit = 1000;


private:
	uintptr_t registerBase = 0;
	bool initialized = false;
	bool connected = false;
	bool suspended = false;
	bool pendingAddressValid = false;
	uint8 pendingAddress = 0;
	uint8 resumeTicksLeft = 0;
	uint8 suspendMaskTicksLeft = 0;
	// Endpoint numbers the buffer table has an entry for, 0 to endpointNumbers - 1. Set from highestEndpointNumber by Initialization().
	uint8 endpointNumbers = Family::HardwareEndpointCount;
	// The highest endpoint number SetHighestEndpointNumber() asked for. The whole hardware table until the call.
	uint8 highestEndpointNumber = static_cast<uint8>(Family::HardwareEndpointCount - 1);
	EndpointState endpoints[Family::HardwareEndpointCount];


public:
	explicit UsbFsdev(uintptr_t peripheralBase)
		: registerBase(peripheralBase) {
	}


	~UsbFsdev() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The clock is checked first, so a refused call changes nothing. Then the BSP's before-hook runs, which switches the board's D+ pull-up
	// off (the F1 has no pull-up register). The device is detached as Disconnect() does, the USB block is reset through its own RCC bit,
	// and the software state is cleared, so SetParameters() brings the device back. A caller in thread context must mask the USB interrupt
	// (NVIC) around the call, as for Disconnect().
	ResultStatus Deinitialization() override {
		if (!Family::IsClockEnabled()) {
			return ResultStatus::notReady;
		}

		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Disconnect();
		Family::ResetPeripheral();
		initialized = false;
		connected = false;
		suspended = false;
		pendingAddressValid = false;
		resumeTicksLeft = 0;
		suspendMaskTicksLeft = 0;
		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			endpoints[number] = EndpointState();
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// This port has no high-speed PHY, so highSpeed is refused with notSupported. The check runs before the base stores or applies anything.
	virtual ResultStatus SetParameters(Parameters val) override {
		if (val.highSpeed) {
			return ResultStatus::notSupported;
		}

		return UsbDeviceAdapter::SetParameters(val);
	}


	// Sets the highest endpoint number the buffer table covers, eight bytes for each number from 0 up, so the endpoints above it take no table
	// space. The table is sized by the next SetParameters(), which places endpoint 0 above it, so the call does not move buffers already placed.
	// busy while connected, or while an endpoint other than 0 is open, and invalidParameter for a number the hardware does not have. The device core
	// calls it before SetParameters(). OpenEndpoint() refuses a number above the table.
	ResultStatus SetHighestEndpointNumber(uint8 number) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (IsConnected() || AnyEndpointOpen()) {
			return ResultStatus::busy;
		}

		if (number >= Family::HardwareEndpointCount) {
			return ResultStatus::invalidParameter;
		}

		highestEndpointNumber = number;
		return ResultStatus::ok;
	}


	// The F1 has no pull-up register. The board's D+ pull-up is a fixed resistor, so the device is attached from power-up. The
	// call marks the bus connected, and reports notSupported, which the core's Start() takes as success.
	ResultStatus Connect() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		connected = true;
		return ResultStatus::notSupported;
	}


	// The fixed pull-up cannot be removed, so the host keeps seeing the device, and the call reports notSupported. The port does
	// the rest of a detach on its side: transfers in flight are abandoned without events, and IsConnected() turns false, so a
	// Start() after it can set the parameters again. A caller that needs the host to see a detach must remove the resistor.
	// A caller in thread context must mask the USB interrupt (NVIC) around the call: IrqHandler() may change CNTR and the transfer
	// state of the endpoints meanwhile.
	ResultStatus Disconnect() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		connected = false;
		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			EndpointState& ep = endpoints[number];
			if (ep.txOpen && ep.type == UsbEndpointType::Isochronous) {
				ZeroIsoInCounts(static_cast<uint8>(number));
			}

			// The register keeps an armed direction enabled, so the controller would still answer its token. The direction is NAKed here,
			// or kept at STALL when the halt is set, so the abandoned packet is not sent. Isochronous STAT is always VALID, and ZeroIsoInCounts()
			// empties its buffers instead.
			if (ep.type != UsbEndpointType::Isochronous) {
				if (ep.txActive) {
					EprWrite(static_cast<uint8>(number), 0, UsbFsdevEpr::TxStatus, ep.txStalled ? UsbFsdevEpr::TxStall : UsbFsdevEpr::TxNak);
				}

				if (ep.rxActive) {
					EprWrite(static_cast<uint8>(number), 0, UsbFsdevEpr::RxStatus, ep.rxStalled ? UsbFsdevEpr::RxStall : UsbFsdevEpr::RxNak);
				}
			}

			ep.txActive = false;
			ep.txDeferred = false;
			ep.rxActive = false;
		}

		return ResultStatus::notSupported;
	}


	bool IsConnected() const override {
		return connected;
	}


	// The address is applied at the status completion of SET_ADDRESS, in FinishIn() of endpoint 0.
	ResultStatus SetAddress(uint8 address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (address > UsbFsdevDaddr::AddressMask) {
			return ResultStatus::invalidParameter;
		}

		pendingAddress = address;
		pendingAddressValid = true;
		return ResultStatus::ok;
	}


	// The port takes no critical section (UsbDeviceAdapter.h). The core calls this from SET_CONFIGURATION, which runs inside
	// IrqHandler(), so the USB vector cannot preempt it there. A caller in thread context must mask the USB interrupt (NVIC)
	// around the call: IrqHandler() may change EPnR of the same number meanwhile, and the write-back here would restore a
	// stale value.
	ResultStatus OpenEndpoint(const EndpointConfig& config) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::notReady;
		}

		// An address with a reserved bit set is no endpoint (USB 2.0 section 9.6.6).
		if (!UsbEndpoint::IsValid(config.address)) {
			return ResultStatus::invalidParameter;
		}

		uint8 number = UsbEndpoint::Number(config.address);
		bool isIn = UsbEndpoint::IsIn(config.address);
		if (number == 0 || number >= parameters.endpointCount || number >= endpointNumbers) {
			return ResultStatus::invalidParameter;
		}

		if (config.type == UsbEndpointType::Control) {
			return ResultStatus::invalidParameter;
		}

		// doubleBuffer is a bulk option. An isochronous endpoint has its two buffers without it (twoBuffers below), so the flag is refused.
		if (config.doubleBuffer && config.type != UsbEndpointType::Bulk) {
			return ResultStatus::invalidParameter;
		}

		if (!IsValidPacketSize(config.type, config.maxPacketSize)) {
			return ResultStatus::invalidParameter;
		}

		EndpointState& ep = endpoints[number];
		// Two buffers for this direction: a double-buffered bulk endpoint, and every isochronous endpoint. The isochronous endpoint works
		// on the buffer the hardware selects with DTOG and keeps the other one for the next frame (see ArmIsoIn()).
		bool twoBuffers = config.doubleBuffer || config.type == UsbEndpointType::Isochronous;
		bool sameOpen = isIn ? ep.txOpen : ep.rxOpen;
		bool otherOpen = isIn ? ep.rxOpen : ep.txOpen;
		if (sameOpen && (isIn ? ep.txActive : ep.rxActive)) {
			return ResultStatus::busy;
		}

		// The EPnR type bits are shared by both directions of the number, so the other direction must have the same type.
		if (otherOpen && ep.type != config.type) {
			return ResultStatus::invalidParameter;
		}

		// The register cannot hold double buffering beside the other direction. That is a capability the port does not have
		// here, so it is notSupported and the endpoints stay as they were. A single-buffered request beside a double-buffered
		// other direction is a conflict the caller created, so it is invalidParameter.
		if (otherOpen && twoBuffers) {
			return ResultStatus::notSupported;
		}

		if (otherOpen && ep.doubleBuffer) {
			return ResultStatus::invalidParameter;
		}

		uint16 size = isIn ? PmaInBlockSize(config.maxPacketSize) : PmaOutBlockSize(config.maxPacketSize);
		// A double-buffered endpoint holds both blocks, so reopening it in either direction releases both.
		bool replacesTx = isIn || twoBuffers || ep.doubleBuffer;
		bool replacesRx = !isIn || twoBuffers || ep.doubleBuffer;
		uint16 savedSizeTx = ep.sizeTx;
		uint16 savedSizeRx = ep.sizeRx;
		if (replacesTx) {
			ep.sizeTx = 0;
		}

		if (replacesRx) {
			ep.sizeRx = 0;
		}

		uint16 firstBlock = 0;
		uint16 secondBlock = 0;
		bool fits = FindPmaBlock(size, 0, 0, firstBlock);
		if (fits && twoBuffers) {
			fits = FindPmaBlock(size, firstBlock, size, secondBlock);
		}

		if (!fits) {
			ep.sizeTx = savedSizeTx;
			ep.sizeRx = savedSizeRx;
			return ResultStatus::outOfMemory;
		}

		if (twoBuffers) {
			ep.pmaTx = firstBlock;
			ep.sizeTx = size;
			ep.pmaRx = secondBlock;
			ep.sizeRx = size;
		} else if (isIn) {
			ep.pmaTx = firstBlock;
			ep.sizeTx = size;
		} else {
			ep.pmaRx = firstBlock;
			ep.sizeRx = size;
		}

		ep.type = config.type;
		// A reopened direction starts with empty buffers: a prefilled IN packet or a held OUT packet of the old endpoint is dropped.
		if (replacesTx) {
			ep.txHasPrefilled = false;
		}

		if (replacesRx) {
			ep.rxHeld = false;
		}

		// A single-buffered endpoint's STAT is the register itself. Its copies go stale when the hardware ends a transaction that the
		// port has not served yet, so they are refreshed here, before the endpoint turns double-buffered. The toggles below then
		// start from the real STAT.
		if (!ep.doubleBuffer) {
			uint16 epr = ReadEpr(number);
			ep.txStatus = static_cast<uint16>(epr & UsbFsdevEpr::TxStatus);
			ep.rxStatus = static_cast<uint16>(epr & UsbFsdevEpr::RxStatus);
		}

		if (isIn) {
			ep.txOpen = true;
			ep.txPacketSize = config.maxPacketSize;
			ep.txStalled = false;
		} else {
			ep.rxOpen = true;
			ep.rxPacketSize = config.maxPacketSize;
			ep.rxStalled = false;
		}

		// COUNT_RX of an OUT buffer. An IN buffer has no receive count, and its block is only its byte length.
		uint16 receiveCount = isIn ? static_cast<uint16>(0) : EncodeReceiveCount(size);
		if (isIn) {
			WriteBd(number, UsbFsdevBuffer::AddrTx, ep.pmaTx);
			WriteBd(number, UsbFsdevBuffer::CountTx, 0);
		} else if (twoBuffers) {
			WriteBd(number, UsbFsdevBuffer::AddrTx, ep.pmaTx);
			WriteBd(number, UsbFsdevBuffer::CountTx, receiveCount);
		}

		if (twoBuffers) {
			WriteBd(number, UsbFsdevBuffer::AddrRx, ep.pmaRx);
			WriteBd(number, UsbFsdevBuffer::CountRx, isIn ? static_cast<uint16>(0) : receiveCount);
		} else if (!isIn) {
			WriteBd(number, UsbFsdevBuffer::AddrRx, ep.pmaRx);
			WriteBd(number, UsbFsdevBuffer::CountRx, receiveCount);
		}

		uint16 typeBits = TypeBitsOf(config.type);
		// EP_KIND is the bulk double buffer. An isochronous endpoint has its two buffers without it, so the bit stays clear for it.
		uint16 kindBits = config.doubleBuffer ? UsbFsdevEpr::Kind : static_cast<uint16>(0);
		uint16 dtogMask = 0;
		if (twoBuffers) {
			dtogMask = static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx);
		} else if (isIn) {
			dtogMask = UsbFsdevEpr::DtogTx;
		} else {
			dtogMask = UsbFsdevEpr::DtogRx;
		}

		uint16 statMask = isIn ? UsbFsdevEpr::TxStatus : UsbFsdevEpr::RxStatus;
		// The status an open endpoint starts in. Bulk and interrupt start with NAK, which holds the host until the first transfer is armed. An
		// isochronous endpoint has no NAK: its status stays VALID from open, and it answers every token (see ArmIsoIn()).
		uint16 statIdle = 0;
		if (config.type == UsbEndpointType::Isochronous) {
			statIdle = isIn ? UsbFsdevEpr::TxValid : UsbFsdevEpr::RxValid;
		} else {
			statIdle = isIn ? UsbFsdevEpr::TxNak : UsbFsdevEpr::RxNak;
		}

		uint16 stableBits = static_cast<uint16>(number | typeBits | kindBits);
		// The flag is set after the write. The write then takes its STAT from the copies while the endpoint still counts as double-buffered,
		// so a reopen from double to single does not take the masked STAT read of a buffer conflict.
		// The direction's CTR flag is cleared by this write. A flag the controller holds from a token before the close is a completion of the old
		// endpoint, and the interrupt would serve it against the transfer armed now. The other direction keeps its flag, because that one may be
		// a completion the interrupt has not served yet.
		uint16 ctrBit = isIn ? UsbFsdevEpr::CtrTx : UsbFsdevEpr::CtrRx;
		EprWriteStable(number, stableBits, ctrBit, static_cast<uint16>(dtogMask | statMask), statIdle);
		ep.doubleBuffer = twoBuffers;
		return ResultStatus::ok;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint8 number = UsbEndpoint::Number(address);
		if (number == 0) {
			return ResultStatus::invalidParameter;
		}

		if (number >= Family::HardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		EndpointState& ep = endpoints[number];
		bool isIn = UsbEndpoint::IsIn(address);
		if (isIn ? !ep.txOpen : !ep.rxOpen) {
			return ResultStatus::notExist;
		}

		if (isIn) {
			ep.txOpen = false;
			ep.txActive = false;
			ep.txDeferred = false;
			ep.txStalled = false;
			ep.txHasPrefilled = false;
			ep.sizeTx = 0;
			// STAT goes to DISABLED first, so the controller answers no token for the endpoint from this write on. Only then do the buffers of a
			// closed isochronous IN go empty, as in Disconnect(): nothing armed before the close goes out later.
			EprWrite(number, 0, UsbFsdevEpr::TxStatus, UsbFsdevEpr::TxDisabled);
			if (ep.type == UsbEndpointType::Isochronous) {
				ZeroIsoInCounts(number);
			}
		} else {
			ep.rxOpen = false;
			ep.rxActive = false;
			ep.rxStalled = false;
			ep.rxHeld = false;
			ep.sizeRx = 0;
			EprWrite(number, 0, UsbFsdevEpr::RxStatus, UsbFsdevEpr::RxDisabled);
		}

		if (ep.doubleBuffer) {
			ep.sizeTx = 0;
			ep.sizeRx = 0;
		}

		if (!ep.txOpen && !ep.rxOpen) {
			// The write runs while the endpoint still counts as double-buffered, so the status comes from the copies. The kind bit
			// is cleared by this write (the number is the stable value) and the flag follows it.
			EprWriteStable(number, number, 0, static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx), 0);
			ep.doubleBuffer = false;
		}

		return ResultStatus::ok;
	}


	void CloseAllEndpoints() override {
		for (uint8 number = 1; number < Family::HardwareEndpointCount; ++number) {
			CloseEndpoint(UsbEndpoint::MakeIn(number));
			CloseEndpoint(UsbEndpoint::MakeOut(number));
		}
	}


	// Starts a transfer on an IN address. A transfer may be armed while the endpoint is stalled: it waits for ClearStall().
	// A caller in thread context must mask the USB interrupt around the call. System::CriticalSection() does, because it masks
	// every interrupt on this port, and so does masking the USB line in NVIC. IrqHandler() may complete the endpoint or change
	// its EPnR meanwhile.
	ResultStatus StartInTransfer(uint8 address, std::span<const uint8> data, bool sendZeroLengthPacket) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!UsbEndpoint::IsIn(address)) {
			return ResultStatus::invalidParameter;
		}

		if (!connected) {
			return ResultStatus::notReady;
		}

		uint8 number = UsbEndpoint::Number(address);
		if (number >= Family::HardwareEndpointCount || !endpoints[number].txOpen) {
			return ResultStatus::notExist;
		}

		EndpointState& ep = endpoints[number];
		if (ep.txActive) {
			return ResultStatus::busy;
		}

		// An isochronous transfer is one packet of one frame, so the data fits one packet. An empty span is a zero-length packet.
		if (ep.type == UsbEndpointType::Isochronous && data.size() > ep.txPacketSize) {
			return ResultStatus::invalidParameter;
		}

		ep.txActive = true;
		ep.txData = data;
		ep.txSize = static_cast<uint32>(data.size());
		ep.txQueued = 0;
		ep.txConfirmed = 0;
		ep.txHasPrefilled = false;
		ep.txZeroLengthRequested = sendZeroLengthPacket;
		ep.txZeroLengthQueued = false;
		if (ep.type == UsbEndpointType::Isochronous) {
			// Armed from the completion callback of this endpoint, the packet is written now: that token has finished, so the buffer
			// DTOG_TX selects is free, and the packet goes out at the next token. Armed from anywhere else, the write waits for the next
			// CTR_TX (HandleIsoInCompletion()). The token that comes first sends a zero-length packet, so the packet goes out at the one after.
			if (ep.txCompleting) {
				ArmIsoIn(number, data);
			} else {
				ep.txDeferred = true;
			}
		} else if (ep.doubleBuffer) {
			// The start keeps DTOG_TX as it is: the buffer the hardware sends next carries the DATA PID the host expects.
			LoadDoubleBufferIn(number, (ReadEpr(number) & UsbFsdevEpr::DtogTx) != 0);
		} else {
			// Each control stage starts at DATA1 (USB 2.0 section 8.6.4), so endpoint 0 sets DTOG_TX to DATA1 before its first packet.
			if (number == 0) {
				EprWrite(number, 0, UsbFsdevEpr::DtogTx, UsbFsdevEpr::DtogTx);
			}

			ArmNextIn(number);
		}

		return ResultStatus::ok;
	}


	// Arms an OUT transfer on an OUT address, or on endpoint 0 for a data or status stage.
	// A caller in thread context must mask the USB interrupt around the call. System::CriticalSection() does, because it masks
	// every interrupt on this port, and so does masking the USB line in NVIC. IrqHandler() may complete the endpoint or change
	// its EPnR meanwhile.
	ResultStatus StartOutTransfer(uint8 address, std::span<uint8> buffer) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (UsbEndpoint::IsIn(address)) {
			return ResultStatus::invalidParameter;
		}

		if (!connected) {
			return ResultStatus::notReady;
		}

		uint8 number = UsbEndpoint::Number(address);
		if (number >= Family::HardwareEndpointCount || !endpoints[number].rxOpen) {
			return ResultStatus::notExist;
		}

		EndpointState& ep = endpoints[number];
		if (ep.rxActive) {
			return ResultStatus::busy;
		}

		// A completed packet the interrupt has not served yet is taken first. With rxActive still false it is held, so the hand-back below
		// cannot give its buffer to the hardware, and the held-packet path delivers it.
		if (ep.doubleBuffer && (ReadEpr(number) & UsbFsdevEpr::CtrRx) != 0) {
			HandleOutCompletion(number);
		}

		ep.rxActive = true;
		ep.rxBuffer = buffer;
		ep.rxDone = 0;
		// An isochronous OUT has nothing to write when it is armed. The hardware stores the next packet whatever the software has set, and the
		// completion hands the packet on (HandleIsoOutCompletion()).
		if (ep.type == UsbEndpointType::Isochronous) {
			return ResultStatus::ok;
		}

		if (ep.doubleBuffer && ep.rxHeld) {
			// A packet that arrived before the transfer is delivered first. The buffers are handed on only when the transfer goes on.
			if (!DeliverHeldOut(number)) {
				ArmOut(number);
			}

			return ResultStatus::ok;
		}

		// Each control stage starts at DATA1 (USB 2.0 section 8.6.4), so endpoint 0 sets DTOG_RX to DATA1 before its first packet.
		if (number == 0) {
			EprWrite(number, 0, UsbFsdevEpr::DtogRx, UsbFsdevEpr::DtogRx);
		}

		ArmOut(number);
		return ResultStatus::ok;
	}


	// Halts both directions of endpoint 0 with one call, and one direction of the other endpoints.
	// A caller in thread context must mask the USB interrupt (NVIC) around the call: IrqHandler() may change EPnR of the same number meanwhile.
	ResultStatus Stall(uint8 address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint8 number = UsbEndpoint::Number(address);
		if (number >= Family::HardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		EndpointState& ep = endpoints[number];

		// The direction must be open first, so a closed one is notExist even when the other direction is isochronous. An isochronous endpoint
		// has no halt (USB 2.0 section 5.6.4): the request is refused and nothing changes. The type is the one of the open direction.
		if (UsbEndpoint::IsIn(address) ? !ep.txOpen : !ep.rxOpen) {
			return ResultStatus::notExist;
		}

		if (ep.type == UsbEndpointType::Isochronous) {
			return ResultStatus::invalidParameter;
		}

		if (number == 0) {
			if (!ep.txOpen) {
				return ResultStatus::notExist;
			}

			ep.txStalled = true;
			ep.rxStalled = true;
			ep.txActive = false;
			ep.rxActive = false;
			uint16 statusBits = static_cast<uint16>(UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus);
			uint16 stallBits = static_cast<uint16>(UsbFsdevEpr::TxStall | UsbFsdevEpr::RxStall);
			EprWrite(0, 0, statusBits, stallBits);
			return ResultStatus::ok;
		}

		if (UsbEndpoint::IsIn(address)) {
			if (!ep.txOpen) {
				return ResultStatus::notExist;
			}

			ep.txStalled = true;
			ep.txActive = false;
			EprWrite(number, 0, UsbFsdevEpr::TxStatus, UsbFsdevEpr::TxStall);
		} else {
			if (!ep.rxOpen) {
				return ResultStatus::notExist;
			}

			ep.rxStalled = true;
			ep.rxActive = false;
			EprWrite(number, 0, UsbFsdevEpr::RxStatus, UsbFsdevEpr::RxStall);
		}

		return ResultStatus::ok;
	}


	// Clears the halt and resets the data toggle to DATA0 (USB 2.0 section 9.4.5), also when the endpoint is not halted. A
	// transfer armed while stalled starts now. On a double-buffered endpoint the toggle is the buffer select as well, so the
	// active transfer is restarted in buffer 0 (see ClearDoubleBufferIn() and ClearDoubleBufferOut()). An isochronous endpoint is never
	// halted and has no toggle to reset, so the call is acknowledged and changes nothing. A caller in thread context must mask
	// the USB interrupt (NVIC) around the call: IrqHandler() may change EPnR of the same number meanwhile.
	ResultStatus ClearStall(uint8 address) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint8 number = UsbEndpoint::Number(address);
		if (number >= Family::HardwareEndpointCount) {
			return ResultStatus::notExist;
		}

		if (IsIsochronous(number)) {
			bool open = UsbEndpoint::IsIn(address) ? endpoints[number].txOpen : endpoints[number].rxOpen;
			return open ? ResultStatus::ok : ResultStatus::notExist;
		}

		EndpointState& ep = endpoints[number];
		if (number == 0) {
			if (!ep.txOpen) {
				return ResultStatus::notExist;
			}

			ep.txStalled = false;
			ep.rxStalled = false;
			uint16 txStatus = ep.txActive ? UsbFsdevEpr::TxValid : UsbFsdevEpr::TxNak;
			uint16 rxStatus = ep.rxActive ? UsbFsdevEpr::RxValid : UsbFsdevEpr::RxNak;
			uint16 statusBits = static_cast<uint16>(UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus);
			uint16 dtogBits = static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx);
			EprWrite(0, 0, static_cast<uint16>(statusBits | dtogBits), static_cast<uint16>(txStatus | rxStatus));
			return ResultStatus::ok;
		}

		if (UsbEndpoint::IsIn(address)) {
			if (!ep.txOpen) {
				return ResultStatus::notExist;
			}

			ep.txStalled = false;
			if (ep.doubleBuffer) {
				ClearDoubleBufferIn(number);
			} else {
				uint16 txStatus = ep.txActive ? UsbFsdevEpr::TxValid : UsbFsdevEpr::TxNak;
				EprWrite(number, 0, static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::TxStatus), txStatus);
			}
		} else {
			if (!ep.rxOpen) {
				return ResultStatus::notExist;
			}

			ep.rxStalled = false;
			if (ep.doubleBuffer) {
				ClearDoubleBufferOut(number);
			} else {
				uint16 rxStatus = ep.rxActive ? UsbFsdevEpr::RxValid : UsbFsdevEpr::RxNak;
				EprWrite(number, 0, static_cast<uint16>(UsbFsdevEpr::DtogRx | UsbFsdevEpr::RxStatus), rxStatus);
			}
		}

		return ResultStatus::ok;
	}


	bool IsStalled(uint8 address) const override {
		uint8 number = UsbEndpoint::Number(address);
		if (number >= Family::HardwareEndpointCount) {
			return false;
		}

		const EndpointState& ep = endpoints[number];
		if (number == 0) {
			return ep.txStalled;
		}

		return UsbEndpoint::IsIn(address) ? ep.txStalled : ep.rxStalled;
	}


	// Starts resume signalling. The ESOF interrupt counts the milliseconds, then the port ends the K state and raises
	// onResume. The counter needs ESOF ticks while the bus is suspended; that is the controller's behaviour in RM0008 section 23.4.5.
	// A caller in thread context must mask the USB interrupt (NVIC) around the call: IrqHandler() may change CNTR meanwhile, and the
	// write-back here would restore a stale value.
	ResultStatus RemoteWakeup() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized || !connected || !suspended || resumeTicksLeft != 0) {
			return ResultStatus::notReady;
		}

		SetCntrBits(
			static_cast<uint16>(UsbFsdevCntr::Resume | UsbFsdevCntr::EsofM),
			static_cast<uint16>(UsbFsdevCntr::FSusp | UsbFsdevCntr::LpMode)
		);
		resumeTicksLeft = RemoteWakeupTicks;
		// ES096 2.12.2 says to set SUSPM to mask the SUSP interrupt. RM0008 (USB_CNTR bit 11) makes SUSPM the enable, 1 for an
		// interrupt, so the mask is the bit cleared here. ReleaseSuspendMask() sets it again.
		suspendMaskTicksLeft = SuspendMaskTicks;
		SetCntrBits(0, static_cast<uint16>(UsbFsdevCntr::SuspM));
		return ResultStatus::ok;
	}


	uint16 GetFrameNumber() const override {
		return static_cast<uint16>(ReadReg(UsbFsdevRegister::Fnr) & UsbFsdevFnr::FrameMask);
	}


	// Serves every pending flag of the controller. Called from the application's vector (USB_LP_CAN1_RX0_IRQHandler on F1).
	void IrqHandler() override {
		uint16 istr = ReadIstr();
		// The fast path runs before the flags, so the buffer release is the first write of the interrupt. A completion that comes
		// with a reset, suspend, wakeup, error or PMA overrun keeps the order of the flags below, and the loop serves it.
		if (IsFastInCompletion(istr)) {
			ServeFastInCompletion(static_cast<uint8>(istr & UsbFsdevIstr::EpId));
		}

		if ((istr & UsbFsdevIstr::Reset) != 0) {
			ClearIstr(UsbFsdevIstr::Reset);
			HandleBusReset();
		}

		if ((istr & UsbFsdevIstr::Susp) != 0) {
			HandleSuspend();
		}

		if ((istr & UsbFsdevIstr::Wkup) != 0) {
			ClearIstr(UsbFsdevIstr::Wkup);
			HandleWakeup();
		}

		if ((istr & UsbFsdevIstr::Err) != 0) {
			ClearIstr(UsbFsdevIstr::Err);
			CallError(Error::Unknown);
		}

		if ((istr & UsbFsdevIstr::PmaOvr) != 0) {
			ClearIstr(UsbFsdevIstr::PmaOvr);
			CallError(Error::Unknown);
		}

		if ((istr & UsbFsdevIstr::Sof) != 0) {
			ClearIstr(UsbFsdevIstr::Sof);
			if (parameters.startOfFrameEvents) {
				CallStartOfFrame(GetFrameNumber());
			}
		}

		if ((istr & UsbFsdevIstr::Esof) != 0) {
			ClearIstr(UsbFsdevIstr::Esof);
			HandleExpectedSof();
		}

		// The transfer interrupts are serviced one endpoint at a time; ISTR shows the next one until none is left.
		while ((ReadIstr() & UsbFsdevIstr::CorrectTransfer) != 0) {
			if (!HandleCorrectTransfer()) {
				break;
			}
		}
	}


protected:
	// Power-up: PDWN is cleared with FRES set, and FRES is held for 10 us. The datasheet's tSTARTUP is 1 us (DS5319, the USB
	// transceiver characteristics), so the 10 us hold is margin on top of that, not a value the hardware needs. Then the endpoints and packet memory
	// are reset, endpoint 0 gets its two 64-byte buffers, and the interrupts are enabled. The F1 has no pull-up register, so the
	// call writes none.
	ResultStatus Initialization() override {
		// Set first, so a failed initialization always leaves the adapter uninitialized, even after an earlier success.
		initialized = false;
		connected = false;
		if (!Family::IsClockEnabled()) {
			return ResultStatus::notReady;
		}

		if (Family::IsSharedSramInUse()) {
			return ResultStatus::busy;
		}

		if (parameters.endpointCount == 0 || parameters.endpointCount > Family::HardwareEndpointCount) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		suspended = false;
		pendingAddressValid = false;
		resumeTicksLeft = 0;
		suspendMaskTicksLeft = 0;
		WriteReg(UsbFsdevRegister::Cntr, UsbFsdevCntr::FRes);
		WaitMicroseconds(10);
		WriteReg(UsbFsdevRegister::Cntr, 0);
		WriteReg(UsbFsdevRegister::Istr, 0);
		WriteReg(UsbFsdevRegister::Btable, static_cast<uint16>(UsbFsdevBuffer::Table));
		// The table takes the highest number the call set, and endpoint 0 is placed above it below.
		endpointNumbers = static_cast<uint8>(highestEndpointNumber + 1);
		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			// The first write clears the kind bit, so the status reads below are not masked as buffer-conflict reads. Then STAT
			// and DTOG go to DISABLED and DATA0 whatever a previous session left, and the status copies follow the write.
			WriteReg(UsbFsdevRegister::EpBase + 4U * number, 0);
			endpoints[number] = EndpointState();
			EprWriteStable(
				static_cast<uint8>(number),
				0,
				0,
				static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx | UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus),
				0
			);
		}

		uint16 controlTx = 0;
		uint16 controlRx = 0;
		if (!FindPmaBlock(ControlMaxPacketSize, 0, 0, controlTx)) {
			return ResultStatus::outOfMemory;
		}

		if (!FindPmaBlock(ControlMaxPacketSize, controlTx, ControlMaxPacketSize, controlRx)) {
			return ResultStatus::outOfMemory;
		}

		endpoints[0].pmaTx = controlTx;
		endpoints[0].sizeTx = ControlMaxPacketSize;
		endpoints[0].pmaRx = controlRx;
		endpoints[0].sizeRx = ControlMaxPacketSize;
		endpoints[0].txPacketSize = ControlMaxPacketSize;
		endpoints[0].rxPacketSize = ControlMaxPacketSize;
		uint16 mask = static_cast<uint16>(UsbFsdevCntr::CtrM | UsbFsdevCntr::ResetM | UsbFsdevCntr::SuspM | UsbFsdevCntr::WkupM | UsbFsdevCntr::ErrM | UsbFsdevCntr::PmaOvrM);
		if (parameters.startOfFrameEvents) {
			mask = static_cast<uint16>(mask | UsbFsdevCntr::SofM);
		}

		WriteReg(UsbFsdevRegister::Cntr, mask);
		WriteReg(UsbFsdevRegister::Daddr, UsbFsdevDaddr::Ef);
		initialized = true;
		return AfterInitialization();
	}


	volatile uint16* Reg(uint32 offset) const {
		return reinterpret_cast<volatile uint16*>(registerBase + offset);
	}


	uint16 ReadReg(uint32 offset) const {
		if constexpr (UsbFsdevRegisterHooks<Family>) {
			return Family::ReadRegister(registerBase + offset);
		} else {
			return *Reg(offset);
		}
	}


	void WriteReg(uint32 offset, uint16 value) const {
		if constexpr (UsbFsdevRegisterHooks<Family>) {
			Family::WriteRegister(registerBase + offset, value);
		} else {
			*Reg(offset) = value;
		}
	}


	void SetCntrBits(uint16 set, uint16 clear) const {
		uint16 value = ReadReg(UsbFsdevRegister::Cntr);
		value = static_cast<uint16>((value | set) & ~clear);
		WriteReg(UsbFsdevRegister::Cntr, value);
	}


	uint16 ReadIstr() const {
		return ReadReg(UsbFsdevRegister::Istr);
	}


	// ISTR flags are cleared by writing 0. Writing 1 leaves a flag as it is, and the read-only bits ignore the write. The HAL clears
	// each flag with __HAL_PCD_CLEAR_FLAG() (stm32f1xx_hal_pcd.h, line 229), for example in HAL_PCD_IRQHandler() of
	// stm32f1xx_hal_pcd.c, at line 1346.
	void ClearIstr(uint16 flags) const {
		WriteReg(UsbFsdevRegister::Istr, static_cast<uint16>(~flags));
	}


	uint16 ReadEpr(uint8 number) const {
		return ReadReg(UsbFsdevRegister::EpBase + 4U * number);
	}


	// The EPnR value the adapter works from. The DTOG and CTR bits are read as they are. The STAT bits of a double-buffered
	// endpoint come from the software copies: RM0008 section 23.4.3 (double-buffered endpoints) masks the STAT read as NAK during a buffer conflict, and a conflict is
	// normal here (DTOG_TX equal to SW_BUF after every packet), so a read-back STAT is not the status the controller holds.
	// A single-buffered endpoint has no such masking, and its STAT is read.
	uint16 KnownEpr(uint8 number) const {
		return KnownEpr(number, ReadEpr(number));
	}


	// KnownEpr() of a value the caller has read already, so the register is not read again.
	uint16 KnownEpr(uint8 number, uint16 epr) const {
		const EndpointState& ep = endpoints[number];
		if (!ep.doubleBuffer) {
			return epr;
		}

		uint16 statusBits = static_cast<uint16>(UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus);
		return static_cast<uint16>((epr & ~statusBits) | ep.txStatus | ep.rxStatus);
	}


	// Writes EPnR from known, the value KnownEpr() gives, so nothing is read here. The address, type and kind are set to stableBits.
	// CTR flags that are not in clearCtr are written as 1, which leaves them as they are. The STAT and DTOG bits in toggleMask are set
	// to the bits of value: the write carries the XOR with the known state, because writing 1 toggles. The status copies follow the write.
	void WriteEprKnown(uint8 number, uint16 known, uint16 stableBits, uint16 clearCtr, uint16 toggleMask, uint16 value) {
		uint16 flips = static_cast<uint16>((known & toggleMask) ^ (value & toggleMask));
		uint16 ctr = static_cast<uint16>((UsbFsdevEpr::CtrRx | UsbFsdevEpr::CtrTx) & ~clearCtr);
		WriteReg(UsbFsdevRegister::EpBase + 4U * number, static_cast<uint16>(stableBits | ctr | flips));
		uint16 next = static_cast<uint16>(known ^ flips);
		EndpointState& ep = endpoints[number];
		ep.txStatus = static_cast<uint16>(next & UsbFsdevEpr::TxStatus);
		ep.rxStatus = static_cast<uint16>(next & UsbFsdevEpr::RxStatus);
	}


	// Writes EPnR with the address, type and kind set to stableBits (see WriteEprKnown()).
	void EprWriteStable(uint8 number, uint16 stableBits, uint16 clearCtr, uint16 toggleMask, uint16 value) {
		WriteEprKnown(number, KnownEpr(number), stableBits, clearCtr, toggleMask, value);
	}


	// Writes EPnR with the address, type and kind kept as they are. One register read, for the known value.
	void EprWrite(uint8 number, uint16 clearCtr, uint16 toggleMask, uint16 value) {
		uint16 known = KnownEpr(number);
		WriteEprKnown(number, known, static_cast<uint16>(known & UsbFsdevEpr::Stable), clearCtr, toggleMask, value);
	}


	volatile uint16* PmaElement(uint32 offset) const {
		return reinterpret_cast<volatile uint16*>(Family::PmaBase + (offset / 2) * Family::PmaElementStride);
	}


	uint16 ReadPma(uint32 offset) const {
		return *PmaElement(offset);
	}


	void WritePma(uint32 offset, uint16 value) const {
		*PmaElement(offset) = value;
	}


	// Packet memory is written as 16-bit elements, the first byte in the low half, as the controller expects.
	void CopyToPma(uint32 offset, std::span<const uint8> data) const {
		for (uint32 index = 0; index < data.size(); index += 2) {
			uint8 low = data[index];
			uint8 high = index + 1 < data.size() ? data[index + 1] : static_cast<uint8>(0);
			WritePma(offset + index, ByteConverter::Create(high, low));
		}
	}


	void CopyFromPma(uint32 offset, std::span<uint8> target) const {
		for (uint32 index = 0; index < target.size(); index += 2) {
			uint16 value = ReadPma(offset + index);
			target[index] = ByteConverter::GetLow(value);
			if (index + 1 < target.size()) {
				target[index + 1] = ByteConverter::GetHigh(value);
			}
		}
	}


	void WriteBd(uint8 number, uint32 field, uint16 value) const {
		WritePma(UsbFsdevBuffer::Table + number * UsbFsdevBuffer::EntrySize + field, value);
	}


	// True while an endpoint other than 0 is open in either direction. Endpoint 0 is not counted: SetParameters() places and closes it,
	// and the core's Stop() leaves it open, so a count of it would refuse the call at every restart.
	bool AnyEndpointOpen() const {
		for (uint32 number = 1; number < Family::HardwareEndpointCount; ++number) {
			if (endpoints[number].txOpen || endpoints[number].rxOpen) {
				return true;
			}
		}

		return false;
	}


	// The buffer table in bytes: eight per endpoint number the table has an entry for.
	uint32 BufferTableSize() const {
		return static_cast<uint32>(endpointNumbers) * UsbFsdevBuffer::EntrySize;
	}


	// Returns the first aligned block of size bytes that is free in the packet memory above the buffer table. The
	// reserved block is taken as used, so the second block of a double-buffered endpoint cannot overlap the first.
	bool FindPmaBlock(uint16 size, uint16 reservedAddress, uint16 reservedSize, uint16& address) const {
		const PmaSearch search{this, reservedAddress, reservedSize};
		uint32 found = 0;
		if (!PortBlockSearch::FindFirstFit(BufferTableSize(), Family::PmaSize, size, BufferAlignment, &PmaConflictEnd, &search, found)) {
			return false;
		}

		address = static_cast<uint16>(found);
		return true;
	}


	// The search's context: the port and the reserved block (reservedSize 0 when there is none).
	struct PmaSearch {
		const UsbFsdev* port;
		uint32 reservedAddress;
		uint32 reservedSize;
	};


	static uint32 PmaConflictEnd(const void* context, uint32 start, uint32 size) {
		const PmaSearch& search = *static_cast<const PmaSearch*>(context);
		if (search.reservedSize != 0) {
			const uint32 reservedEnd = PortBlockSearch::OverlapEnd(start, size, search.reservedAddress, search.reservedSize);
			if (reservedEnd != 0) {
				return reservedEnd;
			}
		}

		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			const EndpointState& other = search.port->endpoints[number];
			if (other.sizeTx != 0) {
				const uint32 end = PortBlockSearch::OverlapEnd(start, size, other.pmaTx, other.sizeTx);
				if (end != 0) {
					return end;
				}
			}

			if (other.sizeRx != 0) {
				const uint32 end = PortBlockSearch::OverlapEnd(start, size, other.pmaRx, other.sizeRx);
				if (end != 0) {
					return end;
				}
			}
		}

		return 0;
	}


	// COUNT_RX for a buffer of size bytes (even). NUM_BLOCK is a 5-bit field in COUNT_RX (RM0008 section 23.5.3, USB_COUNTn_RX), so 2-byte blocks
	// reach 31 * 2 = 62 bytes, the limit used here. Above that BL_SIZE selects 32-byte blocks and NUM_BLOCK = size / 32 - 1
	// (1 for 64 bytes).
	static uint16 EncodeReceiveCount(uint16 size) {
		if (size <= 62) {
			return static_cast<uint16>((size / 2) << UsbFsdevBuffer::NumBlockShift);
		}

		return static_cast<uint16>(UsbFsdevBuffer::BlockSize32 | (((size / 32) - 1) << UsbFsdevBuffer::NumBlockShift));
	}


	static bool IsValidPacketSize(UsbEndpointType type, uint16 size) {
		if (type == UsbEndpointType::Bulk) {
			return size == 8 || size == 16 || size == 32 || size == 64;
		}

		if (type == UsbEndpointType::Isochronous) {
			return size >= 1 && size <= 1023;
		}

		return size >= 1 && size <= 64;
	}


	// The EPnR type bits of an endpoint type (EP_TYPE, RM0008 section 23.5.2). Control is never opened here.
	static uint16 TypeBitsOf(UsbEndpointType type) {
		if (type == UsbEndpointType::Interrupt) {
			return UsbFsdevEpr::TypeInterrupt;
		}

		if (type == UsbEndpointType::Isochronous) {
			return UsbFsdevEpr::TypeIsochronous;
		}

		return UsbFsdevEpr::TypeBulk;
	}


	// The packet memory block of an OUT buffer, in bytes. Its COUNT_RX holds the block size (BL_SIZE and NUM_BLOCK, see EncodeReceiveCount()),
	// so a block above 62 bytes is counted in 32-byte blocks and is rounded up to 32: that count is the only one the field can state. Up to
	// 62 bytes the block is a whole number of 16-bit elements, so an odd size takes one more byte.
	static uint16 PmaOutBlockSize(uint16 maxPacketSize) {
		if (maxPacketSize > 62) {
			return static_cast<uint16>((maxPacketSize + 31U) & ~31U);
		}

		return static_cast<uint16>((maxPacketSize + 1U) & ~1U);
	}


	// The packet memory block of an IN buffer, in bytes: its byte length, rounded up to the 16-bit element the port writes. An IN buffer has no
	// COUNT_RX, so the 32-byte rounding of OUT is not needed. Bulk and interrupt blocks are unchanged, because they are at most 64 bytes.
	static uint16 PmaInBlockSize(uint16 maxPacketSize) {
		return static_cast<uint16>((maxPacketSize + 1U) & ~1U);
	}


	// Busy-wait, not a timer: the port keeps no timer, so none has to be configured for it. The count is approximate and scales with
	// SystemCoreClock, which is enough for the 10 us FRES hold.
	static void WaitMicroseconds(uint32 microseconds) {
		uint32 loops = microseconds * (SystemCoreClock / 1000000U);
		for (uint32 index = 0; index < loops; ++index) {
			__asm volatile("nop");
		}
	}


	// Single-buffered IN: the packet goes into the TX buffer and the endpoint is armed. The double-buffered IN has its own path
	// (LoadDoubleBufferIn() and HandleDoubleBufferInCompletion()).
	void ArmIn(uint8 number, std::span<const uint8> data) {
		EndpointState& ep = endpoints[number];
		uint16 status = ep.txStalled ? UsbFsdevEpr::TxStall : UsbFsdevEpr::TxValid;
		CopyToPma(ep.pmaTx, data);
		WriteBd(number, UsbFsdevBuffer::CountTx, static_cast<uint16>(data.size()));
		EprWrite(number, 0, UsbFsdevEpr::TxStatus, status);
	}


	// Copies a packet into one buffer of a double-buffered IN endpoint and sets its count. buffer1 selects ADDR_RX, else ADDR_TX. The
	// hardware does not send the buffer until it is released (LoadDoubleBufferIn(), HandleDoubleBufferInCompletion()).
	void FillInBuffer(uint8 number, bool buffer1, std::span<const uint8> data) {
		EndpointState& ep = endpoints[number];
		CopyToPma(buffer1 ? ep.pmaRx : ep.pmaTx, data);
		WriteBd(number, buffer1 ? UsbFsdevBuffer::CountRx : UsbFsdevBuffer::CountTx, static_cast<uint16>(data.size()));
	}


	// Double-buffered IN, the hardware sends buffer DTOG_TX and toggles DTOG_TX when a packet is done. A buffer is ready for the hardware
	// when DTOG_RX differs from DTOG_TX, so releasing a buffer hands it over by making them differ. The next completion flips DTOG_TX onto
	// the other buffer, so one SW_BUF write per completion is enough to keep the hardware fed (HAL_PCD_EP_DB_Transmit() in stm32f1xx_hal_pcd.c).
	// The start, and a restart from ClearStall(), fill both buffers and release the first one.
	void LoadDoubleBufferIn(uint8 number, bool buffer1) {
		EndpointState& ep = endpoints[number];
		std::span<const uint8> first;
		NextInChunk(number, first);
		FillInBuffer(number, buffer1, first);
		ep.txArmed = first;
		std::span<const uint8> second;
		ep.txHasPrefilled = NextInChunk(number, second);
		if (ep.txHasPrefilled) {
			FillInBuffer(number, !buffer1, second);
			ep.txPrefilled = second;
		}

		// One write selects buffer1 with DTOG_TX (DATA0 for buffer 0), releases it with SW_BUF and sets the STAT. The buffers are
		// filled before it, so the hardware never sends a buffer that is not ready.
		uint16 select = buffer1 ? UsbFsdevEpr::DtogTx : static_cast<uint16>(0);
		uint16 release = buffer1 ? static_cast<uint16>(0) : UsbFsdevEpr::DtogRx;
		uint16 status = ep.txStalled ? UsbFsdevEpr::TxStall : UsbFsdevEpr::TxValid;
		uint16 mask = static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx | UsbFsdevEpr::TxStatus);
		EprWrite(number, 0, mask, static_cast<uint16>(select | release | status));
	}


	// True for an open isochronous endpoint. Its two directions share the type, so either one shows it.
	bool IsIsochronous(uint8 number) const {
		const EndpointState& ep = endpoints[number];
		return ep.type == UsbEndpointType::Isochronous && (ep.txOpen || ep.rxOpen);
	}


	// Isochronous IN, one packet for the next token. The hardware sends the buffer DTOG_TX selects, and the completion of the packet before
	// toggled DTOG_TX onto the buffer that was not sent, so that is the buffer this copy fills. The COUNT is set with the copy. No EPnR bit
	// is written: STAT stays VALID from open, and SW_BUF is not used for an isochronous endpoint. A token that finds COUNT 0 in the buffer
	// it selects gets a zero-length packet (HandleIsoInCompletion()). The caller must not call this while a token of this endpoint can
	// be sending the selected buffer: it runs from the completion callback (the token has finished) or from HandleIsoInCompletion().
	void ArmIsoIn(uint8 number, std::span<const uint8> data) {
		bool buffer1 = (ReadEpr(number) & UsbFsdevEpr::DtogTx) != 0;
		FillInBuffer(number, buffer1, data);
	}


	// Both buffers of an isochronous IN endpoint are emptied. A token after this sends a zero-length packet, never a packet armed before
	// (the COUNT of a sent buffer is zeroed by HandleIsoInCompletion(), and this covers the ones that were armed and not sent).
	void ZeroIsoInCounts(uint8 number) {
		WriteBd(number, UsbFsdevBuffer::CountTx, 0);
		WriteBd(number, UsbFsdevBuffer::CountRx, 0);
	}


	// Isochronous IN, a completion (CTR_TX). The hardware sent the buffer DTOG_TX selected before its toggle, so the buffer just sent is the one
	// that DTOG_TX no longer selects in the value read here. Its COUNT is zeroed, so a later token with nothing armed sends a zero-length packet
	// and never this packet again. CTR_TX is cleared and the toggles are left as they are. With no transfer active (the zero-length packet of a
	// frame nobody armed) the completion only does that, and raises no event.
	//
	// A packet armed from outside the completion callback is deferred (StartInTransfer()): the token that finds it not yet written sent a
	// zero-length packet, and the packet is written here into the buffer DTOG_TX now selects, which is free. It goes out at the next token and
	// completes then. Nothing completes at this token. That is why the arm never races a token: no copy runs while a token can read the buffer.
	// Otherwise the transfer completes with the packet that was sent. The completion callback may arm the next packet, which goes out at the
	// next token, so the endpoint streams one packet per frame (UsbDeviceAdapter.h, "Isochronous endpoints").
	//
	// This relies on the interrupt being served within one frame of the token. A later service merges two tokens' completions, and the buffer
	// that went out cannot be told apart from the one after it.
	void HandleIsoInCompletion(uint8 number) {
		EndpointState& ep = endpoints[number];
		uint16 epr = ReadEpr(number);
		bool sentBuffer1 = (epr & UsbFsdevEpr::DtogTx) == 0;
		EprWrite(number, UsbFsdevEpr::CtrTx, 0, 0);
		WriteBd(number, sentBuffer1 ? UsbFsdevBuffer::CountRx : UsbFsdevBuffer::CountTx, 0);
		if (!ep.txActive) {
			return;
		}

		if (ep.txDeferred) {
			ep.txDeferred = false;
			ArmIsoIn(number, ep.txData);
			return;
		}

		ep.txCompleting = true;
		FinishIn(number);
		ep.txCompleting = false;
	}


	// Isochronous OUT, a completion (CTR_RX). The hardware stored the packet in the buffer DTOG_RX selected before its toggle, so the buffer just
	// filled is the one that DTOG_RX no longer selects in the value read here, and its COUNT is the packet length. The hardware toggles DTOG_RX
	// for the next frame by itself. The write also clears CTR_RX and toggles DTOG_TX (see below). A packet that arrives with no transfer armed is dropped with no event
	// and no copy, because a stale frame must not be delivered as if it came now. The packet is not held for a later transfer. A packet longer
	// than its block cannot have been stored whole, and one that does not fit the buffer is dropped too; both are dropped whole, with DataOverrun,
	// and the transfer completes with the bytes stored before it, which is 0 for a one-packet transfer.
	void HandleIsoOutCompletion(uint8 number) {
		EndpointState& ep = endpoints[number];
		uint16 epr = ReadEpr(number);
		bool received1 = (epr & UsbFsdevEpr::DtogRx) == 0;
		uint32 count = ReadBd(number, received1 ? UsbFsdevBuffer::CountRx : UsbFsdevBuffer::CountTx) & UsbFsdevBuffer::CountMask;
		// ST toggles DTOG_TX once per isochronous OUT completion (PCD_FREE_USER_BUFFER() in stm32f1xx_hal_pcd.h, line 520). The
		// isochronous model says the controller needs no such toggle for OUT. It is kept in case that model is wrong for OUT, and it
		// is the only change this write makes: CTR_RX is cleared, CTR_TX and DTOG_RX are written as they are. A number carries one
		// isochronous direction, so the toggle moves no IN buffer select.
		uint16 toggleTx = (epr & UsbFsdevEpr::DtogTx) != 0 ? static_cast<uint16>(0) : UsbFsdevEpr::DtogTx;
		EprWrite(number, UsbFsdevEpr::CtrRx, UsbFsdevEpr::DtogTx, toggleTx);
		if (!ep.rxActive) {
			return;
		}

		uint32 block = received1 ? ep.sizeRx : ep.sizeTx;
		uint32 room = static_cast<uint32>(ep.rxBuffer.size()) - ep.rxDone;
		if (count > block || count > room) {
			CallError(Error::DataOverrun);
			FinishOut(number);
			return;
		}

		CopyFromPma(received1 ? ep.pmaRx : ep.pmaTx, ep.rxBuffer.subspan(0, count));
		ep.rxDone = count;
		FinishOut(number);
	}


	// Takes both buffers back from the hardware. DTOG_RX equal to DTOG_TX is a buffer conflict, which the hardware NAKs.
	void TakeBackIn(uint8 number) {
		uint16 epr = ReadEpr(number);
		uint16 takeBack = (epr & UsbFsdevEpr::DtogTx) != 0 ? UsbFsdevEpr::DtogRx : static_cast<uint16>(0);
		EprWrite(number, 0, UsbFsdevEpr::DtogRx, takeBack);
	}


	// Double-buffered endpoint, OUT: the same with the bits exchanged. The hand-back gives buffer DTOG_RX to the hardware by
	// making DTOG_TX differ from it. SW_BUF (DTOG_TX) is written first, on its own. The STAT write that follows takes its base from
	// the software copies (KnownEpr()), so the endpoint is not reset to a stale status.
	void ArmOut(uint8 number) {
		EndpointState& ep = endpoints[number];
		uint16 status = ep.rxStalled ? UsbFsdevEpr::RxStall : UsbFsdevEpr::RxValid;
		if (!ep.doubleBuffer) {
			EprWrite(number, 0, UsbFsdevEpr::RxStatus, status);
			return;
		}

		uint16 epr = ReadEpr(number);
		uint16 handBack = (epr & UsbFsdevEpr::DtogRx) != 0 ? static_cast<uint16>(0) : UsbFsdevEpr::DtogTx;
		EprWrite(number, 0, UsbFsdevEpr::DtogTx, handBack);
		EprWrite(number, 0, UsbFsdevEpr::RxStatus, status);
	}


	// ClearStall() of a double-buffered IN endpoint. Both buffers are taken back first, so the hardware NAKs and starts no packet. Only then
	// is CTR read, so a completed packet is taken (it may end the transfer) on a state the hardware cannot change any more. An idle endpoint
	// gets DATA0 and NAK. An active transfer restarts from the first packet the host has not acknowledged (txConfirmed): both buffers are
	// filled again, buffer 0 first, and DATA0 is sent from buffer 0. A release made by the completion is taken back again before the refill.
	// No transaction of this endpoint may be on the wire while this runs: the host sends CLEAR_FEATURE as a control transfer, so no bulk
	// transaction is on the bus at that point.
	void ClearDoubleBufferIn(uint8 number) {
		EndpointState& ep = endpoints[number];
		TakeBackIn(number);
		if (ep.txActive && (ReadEpr(number) & UsbFsdevEpr::CtrTx) != 0) {
			HandleInCompletion(number);
			TakeBackIn(number);
		}

		if (!ep.txActive) {
			ep.txHasPrefilled = false;
			EprWrite(number, 0, static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx), 0);
			EprWrite(number, 0, UsbFsdevEpr::TxStatus, UsbFsdevEpr::TxNak);
			return;
		}

		ep.txQueued = ep.txConfirmed;
		ep.txZeroLengthQueued = false;
		LoadDoubleBufferIn(number, false);
	}


	// ClearStall() of a double-buffered OUT endpoint. The armed buffer is taken back first: DTOG_TX equal to DTOG_RX is a buffer
	// conflict, so the hardware NAKs and stores no packet. Only then is CTR read, and a completed packet still pending is taken.
	// A packet taken while no transfer is active is held in the buffer it is in, so the toggle reset below does not lose its place.
	// An idle endpoint gets DATA0 and NAK. An active transfer gives buffer 0 to the hardware: DTOG_RX 0 selects buffer 0 with
	// DATA0, and DTOG_TX 1 (SW_BUF) hands it over. The precondition of ClearDoubleBufferIn() applies here too.
	void ClearDoubleBufferOut(uint8 number) {
		EndpointState& ep = endpoints[number];
		uint16 epr = ReadEpr(number);
		uint16 takeBack = (epr & UsbFsdevEpr::DtogRx) != 0 ? UsbFsdevEpr::DtogTx : static_cast<uint16>(0);
		EprWrite(number, 0, UsbFsdevEpr::DtogTx, takeBack);
		if ((ReadEpr(number) & UsbFsdevEpr::CtrRx) != 0) {
			HandleOutCompletion(number);
		}

		if (!ep.rxActive) {
			EprWrite(number, 0, static_cast<uint16>(UsbFsdevEpr::DtogRx | UsbFsdevEpr::DtogTx), 0);
			EprWrite(number, 0, UsbFsdevEpr::RxStatus, UsbFsdevEpr::RxNak);
			return;
		}

		EprWrite(number, 0, static_cast<uint16>(UsbFsdevEpr::DtogRx | UsbFsdevEpr::DtogTx), UsbFsdevEpr::DtogTx);
		uint16 status = ep.rxStalled ? UsbFsdevEpr::RxStall : UsbFsdevEpr::RxValid;
		EprWrite(number, 0, UsbFsdevEpr::RxStatus, status);
	}


	// The next packet of an IN transfer, in the order the host reads them: the data in packet-size pieces, then the zero-length packet
	// when the transfer needs one. Returns false when nothing is left, and the caller completes the transfer.
	bool NextInChunk(uint8 number, std::span<const uint8>& chunk) {
		EndpointState& ep = endpoints[number];
		uint32 packetSize = ep.txPacketSize;
		if (ep.txQueued < ep.txSize) {
			uint32 remaining = ep.txSize - ep.txQueued;
			uint16 length = static_cast<uint16>(remaining < packetSize ? remaining : packetSize);
			chunk = ep.txData.subspan(ep.txQueued, length);
			ep.txQueued += length;
			return true;
		}

		bool zeroLengthNeeded = ep.txSize == 0 || (ep.txZeroLengthRequested && ep.txSize % packetSize == 0);
		if (zeroLengthNeeded && !ep.txZeroLengthQueued) {
			ep.txZeroLengthQueued = true;
			chunk = std::span<const uint8>();
			return true;
		}

		return false;
	}


	// Arms the next packet of a single-buffered IN transfer, or the zero-length packet when the transfer needs one. Returns false when
	// nothing is left: the caller completes the transfer.
	bool ArmNextIn(uint8 number) {
		std::span<const uint8> chunk;
		if (!NextInChunk(number, chunk)) {
			return false;
		}

		ArmIn(number, chunk);
		return true;
	}


	void FinishIn(uint8 number) {
		EndpointState& ep = endpoints[number];
		ep.txActive = false;
		// An isochronous endpoint has no NAK, so its STAT stays VALID from open (see ArmIsoIn()).
		if (ep.type != UsbEndpointType::Isochronous) {
			EprWrite(number, 0, UsbFsdevEpr::TxStatus, UsbFsdevEpr::TxNak);
		}

		if (number == 0 && pendingAddressValid) {
			WriteReg(UsbFsdevRegister::Daddr, static_cast<uint16>(UsbFsdevDaddr::Ef | pendingAddress));
			pendingAddressValid = false;
		}

		CallTransferComplete(UsbEndpoint::MakeIn(number), ep.txSize);
	}


	// A double-buffered endpoint keeps its STAT valid. The buffer conflict is what NAKs the next packet, so a packet that arrives after
	// the transfer is held for the next one (HandleDoubleBufferOutCompletion()). The HAL sets the STAT to NAK here instead
	// (HAL_PCD_EP_DB_Receive() in stm32f1xx_hal_pcd.c), which would stop that packet.
	void FinishOut(uint8 number) {
		EndpointState& ep = endpoints[number];
		ep.rxActive = false;
		if (!ep.doubleBuffer) {
			EprWrite(number, 0, UsbFsdevEpr::RxStatus, UsbFsdevEpr::RxNak);
		}

		CallTransferComplete(UsbEndpoint::MakeOut(number), ep.rxDone);
	}


	// True for the completion the fast path serves: CTR_TX of a double-buffered IN endpoint that is active and has a prefilled buffer, with
	// none of the flags that change the endpoints set. The ISTR fields are the read at entry, so no register is read to decide.
	bool IsFastInCompletion(uint16 istr) const {
		uint16 orderedFlags = static_cast<uint16>(UsbFsdevIstr::Reset | UsbFsdevIstr::Susp | UsbFsdevIstr::Wkup | UsbFsdevIstr::Err | UsbFsdevIstr::PmaOvr);
		if ((istr & orderedFlags) != 0 || (istr & UsbFsdevIstr::CorrectTransfer) == 0 || (istr & UsbFsdevIstr::Dir) != 0) {
			return false;
		}

		uint8 number = static_cast<uint8>(istr & UsbFsdevIstr::EpId);
		if (number >= Family::HardwareEndpointCount) {
			return false;
		}

		const EndpointState& ep = endpoints[number];
		return ep.doubleBuffer && ep.txActive && ep.txHasPrefilled;
	}


	// The fast path's service: one EPnR read, then the release write of HandleDoubleBufferInCompletion(). The CTR_TX check guards the case
	// where the ISTR fields and the endpoint disagree; the loop then serves whatever the controller shows.
	void ServeFastInCompletion(uint8 number) {
		uint16 epr = ReadEpr(number);
		if ((epr & UsbFsdevEpr::CtrTx) == 0) {
			return;
		}

		HandleDoubleBufferInCompletion(number, epr);
	}


	// A completion of an IN direction that is not open is only acknowledged. The flag may be left from before a close, and the endpoint
	// number may now be an OUT, whose COUNTs and toggles must not be touched by an IN handler.
	void HandleInCompletion(uint8 number) {
		if (!endpoints[number].txOpen) {
			EprWrite(number, UsbFsdevEpr::CtrTx, 0, 0);
			return;
		}

		if (endpoints[number].type == UsbEndpointType::Isochronous) {
			HandleIsoInCompletion(number);
			return;
		}

		if (endpoints[number].doubleBuffer) {
			HandleDoubleBufferInCompletion(number, ReadEpr(number));
			return;
		}

		EprWrite(number, UsbFsdevEpr::CtrTx, 0, 0);
		if (!endpoints[number].txActive) {
			return;
		}

		if (!ArmNextIn(number)) {
			FinishIn(number);
		}
	}


	// Double-buffered IN, a completion, given the EPnR value the caller has read (epr). The hardware sent the buffer DTOG_TX pointed to before
	// the ACK, and DTOG_TX now points to the buffer that holds the prefilled packet. The write that clears CTR_TX also releases the prefilled
	// buffer, and it comes before the copy into the freed buffer, so a host token that arrives during that copy is ACKed. With nothing
	// prefilled, the completion ends the transfer: it is the completion of the last packet, and the transfer completes after that packet was sent.
	// The release is built from epr, so it reads no register: DTOG_RX is the only toggle, and the STAT bits keep their write bits at 0.
	void HandleDoubleBufferInCompletion(uint8 number, uint16 epr) {
		EndpointState& ep = endpoints[number];
		uint16 known = KnownEpr(number, epr);
		uint16 stableBits = static_cast<uint16>(epr & UsbFsdevEpr::Stable);
		if (!ep.txActive) {
			WriteEprKnown(number, known, stableBits, UsbFsdevEpr::CtrTx, 0, 0);
			return;
		}

		bool prefilledIsBuffer1 = (epr & UsbFsdevEpr::DtogTx) != 0;
		ep.txConfirmed += static_cast<uint32>(ep.txArmed.size());
		if (!ep.txHasPrefilled) {
			WriteEprKnown(number, known, stableBits, UsbFsdevEpr::CtrTx, 0, 0);
			FinishIn(number);
			return;
		}

		// The release of the prefilled buffer: SW_BUF takes the value that differs from DTOG_TX, as in LoadDoubleBufferIn().
		uint16 release = prefilledIsBuffer1 ? static_cast<uint16>(0) : UsbFsdevEpr::DtogRx;
		WriteEprKnown(number, known, stableBits, UsbFsdevEpr::CtrTx, UsbFsdevEpr::DtogRx, release);
		ep.txArmed = ep.txPrefilled;
		ep.txHasPrefilled = false;
		std::span<const uint8> next;
		if (NextInChunk(number, next)) {
			// The buffer just sent is the other one, and it is free now.
			FillInBuffer(number, !prefilledIsBuffer1, next);
			ep.txPrefilled = next;
			ep.txHasPrefilled = true;
		}
	}


	// A completion of an OUT direction that is not open is only acknowledged. A closed OUT must not hold a packet for a later transfer, and an
	// isochronous one must not toggle DTOG_TX, which is the buffer select of the IN when the number is open as an IN.
	void HandleOutCompletion(uint8 number) {
		if (!endpoints[number].rxOpen) {
			EprWrite(number, UsbFsdevEpr::CtrRx, 0, 0);
			return;
		}

		if (endpoints[number].doubleBuffer) {
			HandleDoubleBufferOutCompletion(number);
			return;
		}

		EprWrite(number, UsbFsdevEpr::CtrRx, 0, 0);
		EndpointState& ep = endpoints[number];
		if (!ep.rxActive) {
			return;
		}

		uint32 count = ReadBd(number, UsbFsdevBuffer::CountRx) & UsbFsdevBuffer::CountMask;
		uint32 room = static_cast<uint32>(ep.rxBuffer.size()) - ep.rxDone;
		if (count > room) {
			CallError(Error::DataOverrun);
			FinishOut(number);
			return;
		}

		CopyFromPma(ep.pmaRx, ep.rxBuffer.subspan(ep.rxDone, count));
		ep.rxDone += count;
		bool complete = count < ep.rxPacketSize || ep.rxDone == ep.rxBuffer.size();
		if (complete) {
			FinishOut(number);
			return;
		}

		ArmOut(number);
	}


	// Double-buffered OUT, a completion. After the ACK the hardware filled buffer !DTOG_RX, and DTOG_RX now points to the buffer it fills next.
	// That next buffer goes back to the hardware in the same write that clears CTR_RX (DTOG_TX takes the value that differs from DTOG_RX), and
	// the copy out of the packet follows, so a packet that arrives during the copy is accepted. With no transfer active the packet is held: the
	// next buffer is not handed back, so the endpoint NAKs until StartOutTransfer(). The overrun is checked before the hand-back, so a
	// refused packet is never released to the hardware.
	void HandleDoubleBufferOutCompletion(uint8 number) {
		EndpointState& ep = endpoints[number];
		if (ep.type == UsbEndpointType::Isochronous) {
			HandleIsoOutCompletion(number);
			return;
		}

		uint16 epr = ReadEpr(number);
		bool received1 = (epr & UsbFsdevEpr::DtogRx) == 0;
		uint32 count = ReadBd(number, received1 ? UsbFsdevBuffer::CountRx : UsbFsdevBuffer::CountTx) & UsbFsdevBuffer::CountMask;
		if (!ep.rxActive) {
			EprWrite(number, UsbFsdevEpr::CtrRx, 0, 0);
			ep.rxHeld = true;
			ep.rxHeldBuffer1 = received1;
			ep.rxHeldCount = count;
			return;
		}

		uint32 room = static_cast<uint32>(ep.rxBuffer.size()) - ep.rxDone;
		if (count > room) {
			EprWrite(number, UsbFsdevEpr::CtrRx, 0, 0);
			CallError(Error::DataOverrun);
			FinishOut(number);
			return;
		}

		uint16 handBack = (epr & UsbFsdevEpr::DtogRx) != 0 ? static_cast<uint16>(0) : UsbFsdevEpr::DtogTx;
		EprWrite(number, UsbFsdevEpr::CtrRx, UsbFsdevEpr::DtogTx, handBack);
		CopyFromPma(received1 ? ep.pmaRx : ep.pmaTx, ep.rxBuffer.subspan(ep.rxDone, count));
		ep.rxDone += count;
		bool complete = count < ep.rxPacketSize || ep.rxDone == ep.rxBuffer.size();
		if (complete) {
			FinishOut(number);
		}
	}


	// Copies the packet that arrived before the transfer started into the new transfer. Returns true when that packet ended the transfer.
	// The completion is then reported from here, before StartOutTransfer() returns. The held buffer is free after the copy; the other buffer
	// is handed back by the caller when the transfer goes on (ArmOut()).
	bool DeliverHeldOut(uint8 number) {
		EndpointState& ep = endpoints[number];
		ep.rxHeld = false;
		uint32 count = ep.rxHeldCount;
		if (count > ep.rxBuffer.size()) {
			CallError(Error::DataOverrun);
			FinishOut(number);
			return true;
		}

		CopyFromPma(ep.rxHeldBuffer1 ? ep.pmaRx : ep.pmaTx, ep.rxBuffer.subspan(0, count));
		ep.rxDone = count;
		bool complete = count < ep.rxPacketSize || ep.rxDone == ep.rxBuffer.size();
		if (complete) {
			FinishOut(number);
		}

		return complete;
	}


	uint16 ReadBd(uint8 number, uint32 field) const {
		return ReadPma(UsbFsdevBuffer::Table + number * UsbFsdevBuffer::EntrySize + field);
	}


	// A SETUP abandons the endpoint 0 transfers without events and clears the endpoint 0 halt. A completion the hardware
	// finished before the SETUP is reported first; the rest are dropped.
	void HandleSetup() {
		// Copy the SETUP before the pending IN completion runs: its callback can arm endpoint 0 OUT, and the next host packet
		// would then overwrite the SETUP bytes in the buffer.
		UsbSetupBytes setup;
		CopyFromPma(endpoints[0].pmaRx, std::span<uint8>(setup.bytes, UsbSetupBytes::Size));
		if ((ReadEpr(0) & UsbFsdevEpr::CtrTx) != 0) {
			HandleInCompletion(0);
		}

		EndpointState& ep0 = endpoints[0];
		ep0.txActive = false;
		ep0.rxActive = false;
		ep0.txStalled = false;
		ep0.rxStalled = false;
		pendingAddressValid = false;
		uint16 statusBits = static_cast<uint16>(UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus);
		uint16 nakBits = static_cast<uint16>(UsbFsdevEpr::TxNak | UsbFsdevEpr::RxNak);
		EprWrite(0, UsbFsdevEpr::CtrRx, statusBits, nakBits);
		CallSetup(setup);
	}


	// Serves one endpoint direction with a pending transfer flag. Returns false when no flag is set.
	bool HandleCorrectTransfer() {
		uint16 istr = ReadIstr();
		uint8 number = static_cast<uint8>(istr & UsbFsdevIstr::EpId);
		bool inDirection = (istr & UsbFsdevIstr::Dir) == 0;
		uint16 epr = ReadEpr(number);
		bool txPending = (epr & UsbFsdevEpr::CtrTx) != 0;
		bool rxPending = (epr & UsbFsdevEpr::CtrRx) != 0;
		if (inDirection && txPending) {
			HandleInCompletion(number);
			return true;
		}

		if (rxPending) {
			if ((epr & UsbFsdevEpr::Setup) != 0) {
				HandleSetup();
			} else {
				HandleOutCompletion(number);
			}

			return true;
		}

		if (txPending) {
			HandleInCompletion(number);
			return true;
		}

		return false;
	}


	void HandleBusReset() {
		CloseAllEndpoints();
		EndpointState& ep0 = endpoints[0];
		ep0.txOpen = true;
		ep0.rxOpen = true;
		ep0.txActive = false;
		ep0.rxActive = false;
		ep0.txStalled = false;
		ep0.rxStalled = false;
		ep0.doubleBuffer = false;
		ep0.type = UsbEndpointType::Control;
		ep0.txPacketSize = ControlMaxPacketSize;
		ep0.rxPacketSize = ControlMaxPacketSize;
		pendingAddressValid = false;
		suspended = false;
		resumeTicksLeft = 0;
		if (suspendMaskTicksLeft != 0) {
			ReleaseSuspendMask();
		}

		uint16 resumeBits = static_cast<uint16>(UsbFsdevCntr::Resume | UsbFsdevCntr::EsofM);
		uint16 lowPowerBits = static_cast<uint16>(UsbFsdevCntr::FSusp | UsbFsdevCntr::LpMode);
		SetCntrBits(0, static_cast<uint16>(resumeBits | lowPowerBits));
		WriteReg(UsbFsdevRegister::Daddr, UsbFsdevDaddr::Ef);
		WriteBd(0, UsbFsdevBuffer::AddrTx, ep0.pmaTx);
		WriteBd(0, UsbFsdevBuffer::CountTx, 0);
		WriteBd(0, UsbFsdevBuffer::AddrRx, ep0.pmaRx);
		WriteBd(0, UsbFsdevBuffer::CountRx, EncodeReceiveCount(ControlMaxPacketSize));
		uint16 statusBits = static_cast<uint16>(UsbFsdevEpr::TxStatus | UsbFsdevEpr::RxStatus);
		uint16 dtogBits = static_cast<uint16>(UsbFsdevEpr::DtogTx | UsbFsdevEpr::DtogRx);
		uint16 nakBits = static_cast<uint16>(UsbFsdevEpr::TxNak | UsbFsdevEpr::RxNak);
		EprWriteStable(0, UsbFsdevEpr::TypeControl, 0, static_cast<uint16>(statusBits | dtogBits), nakBits);
		CallBusReset(UsbSpeed::Full);
	}


	// The controller expects FSUSP set before the SUSP flag is cleared, so the flag is cleared here and not in IrqHandler().
	// (stm32f1xx_hal_pcd.c, HAL_PCD_IRQHandler(), SUSP branch, lines 1389-1424: FSUSP is set at line 1420 before the flag is
	// cleared at line 1423.)
	void HandleSuspend() {
		suspended = true;
		ClearPendingResume();
		SetCntrBits(static_cast<uint16>(UsbFsdevCntr::FSusp | UsbFsdevCntr::LpMode), 0);
		ClearIstr(UsbFsdevIstr::Susp);
		CallSuspend();
	}


	// ES096 2.12.1 (ES0340 2.15.1): a RESUME signal that no EOP or reset ended stays pending, and the peripheral raises WKUP at once
	// when FSUSP is set, which costs power. A software reset (FRES) clears it, so the reset is made before FSUSP. FRES resets the
	// endpoint registers and the function address (RM0008 sections 23.5.1 and 23.5.2, the USB_CNTR, USB_DADDR and USB_EPnR descriptions), so both are
	// read first and written back. The CTR bits of the endpoint registers survive FRES; they are written as 1, which leaves them.
	// The RESET flag that FRES raises is cleared here, so the core is not told of a bus reset. The wait for that flag is bounded.
	void ClearPendingResume() {
		uint16 endpointValues[Family::HardwareEndpointCount];
		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			endpointValues[number] = ReadReg(UsbFsdevRegister::EpBase + 4U * number);
		}

		uint16 address = ReadReg(UsbFsdevRegister::Daddr);
		SetCntrBits(UsbFsdevCntr::FRes, 0);
		SetCntrBits(0, UsbFsdevCntr::FRes);
		for (uint32 poll = 0; poll < ResetFlagPollLimit && (ReadIstr() & UsbFsdevIstr::Reset) == 0; ++poll) {
		}

		ClearIstr(UsbFsdevIstr::Reset);
		WriteReg(UsbFsdevRegister::Daddr, address);
		uint16 ctrBits = static_cast<uint16>(UsbFsdevEpr::CtrRx | UsbFsdevEpr::CtrTx);
		for (uint32 number = 0; number < Family::HardwareEndpointCount; ++number) {
			WriteReg(UsbFsdevRegister::EpBase + 4U * number, static_cast<uint16>(endpointValues[number] | ctrBits));
		}
	}


	// Ends the SUSP mask of ES096 2.12.2 before its time, or when it runs out. The SUSP flag that came up during the mask is cleared with
	// it, so the interrupt does not fire for a suspend that the host did not start.
	void ReleaseSuspendMask() {
		suspendMaskTicksLeft = 0;
		ClearIstr(UsbFsdevIstr::Susp);
		SetCntrBits(static_cast<uint16>(UsbFsdevCntr::SuspM), 0);
	}


	void HandleWakeup() {
		SetCntrBits(0, static_cast<uint16>(UsbFsdevCntr::FSusp | UsbFsdevCntr::LpMode));
		if (resumeTicksLeft != 0) {
			resumeTicksLeft = 0;
			SetCntrBits(0, static_cast<uint16>(UsbFsdevCntr::Resume | UsbFsdevCntr::EsofM));
		}

		if (suspendMaskTicksLeft != 0) {
			ReleaseSuspendMask();
		}

		suspended = false;
		CallResume();
	}


	void HandleExpectedSof() {
		if (suspendMaskTicksLeft != 0) {
			suspendMaskTicksLeft--;
			if (suspendMaskTicksLeft == 0) {
				ReleaseSuspendMask();
			}
		}

		if (resumeTicksLeft == 0) {
			return;
		}

		resumeTicksLeft--;
		if (resumeTicksLeft == 0) {
			SetCntrBits(0, static_cast<uint16>(UsbFsdevCntr::Resume | UsbFsdevCntr::EsofM));
			suspended = false;
			CallResume();
		}
	}
};
