#pragma once
#include <VHAL.h>
#include <Adapter/Port/STM32/F1/USBFsdevF1.h>
#include <Adapter/Port/STM32/F1/USBFsdevF1Limits.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <functional>
#include <span>


// The answer of the controller to one token, as the host sees it. None is no answer at all (a disabled endpoint).
enum class SimHandshake : uint8 {
	None,
	Ack,
	Nak,
	Stall
};


// The family the port is instantiated with. The register hooks forward to the simulated controller, and PmaBase is the packet
// memory of that controller (set by SimFsdevF1Controller::Reset()). The test hooks choose the RCC bits the port reads: the USB
// clock, and the CAN1 clock that makes the packet memory belong to the CAN.
struct SimFsdevF1Family {
	static inline uintptr_t PmaBase = 0;
	static constexpr uint32 PmaSize = USBFsdevF1Limits::PmaSize;
	static constexpr uint32 PmaElementStride = USBFsdevF1Limits::PmaElementStride;
	static constexpr uint8 HardwareEndpointCount = USBFsdevF1Limits::HardwareEndpointCount;
	// Test hook. The USB clock is on by default, and the CAN1 clock off.
	static inline bool usbClockEnabled = true;
	static inline bool canClockEnabled = false;


	static bool IsClockEnabled() {
		return usbClockEnabled;
	}


	static bool IsSharedSramInUse() {
		return canClockEnabled;
	}


	// Test hooks for the reset of the instance: the count of resets, and a callback that runs at each reset, so a test can read the
	// port's state at that moment.
	static inline uint32 resetCount = 0;
	static inline std::function<void()> onReset;


	static void ResetPeripheral() {
		resetCount++;
		if (onReset) {
			onReset();
		}
	}


	static uint16 ReadRegister(uintptr_t address);
	static void WriteRegister(uintptr_t address, uint16 value);
};


// Software model of the F1 fsdev block for the host tests on the PC. The port reaches it through the register hooks of
// SimFsdevF1Family, so every EPnR write is applied with the controller's own rules, and every read shows what the controller
// shows. The buffer table is read and written by both sides.
//
// The packet memory is 512 bytes of halfwords, and the CPU sees halfword k at PmaBase + 4 * k (USBFsdevF1Limits.h). The array holds
// the 32-bit words of that layout, and PacketByte() gives the byte of a packet memory offset: byte n is the low byte of halfword
// n / 2 when n is even, and the high byte when it is odd.
//
// The rules are those of the USB chapter of RM0008 (STM32F103, section 23) and of the HAL sources in Periphery/Adapter/Port/STM32/F1/Drivers/HAL/Src/
// stm32f1xx_hal_pcd.c and Periphery/Adapter/Port/STM32/F1/Drivers/HAL/Inc/stm32f1xx_hal_pcd.h. The comment at each rule names its source.
class SimFsdevF1Controller {
public:
	// The peripheral base the port is given. Only offsets are added to it; nothing is read from this address.
	static constexpr uintptr_t RegisterBase = 0x40005C00;
	static constexpr uint8 EndpointCount = 8;
	static constexpr uint32 PacketMemorySize = 512;

	// Packet memory, shared with the port through SimFsdevF1Family::PmaBase. Its contents are not reset by the port.
	alignas(4) uint8 packetMemory[PacketMemorySize / 2U * USBFsdevF1Limits::PmaElementStride] = {};
	// OUT packets the controller ACKed and dropped because their PID was not the expected one.
	uint32 discardedOutPackets = 0;
	// Isochronous OUT packets longer than their block. The block takes the first bytes and the rest is not written (see OutToken()).
	uint32 oversizedOutPackets = 0;
	// IN packets longer than the span the caller gave InToken(), which the copy cut to that span.
	uint32 oversizedInPackets = 0;
	// The frame number the controller shows in FNR. A test sets it, and the port reads it at a start-of-frame interrupt.
	uint16 frameNumber = 0;
	// Accesses to an offset the F1 block does not have (the G4 BCDR at 0x58, for one). A port that touches one fails the tests.
	uint32 unknownRegisterAccesses = 0;
	// Resets the port forced with FRES (ForceReset()).
	uint32 forcedResets = 0;
	// Register accesses the port has made since ResetAccessCounts(). Reads and writes are counted apart, so a test can count the
	// accesses the port makes before one of its writes.
	uint32 registerReads = 0;
	uint32 registerWrites = 0;
	// Test hook, null in normal use. Runs at the start of each EPnR write, before the write is applied, so a test can let a token
	// complete between the port's read of EPnR and its write.
	void (*beforeEprWrite)() = nullptr;
	// Test hook, null in normal use. Runs after an EPnR write is applied. The port spends time between two of its register accesses
	// (the copy of a packet, for one), and a test uses this hook to let a host token arrive in that time.
	void (*afterEprWrite)() = nullptr;


private:
	static constexpr uint32 EndpointRegisterEnd = 4U * EndpointCount;
	static constexpr uint16 EprMaskToggle = static_cast<uint16>(USBFsdevEpr::DtogRx | USBFsdevEpr::DtogTx | USBFsdevEpr::RxStatus | USBFsdevEpr::TxStatus);
	static constexpr uint16 EprMaskCtr = static_cast<uint16>(USBFsdevEpr::CtrRx | USBFsdevEpr::CtrTx);
	static constexpr uint16 EprMaskStatus = static_cast<uint16>(USBFsdevEpr::RxStatus | USBFsdevEpr::TxStatus);

