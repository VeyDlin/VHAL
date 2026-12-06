#pragma once
// Register model of the G0 USART for the host tests (RM0444, the USART section). It has the CMSIS bit names of the registers that
// UARTAdapterG0.h reaches, and the LL functions with their vendor signatures, and nothing else. The test puts a received byte in
// with SimUsartReceive(), which raises RXNE as the hardware does. Reading RDR clears RXNE. The transmitter is always empty, so a
// write is accepted at once. LL_USART_DeInit records the call and the CR1 the reset found, then resets only the instance it was
// given, as the vendor does through its own RCC reset bit.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>


// CR1 bits.
#define USART_CR1_UE        (1U << 0)
#define USART_CR1_RE        (1U << 2)
#define USART_CR1_TE        (1U << 3)
#define USART_CR1_RXNEIE    (1U << 5)
#define USART_CR1_TCIE      (1U << 6)
#define USART_CR1_TXEIE     (1U << 7)
#define USART_CR1_PEIE      (1U << 8)
#define USART_CR1_PS        (1U << 9)
#define USART_CR1_PCE       (1U << 10)
#define USART_CR1_M0        (1U << 12)
#define USART_CR1_OVER8     (1U << 15)
#define USART_CR1_FIFOEN    (1U << 29)

// CR2 bits.
#define USART_CR2_STOP_1    0x00000000U
#define USART_CR2_STOP_2    (2U << 12)

// CR3 bits.
#define USART_CR3_EIE       (1U << 0)
#define USART_CR3_RTSE      (1U << 8)
#define USART_CR3_CTSE      (1U << 9)

// ISR bits.
#define USART_ISR_PE        (1U << 0)
#define USART_ISR_FE        (1U << 1)
#define USART_ISR_NE        (1U << 2)
#define USART_ISR_ORE       (1U << 3)
#define USART_ISR_RXNE      (1U << 5)
#define USART_ISR_TC        (1U << 6)
#define USART_ISR_TXE       (1U << 7)
#define USART_ISR_REACK     (1U << 22)
#define USART_ISR_TEACK     (1U << 21)


// LL constants. The values are the register bits, as on the G0 device.
#define LL_USART_PRESCALER_DIV1         0x00000000U
#define LL_USART_DIRECTION_NONE         0x00000000U
#define LL_USART_DIRECTION_RX           USART_CR1_RE
#define LL_USART_DIRECTION_TX           USART_CR1_TE
#define LL_USART_DIRECTION_TX_RX        (USART_CR1_TE | USART_CR1_RE)
#define LL_USART_DATAWIDTH_7B           0x10000000U
#define LL_USART_DATAWIDTH_8B           0x00000000U
#define LL_USART_DATAWIDTH_9B           USART_CR1_M0
#define LL_USART_PARITY_NONE            0x00000000U
#define LL_USART_PARITY_EVEN            USART_CR1_PCE
#define LL_USART_PARITY_ODD             (USART_CR1_PCE | USART_CR1_PS)
#define LL_USART_STOPBITS_1             USART_CR2_STOP_1
#define LL_USART_STOPBITS_2             USART_CR2_STOP_2
#define LL_USART_HWCONTROL_NONE         0x00000000U
#define LL_USART_HWCONTROL_RTS          USART_CR3_RTSE
#define LL_USART_HWCONTROL_CTS          USART_CR3_CTSE
#define LL_USART_HWCONTROL_RTS_CTS      (USART_CR3_RTSE | USART_CR3_CTSE)
#define LL_USART_OVERSAMPLING_16        0x00000000U
#define LL_USART_OVERSAMPLING_8         USART_CR1_OVER8
#define LL_USART_FIFOTHRESHOLD_1_8      0x00000000U


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


struct USART_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 CR3 = 0;
	uint32 BRR = 0;
	uint32 ISR = 0;
	uint32 RDR = 0;
	uint32 TDR = 0;
};


struct LL_USART_InitTypeDef {
	uint32 PrescalerValue;
	uint32 BaudRate;
	uint32 DataWidth;
	uint32 StopBits;
	uint32 Parity;
	uint32 TransferDirection;
	uint32 HardwareFlowControl;
	uint32 OverSampling;
};


// Two instances, USART1 and USART2, so a test can check that a reset leaves the other one alone.
inline USART_TypeDef simUsart1;
inline USART_TypeDef simUsart2;
#define USART1 (&simUsart1)
#define USART2 (&simUsart2)


// The LPUART1 instance of a part that has one. IS_LPUART_INSTANCE is the vendor macro of the device header.
inline USART_TypeDef simLpuart1;
#define LPUART1 (&simLpuart1)
#define IS_LPUART_INSTANCE(INSTANCE) ((INSTANCE) == LPUART1)


// Each reset LL_USART_DeInit ran, in call order, and the CR1 of the instance as the reset found it.
inline std::vector<const USART_TypeDef *> simDeInitCalls;
inline uint32 simDeInitCr1AtReset = 0;

// Each reset LL_LPUART_DeInit ran, in call order.
inline std::vector<const USART_TypeDef *> simLpuartDeInitCalls;


inline USART_TypeDef *SimMutable(const USART_TypeDef *usart) {
	return const_cast<USART_TypeDef *>(usart);
}


// A byte arrives: RDR holds it and RXNE is raised, as the hardware does.
inline void SimUsartReceive(USART_TypeDef *usart, uint8 data) {
	usart->RDR = data;
	usart->ISR |= USART_ISR_RXNE;
}


// As the vendor, an instance that is not a USART is refused, with nothing reset: LPUART1 is not one of them.
inline ErrorStatus LL_USART_DeInit(const USART_TypeDef *usart) {
	if (usart != USART1 && usart != USART2) {
		return ERROR;
	}

	simDeInitCalls.push_back(usart);
	simDeInitCr1AtReset = usart->CR1;

	*SimMutable(usart) = USART_TypeDef();
	return SUCCESS;
}


