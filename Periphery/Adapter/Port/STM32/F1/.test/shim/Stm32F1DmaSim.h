#pragma once
// Register model of the DMA controllers of the STM32F1 for the host tests. It has the channel registers of RM0008 section 13.4
// (CCR, CNDTR, CPAR and CMAR per channel), the ISR and IFCR registers, and the LL functions and constants that DMAAdapterF1.h
// reaches, and nothing else. The names and signatures are those of the F1 LL and CMSIS headers.
//
// The model does not move data: a test sets the flags that the hardware would set and reads back what the adapter programmed.
// Writes to IFCR clear the matching bits of ISR, as the hardware does, and the last value written is kept for the tests. Every
// configuration write to an enabled channel is counted in simProtectedWrites, because the hardware ignores it or drops the run.
// Every IFCR write that sets a global flag bit (GIF) is counted in simGlobalFlagClears (ES096 section 2.4.1).
#include <System/System.h>


struct DMA_Channel_TypeDef {
	uint32 CCR = 0;
	uint32 CNDTR = 0;
	uint32 CPAR = 0;
	uint32 CMAR = 0;
};


struct DMA_TypeDef;


// Test state: the clock enables of AHBENR, the configuration writes that hit an enabled channel, and the IFCR writes that
// set a global flag.
inline uint32 simAhbEnabled = 0;
inline uint32 simProtectedWrites = 0;
inline uint32 simGlobalFlagClears = 0;

// The LL_DMA_DeInit calls: how many, and the controller and channel of the last one. simDeInitFails makes the next calls
// return ERROR, which the real function does only for a channel it does not have.
inline uint32 simDeInitCalls = 0;
inline DMA_TypeDef *simDeInitController = nullptr;
inline uint32 simDeInitChannel = 0;
inline bool simDeInitFails = false;


// The IFCR register: a write clears the ISR bits it names.
struct SimDmaIfcr {
	DMA_TypeDef *owner = nullptr;
	uint32 last = 0;

	SimDmaIfcr &operator=(uint32 value);
};


struct DMA_TypeDef {
	uint32 ISR = 0;
	SimDmaIfcr IFCR;
	// Channel n is channels[n - 1].
	DMA_Channel_TypeDef channels[7];

	DMA_TypeDef() {
		IFCR.owner = this;
	}

	DMA_TypeDef(const DMA_TypeDef &) = delete;
	DMA_TypeDef &operator=(const DMA_TypeDef &) = delete;
};


inline SimDmaIfcr &SimDmaIfcr::operator=(uint32 value) {
	// The GIF bit of channel n is bit 4 * (n - 1), so the mask holds one bit per channel.
	if ((value & 0x11111111U) != 0) {
		simGlobalFlagClears++;
	}

	last = value;
	owner->ISR &= ~value;
	return *this;
}


// The controllers as the umbrella header names them. DMA2 exists on the high-density and connectivity parts.
inline DMA_TypeDef simDma1;
inline DMA_TypeDef simDma2;
#define DMA1 (&simDma1)
#define DMA2 (&simDma2)


// CCR bits, with the values of the F1 CMSIS header.
#define DMA_CCR_EN           (1U << 0)
#define DMA_CCR_TCIE         (1U << 1)
#define DMA_CCR_HTIE         (1U << 2)
#define DMA_CCR_TEIE         (1U << 3)
#define DMA_CCR_DIR          (1U << 4)
#define DMA_CCR_CIRC         (1U << 5)
#define DMA_CCR_PINC         (1U << 6)
#define DMA_CCR_MINC         (1U << 7)
#define DMA_CCR_PSIZE        (3U << 8)
#define DMA_CCR_PSIZE_0      (1U << 8)
#define DMA_CCR_PSIZE_1      (2U << 8)
#define DMA_CCR_MSIZE        (3U << 10)
#define DMA_CCR_MSIZE_0      (1U << 10)
#define DMA_CCR_MSIZE_1      (2U << 10)
#define DMA_CCR_PL           (3U << 12)
#define DMA_CCR_PL_0         (1U << 12)
#define DMA_CCR_PL_1         (2U << 12)
#define DMA_CCR_MEM2MEM      (1U << 14)