	// The EPnR values as the hardware holds them. The STAT bits here are the real ones, never the masked read.
	uint16 epr[EndpointCount] = {};
	// The flags of ISTR that software clears (reset, suspend, and so on). CTR, EP_ID and DIR are computed from the EPnR.
	uint16 istrFlags = 0;
	uint16 cntr = 0;
	uint16 daddr = 0;
	uint16 btable = 0;


public:
	// Empties the controller and the packet memory. The port is created after this, so its registers start from here.
	void Reset() {
		std::memset(packetMemory, 0, sizeof(packetMemory));
		std::memset(epr, 0, sizeof(epr));
		istrFlags = 0;
		cntr = 0;
		daddr = 0;
		btable = 0;
		unknownRegisterAccesses = 0;
		forcedResets = 0;
		discardedOutPackets = 0;
		oversizedOutPackets = 0;
		oversizedInPackets = 0;
		frameNumber = 0;
		beforeEprWrite = nullptr;
		afterEprWrite = nullptr;
		ResetAccessCounts();
		SimFsdevF1Family::PmaBase = reinterpret_cast<uintptr_t>(packetMemory);
	}


	// Clears the register access counts, so a test counts from the point it chooses.
	void ResetAccessCounts() {
		registerReads = 0;
		registerWrites = 0;
	}


	// The controller raises ISTR flags by itself: RESET on a bus reset (RM0008 section 23.5.1, USB_ISTR; the HAL serves it in HAL_PCD_IRQHandler(),
	// stm32f1xx_hal_pcd.c). A test raises them here and the port's IrqHandler() serves them, as it does on the hardware.
	void RaiseIstrFlags(uint16 flags) {
		istrFlags = static_cast<uint16>(istrFlags | flags);
	}


	// The DATA PID the next packet on an address carries: DTOG_TX for IN, DTOG_RX for OUT (true is DATA1). On an isochronous endpoint the same
	// bit selects the buffer the next packet uses; it is not a PID, and the model asserts none for it.
	bool GetDataToggle(uint8 address) const {
		uint8 number = USBEndpoint::Number(address);
		if (USBEndpoint::IsIn(address)) {
			return (epr[number] & USBFsdevEpr::DtogTx) != 0;
		}

		return (epr[number] & USBFsdevEpr::DtogRx) != 0;
	}