// As the vendor, an instance that is not an LPUART is refused.
inline ErrorStatus LL_LPUART_DeInit(const USART_TypeDef *lpuart) {
	if (lpuart != LPUART1) {
		return ERROR;
	}

	simLpuartDeInitCalls.push_back(lpuart);

	*SimMutable(lpuart) = USART_TypeDef();
	return SUCCESS;
}


inline ErrorStatus LL_USART_Init(USART_TypeDef *usart, const LL_USART_InitTypeDef *init) {
	usart->CR1 &= ~(USART_CR1_RE | USART_CR1_TE | USART_CR1_PCE | USART_CR1_PS | USART_CR1_M0 | USART_CR1_OVER8);
	usart->CR1 |= init->TransferDirection | init->Parity | init->DataWidth | init->OverSampling;
	usart->CR2 = init->StopBits;
	usart->CR3 = (usart->CR3 & ~(USART_CR3_RTSE | USART_CR3_CTSE)) | init->HardwareFlowControl;
	usart->BRR = init->BaudRate;
	return SUCCESS;
}


inline void LL_USART_Enable(USART_TypeDef *usart) {
	usart->CR1 |= USART_CR1_UE;
	usart->ISR |= ((usart->CR1 & USART_CR1_TE) != 0 ? USART_ISR_TEACK : 0U) | ((usart->CR1 & USART_CR1_RE) != 0 ? USART_ISR_REACK : 0U);
}


inline void LL_USART_Disable(USART_TypeDef *usart) {
	usart->CR1 &= ~USART_CR1_UE;
	usart->ISR &= ~(USART_ISR_TEACK | USART_ISR_REACK);
}


inline void LL_USART_ConfigAsyncMode(USART_TypeDef *) { }
inline void LL_USART_DisableFIFO(USART_TypeDef *usart) { usart->CR1 &= ~USART_CR1_FIFOEN; }
inline void LL_USART_SetTXFIFOThreshold(USART_TypeDef *, uint32) { }
inline void LL_USART_SetRXFIFOThreshold(USART_TypeDef *, uint32) { }


inline uint8 LL_USART_ReceiveData8(const USART_TypeDef *usart) {
	SimMutable(usart)->ISR &= ~USART_ISR_RXNE;
	return static_cast<uint8>(usart->RDR);
}


inline void LL_USART_TransmitData8(USART_TypeDef *usart, uint8 data) {
	usart->TDR = data;
	usart->ISR |= USART_ISR_TXE | USART_ISR_TC;
}


inline void LL_USART_EnableIT_RXNE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 |= USART_CR1_RXNEIE; }
inline void LL_USART_DisableIT_RXNE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 &= ~USART_CR1_RXNEIE; }
inline void LL_USART_EnableIT_TXE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 |= USART_CR1_TXEIE; }
inline void LL_USART_DisableIT_TXE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 &= ~USART_CR1_TXEIE; }
inline void LL_USART_EnableIT_TC(const USART_TypeDef *usart) { SimMutable(usart)->CR1 |= USART_CR1_TCIE; }
inline void LL_USART_DisableIT_TC(const USART_TypeDef *usart) { SimMutable(usart)->CR1 &= ~USART_CR1_TCIE; }
inline void LL_USART_EnableIT_PE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 |= USART_CR1_PEIE; }
inline void LL_USART_DisableIT_PE(const USART_TypeDef *usart) { SimMutable(usart)->CR1 &= ~USART_CR1_PEIE; }
inline void LL_USART_EnableIT_ERROR(const USART_TypeDef *usart) { SimMutable(usart)->CR3 |= USART_CR3_EIE; }
inline void LL_USART_DisableIT_ERROR(const USART_TypeDef *usart) { SimMutable(usart)->CR3 &= ~USART_CR3_EIE; }

inline uint32 LL_USART_IsEnabledIT_RXNE(const USART_TypeDef *usart) { return (usart->CR1 & USART_CR1_RXNEIE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsEnabledIT_TXE(const USART_TypeDef *usart) { return (usart->CR1 & USART_CR1_TXEIE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsEnabledIT_TC(const USART_TypeDef *usart) { return (usart->CR1 & USART_CR1_TCIE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsEnabledIT_PE(const USART_TypeDef *usart) { return (usart->CR1 & USART_CR1_PEIE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsEnabledIT_ERROR(const USART_TypeDef *usart) { return (usart->CR3 & USART_CR3_EIE) != 0 ? 1U : 0U; }

inline uint32 LL_USART_IsActiveFlag_RXNE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_RXNE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_TXE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_TXE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_TC(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_TC) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_PE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_PE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_FE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_FE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_NE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_NE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_ORE(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_ORE) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_TEACK(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_TEACK) != 0 ? 1U : 0U; }
inline uint32 LL_USART_IsActiveFlag_REACK(const USART_TypeDef *usart) { return (usart->ISR & USART_ISR_REACK) != 0 ? 1U : 0U; }

inline void LL_USART_ClearFlag_PE(USART_TypeDef *usart) { usart->ISR &= ~USART_ISR_PE; }
inline void LL_USART_ClearFlag_FE(USART_TypeDef *usart) { usart->ISR &= ~USART_ISR_FE; }
inline void LL_USART_ClearFlag_NE(USART_TypeDef *usart) { usart->ISR &= ~USART_ISR_NE; }
inline void LL_USART_ClearFlag_ORE(USART_TypeDef *usart) { usart->ISR &= ~USART_ISR_ORE; }
inline void LL_USART_ClearFlag_TC(USART_TypeDef *usart) { usart->ISR &= ~USART_ISR_TC; }