// RCC clock bits of AHBENR, with the values of the F1 header.
#define LL_AHB1_GRP1_PERIPH_DMA1 (1U << 0)
#define LL_AHB1_GRP1_PERIPH_DMA2 (1U << 1)


// LL constants, with the values of the F1 LL header.
#define LL_DMA_CHANNEL_1                  0x00000001U
#define LL_DMA_CHANNEL_2                  0x00000002U
#define LL_DMA_CHANNEL_3                  0x00000003U
#define LL_DMA_CHANNEL_4                  0x00000004U
#define LL_DMA_CHANNEL_5                  0x00000005U
#define LL_DMA_CHANNEL_6                  0x00000006U
#define LL_DMA_CHANNEL_7                  0x00000007U
#define LL_DMA_DIRECTION_PERIPH_TO_MEMORY 0x00000000U
#define LL_DMA_DIRECTION_MEMORY_TO_PERIPH DMA_CCR_DIR
#define LL_DMA_DIRECTION_MEMORY_TO_MEMORY DMA_CCR_MEM2MEM
#define LL_DMA_MODE_NORMAL                0x00000000U
#define LL_DMA_MODE_CIRCULAR              DMA_CCR_CIRC
#define LL_DMA_PERIPH_INCREMENT           DMA_CCR_PINC
#define LL_DMA_PERIPH_NOINCREMENT         0x00000000U
#define LL_DMA_MEMORY_INCREMENT           DMA_CCR_MINC
#define LL_DMA_MEMORY_NOINCREMENT         0x00000000U
#define LL_DMA_PDATAALIGN_BYTE            0x00000000U
#define LL_DMA_PDATAALIGN_HALFWORD        DMA_CCR_PSIZE_0
#define LL_DMA_PDATAALIGN_WORD            DMA_CCR_PSIZE_1
#define LL_DMA_MDATAALIGN_BYTE            0x00000000U
#define LL_DMA_MDATAALIGN_HALFWORD        DMA_CCR_MSIZE_0
#define LL_DMA_MDATAALIGN_WORD            DMA_CCR_MSIZE_1
#define LL_DMA_PRIORITY_LOW               0x00000000U
#define LL_DMA_PRIORITY_MEDIUM            DMA_CCR_PL_0
#define LL_DMA_PRIORITY_HIGH              DMA_CCR_PL_1
#define LL_DMA_PRIORITY_VERYHIGH          DMA_CCR_PL


inline DMA_Channel_TypeDef &SimChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	return DMAx->channels[Channel - 1U];
}


inline void SimProtect(DMA_TypeDef *DMAx, uint32 Channel) {
	if ((SimChannel(DMAx, Channel).CCR & DMA_CCR_EN) != 0) {
		simProtectedWrites++;
	}
}


// Clears the register state of a controller and the test counters, as after a reset.
inline void SimResetDma(DMA_TypeDef *DMAx) {
	DMAx->ISR = 0;
	DMAx->IFCR.last = 0;
	for (DMA_Channel_TypeDef &channel : DMAx->channels) {
		channel = DMA_Channel_TypeDef{};
	}
	simAhbEnabled = 0;
	simProtectedWrites = 0;
	simGlobalFlagClears = 0;
	simDeInitCalls = 0;
	simDeInitController = nullptr;
	simDeInitChannel = 0;
	simDeInitFails = false;
}


// Sets the flag bits of a channel in ISR, as the hardware does on an event. offset is 0 for GIF, 1 for TCIF, 2 for HTIF, 3 for TEIF.
inline void SimRaiseFlag(DMA_TypeDef *DMAx, uint32 Channel, uint32 offset) {
	DMAx->ISR |= 1U << (4U * (Channel - 1U) + offset);
}


inline uint32 SimFlagBit(uint32 Channel, uint32 offset) {
	return 1U << (4U * (Channel - 1U) + offset);
}