	// One IN token from the host. The controller sends the packet of the buffer DTOG_TX selects, with that buffer's COUNT: a COUNT of 0 is a
	// zero-length packet. In double-buffer mode the buffer is DTOG_TX (ADDR_RX for buffer 1). The host always ACKs, so the ACK effects are applied
	// here: CTR_TX is set, DTOG_TX toggles, and a single-buffered bulk endpoint goes to NAK. packet takes the largest packet the endpoint can, and a longer one is cut to its size (oversizedInPackets). The endpoint can
	// send (1023 bytes for an isochronous one). The rules for an isochronous endpoint are the isochronous model of USBDeviceAdapter.h, applied
	// here without the port: the token is always answered, with EP_KIND and SW_BUF ignored, and no PID is returned for it. The token is Ack in
	// every case but a disabled endpoint, which gives None (no answer at all). A stalled isochronous endpoint cannot occur: the port never stalls one.
	SimHandshake InToken(uint8 number, std::span<uint8> packet, uint32& length, bool& dataOne) {
		length = 0;
		dataOne = false;
		uint16 value = epr[number];
		uint16 status = static_cast<uint16>(value & USBFsdevEpr::TxStatus);
		if (status == USBFsdevEpr::TxStall) {
			return SimHandshake::Stall;
		}

		if (status == USBFsdevEpr::TxDisabled) {
			return SimHandshake::None;
		}

		bool doubleBuffer = IsDoubleBuffered(value);
		bool isochronous = IsIsochronous(value);
		// The hardware NAKs while the software owns the buffer: DTOG_TX equal to SW_BUF (DTOG_RX) is the buffer conflict. That is a bulk rule.
		if (!isochronous && (status == USBFsdevEpr::TxNak || (doubleBuffer && IsConflict(value)))) {
			return SimHandshake::Nak;
		}

		// The buffer is the one DTOG_TX selects. A single-buffered bulk endpoint always uses buffer 0.
		bool buffer1 = (isochronous || doubleBuffer) && (value & USBFsdevEpr::DtogTx) != 0;
		uint16 address = ReadBdWord(number, buffer1 ? USBFsdevBuffer::AddrRx : USBFsdevBuffer::AddrTx);
		uint16 countField = ReadBdWord(number, buffer1 ? USBFsdevBuffer::CountRx : USBFsdevBuffer::CountTx);
		uint32 count = countField & USBFsdevBuffer::CountMask;
		// The copy stops at the end of the span. A packet longer than the span is cut to it and counted, so the caller sees the length it got.
		std::size_t copied = std::min<std::size_t>(count, packet.size());
		if (copied != 0) {
			ReadPacket(address, packet.data(), copied);
		}

		if (copied < count) {
			oversizedInPackets++;
		}

		length = static_cast<uint32>(copied);
		// No PID is modelled for an isochronous packet, so dataOne stays false there and means nothing.
		dataOne = !isochronous && (value & USBFsdevEpr::DtogTx) != 0;
		epr[number] = static_cast<uint16>(epr[number] ^ USBFsdevEpr::DtogTx);
		epr[number] = static_cast<uint16>(epr[number] | USBFsdevEpr::CtrTx);
		// A valid transaction clears SETUP, which the hardware sets only for a SETUP token (RM0008, USB chapter).
		epr[number] = static_cast<uint16>(epr[number] & ~USBFsdevEpr::Setup);
		if (!isochronous && !doubleBuffer) {
			SetStatus(number, USBFsdevEpr::TxStatus, USBFsdevEpr::TxNak);
		}

		return SimHandshake::Ack;
	}


	// One OUT packet from the host, with the PID the host sends. The controller stores the packet in the buffer of DTOG_RX and
	// accepts it only when the PID is DTOG_RX (USB 2.0 section 8.6.4). A packet with another PID is ACKed and discarded. In
	// double-buffer mode buffer 0 is ADDR_TX (DTOG_RX 0) and buffer 1 is ADDR_RX (DTOG_RX 1); a single-buffered bulk endpoint uses
	// ADDR_RX. After an accepted packet CTR_RX is set and DTOG_RX toggles; a single-buffered bulk endpoint goes to NAK.
	// An isochronous endpoint stores every packet in the buffer DTOG_RX selects, whatever SW_BUF and the armed transfer are, and
	// no PID is checked. A packet longer than that buffer's block is not written past the block, and it is counted in oversizedOutPackets.
	// The COUNT of such a packet is not established on the hardware; this model writes the length the host sent, so the port sees it as
	// too large for its block and drops it.
	SimHandshake OutToken(uint8 number, std::span<const uint8> data, bool dataOne) {
		uint16 value = epr[number];
		uint16 status = static_cast<uint16>(value & USBFsdevEpr::RxStatus);
		if (status == USBFsdevEpr::RxStall) {
			return SimHandshake::Stall;
		}

		if (status == USBFsdevEpr::RxDisabled) {
			return SimHandshake::None;
		}

		bool doubleBuffer = IsDoubleBuffered(value);
		bool isochronous = IsIsochronous(value);
		// The NAK of a single-buffered endpoint and the buffer conflict of a double-buffered one are bulk rules. An isochronous endpoint has neither.
		if (!isochronous && (status == USBFsdevEpr::RxNak || (doubleBuffer && IsConflict(value)))) {
			return SimHandshake::Nak;
		}

		bool buffer0 = (isochronous || doubleBuffer) && (value & USBFsdevEpr::DtogRx) == 0;
		uint16 address = ReadBdWord(number, buffer0 ? USBFsdevBuffer::AddrTx : USBFsdevBuffer::AddrRx);
		uint16 countField = ReadBdWord(number, buffer0 ? USBFsdevBuffer::CountTx : USBFsdevBuffer::CountRx);
		if (!isochronous && dataOne != ((value & USBFsdevEpr::DtogRx) != 0)) {
			discardedOutPackets++;
			return SimHandshake::Ack;
		}

		std::size_t stored = data.size();
		if (isochronous && stored > BlockSizeOf(countField)) {
			oversizedOutPackets++;
			stored = BlockSizeOf(countField);
		}

		if (stored != 0) {
			WritePacket(address, data.data(), stored);
		}

		uint16 count = static_cast<uint16>(data.size());
		WriteBdWord(number, buffer0 ? USBFsdevBuffer::CountTx : USBFsdevBuffer::CountRx, static_cast<uint16>((countField & ~USBFsdevBuffer::CountMask) | count));
		epr[number] = static_cast<uint16>(epr[number] | USBFsdevEpr::CtrRx);
		// A valid transaction clears SETUP, which the hardware sets only for a SETUP token (RM0008, USB chapter).
		epr[number] = static_cast<uint16>(epr[number] & ~USBFsdevEpr::Setup);
		epr[number] = static_cast<uint16>(epr[number] ^ USBFsdevEpr::DtogRx);
		if (!isochronous && !doubleBuffer) {
			SetStatus(number, USBFsdevEpr::RxStatus, USBFsdevEpr::RxNak);
		}

		return SimHandshake::Ack;
	}