// Normal-mode completion: the hardware raises TCIF and disables the channel when the count reaches zero.
inline void SimCompleteNormal(DMA_TypeDef *DMAx, uint32 Channel) {
	SimRaiseFlag(DMAx, Channel, 1);
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_EN;
	SimChannel(DMAx, Channel).CNDTR = 0;
}


inline uint32 LL_AHB1_GRP1_IsEnabledClock(uint32 Periphs) {
	return (simAhbEnabled & Periphs) == Periphs ? 1U : 0U;
}


inline void LL_DMA_EnableChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_EN;
}


inline void LL_DMA_DisableChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_EN;
}


inline uint32 LL_DMA_IsEnabledChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_EN) == DMA_CCR_EN ? 1U : 0U;
}


inline void LL_DMA_SetDataTransferDirection(DMA_TypeDef *DMAx, uint32 Channel, uint32 Direction) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~(DMA_CCR_DIR | DMA_CCR_MEM2MEM)) | Direction;
}


inline uint32 LL_DMA_GetMode(DMA_TypeDef *DMAx, uint32 Channel) {
	return SimChannel(DMAx, Channel).CCR & DMA_CCR_CIRC;
}


inline void LL_DMA_SetMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 Mode) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_CIRC) | Mode;
}


inline void LL_DMA_SetPeriphIncMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphOrM2MSrcIncMode) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_PINC) | PeriphOrM2MSrcIncMode;
}


inline void LL_DMA_SetMemoryIncMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryOrM2MDstIncMode) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_MINC) | MemoryOrM2MDstIncMode;
}


inline void LL_DMA_SetPeriphSize(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphOrM2MSrcDataSize) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_PSIZE) | PeriphOrM2MSrcDataSize;
}


inline void LL_DMA_SetMemorySize(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryOrM2MDstDataSize) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_MSIZE) | MemoryOrM2MDstDataSize;
}


inline void LL_DMA_SetChannelPriorityLevel(DMA_TypeDef *DMAx, uint32 Channel, uint32 Priority) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_PL) | Priority;
}


inline void LL_DMA_SetDataLength(DMA_TypeDef *DMAx, uint32 Channel, uint32 NbData) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CNDTR = NbData;
}


inline void LL_DMA_SetPeriphAddress(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphAddress) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CPAR = PeriphAddress;
}


inline void LL_DMA_SetMemoryAddress(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryAddress) {
	SimProtect(DMAx, Channel);
	SimChannel(DMAx, Channel).CMAR = MemoryAddress;
}


inline void LL_DMA_EnableIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_TCIE;
}


inline void LL_DMA_EnableIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_HTIE;
}


inline void LL_DMA_EnableIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_TEIE;
}


inline void LL_DMA_DisableIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_TCIE;
}


inline void LL_DMA_DisableIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_HTIE;
}


inline void LL_DMA_DisableIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_TEIE;
}


inline uint32 LL_DMA_IsEnabledIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_TCIE) == DMA_CCR_TCIE ? 1U : 0U;
}


inline uint32 LL_DMA_IsEnabledIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_HTIE) == DMA_CCR_HTIE ? 1U : 0U;
}


inline uint32 LL_DMA_IsEnabledIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_TEIE) == DMA_CCR_TEIE ? 1U : 0U;
}


// Resets one channel as the F1 LL source does: CCR, CNDTR, CPAR and CMAR are written to zero, and the global flag of the channel
// is cleared through IFCR, which clears the four flags of that channel (GIF, TCIF, HTIF and TEIF). The function has no
// all-channels path. It returns 0 for SUCCESS and 1 for ERROR, as the vendor enum does.
inline uint32 LL_DMA_DeInit(DMA_TypeDef *DMAx, uint32 Channel) {
	simDeInitCalls++;
	simDeInitController = DMAx;
	simDeInitChannel = Channel;

	if (simDeInitFails || Channel < LL_DMA_CHANNEL_1 || Channel > LL_DMA_CHANNEL_7) {
		return 1U;
	}

	SimChannel(DMAx, Channel) = DMA_Channel_TypeDef{};
	DMAx->IFCR = 0xFU << (4U * (Channel - 1U));
	return 0U;
}