	// The packet memory offset of the TX buffer of an endpoint number, read from its buffer table entry.
	uint16 TxBufferAddress(uint8 number) const {
		return ReadBdWord(number, USBFsdevBuffer::AddrTx);
	}


	// The device address the controller answers at (DADDR, RM0008). The port writes it at the status stage of SET_ADDRESS.
	uint8 DeviceAddress() const {
		return static_cast<uint8>(daddr & USBFsdevDaddr::AddressMask);
	}


	// True while the controller drives resume signalling (CNTR RESUME). The port sets it in RemoteWakeup() and clears it after its ESOF ticks.
	bool ResumeSignalling() const {
		return (cntr & USBFsdevCntr::Resume) != 0;
	}


	// One SETUP token from the host on endpoint 0. The controller stores the bytes in the RX buffer of endpoint 0, sets SETUP and CTR_RX,
	// and holds both directions at NAK until the software answers (RM0008, USB chapter). The token is always ACKed while the RX side is
	// enabled, and no answer is given while it is disabled.
	SimHandshake SetupToken(std::span<const uint8> setup) {
		if ((epr[0] & USBFsdevEpr::RxStatus) == USBFsdevEpr::RxDisabled) {
			return SimHandshake::None;
		}

		uint16 address = ReadBdWord(0, USBFsdevBuffer::AddrRx);
		uint16 countField = ReadBdWord(0, USBFsdevBuffer::CountRx);
		WritePacket(address, setup.data(), setup.size());
		WriteBdWord(0, USBFsdevBuffer::CountRx, static_cast<uint16>((countField & ~USBFsdevBuffer::CountMask) | setup.size()));
		epr[0] = static_cast<uint16>(epr[0] | USBFsdevEpr::Setup | USBFsdevEpr::CtrRx);
		// RM0008, USB_EPnR: "if the endpoint is defined as a control one, hardware clears this bit at the reception of a SETUP PID"
		// (DTOG_RX) and "hardware sets this bit to 1 at the reception of a SETUP PID" (DTOG_TX). The SETUP is DATA0, and its ACK
		// toggles DTOG_RX, so the next packet in either direction is DATA1 (USB 2.0 section 8.6.4).
		epr[0] = static_cast<uint16>(epr[0] & ~USBFsdevEpr::DtogRx);
		epr[0] = static_cast<uint16>(epr[0] | USBFsdevEpr::DtogTx);
		epr[0] = static_cast<uint16>(epr[0] ^ USBFsdevEpr::DtogRx);
		SetStatus(0, static_cast<uint16>(USBFsdevEpr::TxStatus | USBFsdevEpr::RxStatus), static_cast<uint16>(USBFsdevEpr::TxNak | USBFsdevEpr::RxNak));
		return SimHandshake::Ack;
	}


	// Register read, at the offset from RegisterBase.
	uint16 ReadRegister(uint32 offset) {
		registerReads++;
		if (offset < EndpointRegisterEnd) {
			return ReadEpr(static_cast<uint8>(offset / 4U));
		}

		if (offset == USBFsdevRegister::Cntr) {
			return cntr;
		}

		if (offset == USBFsdevRegister::Istr) {
			return ReadIstr();
		}

		if (offset == USBFsdevRegister::Daddr) {
			return daddr;
		}

		if (offset == USBFsdevRegister::Btable) {
			return btable;
		}

		if (offset == USBFsdevRegister::Fnr) {
			return frameNumber;
		}

		unknownRegisterAccesses++;
		return 0;
	}


	// Register write, at the offset from RegisterBase.
	void WriteRegister(uint32 offset, uint16 value) {
		registerWrites++;
		if (offset < EndpointRegisterEnd) {
			WriteEpr(static_cast<uint8>(offset / 4U), value);
			return;
		}

		if (offset == USBFsdevRegister::Cntr) {
			// FRES set by the port forces the reset of the USB peripheral, on its rising edge (ForceReset()).
			if ((value & USBFsdevCntr::FRes) != 0 && (cntr & USBFsdevCntr::FRes) == 0) {
				ForceReset();
			}

			cntr = value;
		} else if (offset == USBFsdevRegister::Istr) {
			// ISTR flags are cleared by writing 0 and kept by writing 1 (rc_w0).
			istrFlags = static_cast<uint16>(istrFlags & value);
		} else if (offset == USBFsdevRegister::Daddr) {
			daddr = value;
		} else if (offset == USBFsdevRegister::Btable) {
			btable = value;
		} else {
			unknownRegisterAccesses++;
		}
	}


private:
	static bool IsDoubleBuffered(uint16 value) {
		return (value & USBFsdevEpr::Kind) != 0;
	}


	// EP_TYPE of the endpoint register. An isochronous endpoint has no handshake and no data toggle PID (USB 2.0 section 5.6.4).
	static bool IsIsochronous(uint16 value) {
		return (value & USBFsdevEpr::Type) == USBFsdevEpr::TypeIsochronous;
	}


	// The block of an OUT buffer, from its COUNT_RX field (RM0008, USB chapter): BL_SIZE clear is 2-byte blocks, NUM_BLOCK times 2 bytes;
	// BL_SIZE set is 32-byte blocks, NUM_BLOCK plus one times 32 bytes. The port writes this field when it opens the endpoint.
	static uint32 BlockSizeOf(uint16 countField) {
		uint32 numBlock = (countField >> USBFsdevBuffer::NumBlockShift) & 0x1FU;
		if ((countField & USBFsdevBuffer::BlockSize32) != 0) {
			return (numBlock + 1U) * 32U;
		}

		return numBlock * 2U;
	}


	// A buffer conflict is DTOG_TX equal to SW_BUF (DTOG_RX). RM0008 names the conflict and masks the STAT reads during it.
	static bool IsConflict(uint16 value) {
		return ((value & USBFsdevEpr::DtogTx) != 0) == ((value & USBFsdevEpr::DtogRx) != 0);
	}


	// The EPnR read. RM0008: "the actual endpoint status will be masked as 10 (NAK) when a buffer conflict between the USB
	// peripheral and the application software is detected". The status the controller holds is not changed by the read. The masking is
	// a double-buffer rule, so an isochronous endpoint, whose STAT is always VALID, is read as it is.
	uint16 ReadEpr(uint8 number) const {
		uint16 value = epr[number];
		if (!IsIsochronous(value) && IsDoubleBuffered(value) && IsConflict(value)) {
			value = static_cast<uint16>((value & ~EprMaskStatus) | USBFsdevEpr::TxNak | USBFsdevEpr::RxNak);
		}

		return value;
	}


	// The EPnR write (RM0008, USB chapter). The address, type and kind are written as they are. CTR_RX and CTR_TX are cleared by
	// writing 0 and kept by writing 1 (rc_w0). DTOG and STAT are toggled by writing 1, so a write of 0 leaves them. SETUP is set by
	// the hardware only. The HAL uses the same writes (stm32f1xx_hal_pcd.h, PCD_CLEAR_RX_EP_CTR() line 697, PCD_SET_EP_TX_STATUS() line 541
	// and PCD_SET_EP_RX_STATUS() line 566).
	void WriteEpr(uint8 number, uint16 value) {
		if (beforeEprWrite != nullptr) {
			beforeEprWrite();
		}

		uint16 stored = epr[number];
		uint16 stable = static_cast<uint16>(value & USBFsdevEpr::Stable);
		uint16 ctr = static_cast<uint16>(stored & value & EprMaskCtr);
		uint16 setup = static_cast<uint16>(stored & USBFsdevEpr::Setup);
		uint16 toggled = static_cast<uint16>((stored ^ (value & EprMaskToggle)) & EprMaskToggle);
		epr[number] = static_cast<uint16>(stable | ctr | setup | toggled);
		if (afterEprWrite != nullptr) {
			afterEprWrite();
		}
	}


	// The reset that FRES forces (RM0008, USB_CNTR FRES, which is "exactly like a RESET signalling on the USB"): the endpoint registers lose
	// their state except the CTR bits, the function address is cleared, and ISTR shows RESET. The configuration registers keep their values.
	void ForceReset() {
		forcedResets++;
		for (uint8 number = 0; number < EndpointCount; ++number) {
			epr[number] = static_cast<uint16>(epr[number] & EprMaskCtr);
		}

		daddr = 0;
		istrFlags = static_cast<uint16>(istrFlags | USBFsdevIstr::Reset);
	}


	// Hardware status change (the controller itself, not a write from the port).
	void SetStatus(uint8 number, uint16 statusMask, uint16 status) {
		epr[number] = static_cast<uint16>((epr[number] & ~statusMask) | status);
	}


	// ISTR: CTR is set while any endpoint has a completed transfer. EP_ID is the first such endpoint, and DIR is 0 for an IN
	// completion (CTR_TX) and 1 for an OUT completion (CTR_RX), as the port reads them.
	uint16 ReadIstr() const {
		uint16 value = istrFlags;
		for (uint8 number = 0; number < EndpointCount; ++number) {
			uint16 ctr = static_cast<uint16>(epr[number] & EprMaskCtr);
			if (ctr == 0) {
				continue;
			}

			value = static_cast<uint16>(value | USBFsdevIstr::CorrectTransfer | number);
			if ((epr[number] & USBFsdevEpr::CtrTx) == 0) {
				value = static_cast<uint16>(value | USBFsdevIstr::Dir);
			}

			break;
		}

		return value;
	}


	// The buffer table entry of an endpoint: the packet memory offset of a field, which is the table base plus 8 per number.
	uint16 ReadBdWord(uint8 number, uint32 field) const {
		uint16 value = 0;
		ReadPacket(btable + number * USBFsdevBuffer::EntrySize + field, reinterpret_cast<uint8*>(&value), sizeof(value));
		return value;
	}


	void WriteBdWord(uint8 number, uint32 field, uint16 value) {
		WritePacket(btable + number * USBFsdevBuffer::EntrySize + field, reinterpret_cast<const uint8*>(&value), sizeof(value));
	}


	// The byte of a packet memory offset, as the CPU sees it: see the class comment.
	uint8 PacketByte(uint32 offset) const {
		return packetMemory[(offset / 2U) * USBFsdevF1Limits::PmaElementStride + (offset % 2U)];
	}


	void ReadPacket(uint32 offset, uint8* target, std::size_t count) const {
		for (std::size_t index = 0; index < count; ++index) {
			target[index] = PacketByte(offset + static_cast<uint32>(index));
		}
	}


	void WritePacket(uint32 offset, const uint8* source, std::size_t count) {
		for (std::size_t index = 0; index < count; ++index) {
			uint32 byteOffset = offset + static_cast<uint32>(index);
			packetMemory[(byteOffset / 2U) * USBFsdevF1Limits::PmaElementStride + (byteOffset % 2U)] = source[index];
		}
	}
};


inline SimFsdevF1Controller simFsdevF1;


inline uint16 SimFsdevF1Family::ReadRegister(uintptr_t address) {
	return simFsdevF1.ReadRegister(static_cast<uint32>(address - SimFsdevF1Controller::RegisterBase));
}


inline void SimFsdevF1Family::WriteRegister(uintptr_t address, uint16 value) {
	simFsdevF1.WriteRegister(static_cast<uint32>(address - SimFsdevF1Controller::RegisterBase), value);
}
