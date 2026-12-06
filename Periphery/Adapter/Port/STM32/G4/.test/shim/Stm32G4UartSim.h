#pragma once
// Register model of the G4 USART and LPUART for the host tests of the G4 UART adapter. It has the ISR and CR bit names and the LL
// functions that UARTAdapterG4.h reaches, and nothing else. The test puts a received frame in with SimUsartReceive(), which raises
// RXNE as the hardware does. Reading the receive register clears RXNE. The transmitter is always empty, so a write is accepted at once.
// LL_USART_DeInit() and LL_LPUART_DeInit() reset their own instance only, and they record each call in simDeInitCalls. As in the
// vendor driver, LL_USART_DeInit() refuses LPUART1 and any unknown instance, and LL_LPUART_DeInit() refuses everything but LPUART1.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>


// ISR status bits.
#define USART_ISR_PE      (1U << 0)
#define USART_ISR_FE      (1U << 1)
#define USART_ISR_NE      (1U << 2)
#define USART_ISR_ORE     (1U << 3)
#define USART_ISR_RXNE    (1U << 5)
#define USART_ISR_TC      (1U << 6)
#define USART_ISR_TXE     (1U << 7)
#define USART_ISR_TEACK   (1U << 21)
#define USART_ISR_REACK   (1U << 22)

// CR1 and CR3 bits.
#define USART_CR1_UE      (1U << 0)
#define USART_CR1_RE      (1U << 2)
#define USART_CR1_TE      (1U << 3)
#define USART_CR1_RXNEIE  (1U << 5)
#define USART_CR1_TCIE    (1U << 6)
#define USART_CR1_TXEIE   (1U << 7)
#define USART_CR1_PEIE    (1U << 8)
#define USART_CR1_PS      (1U << 9)
#define USART_CR1_PCE     (1U << 10)
#define USART_CR1_M0      (1U << 12)
#define USART_CR1_OVER8   (1U << 15)
#define USART_CR1_M1      (1U << 28)
#define USART_CR1_FIFOEN  (1U << 29)
#define USART_CR3_EIE     (1U << 0)


// LL constants. The values are the register bits, as on the G4 device.
#define LL_USART_PRESCALER_DIV1      0x00000000U
#define LL_USART_DIRECTION_TX        USART_CR1_TE
#define LL_USART_DIRECTION_RX        USART_CR1_RE
#define LL_USART_DIRECTION_TX_RX     (USART_CR1_TE | USART_CR1_RE)
#define LL_USART_DATAWIDTH_7B        USART_CR1_M1
#define LL_USART_DATAWIDTH_8B        0x00000000U
#define LL_USART_DATAWIDTH_9B        USART_CR1_M0
#define LL_USART_PARITY_NONE         0x00000000U
#define LL_USART_PARITY_EVEN         USART_CR1_PCE
#define LL_USART_PARITY_ODD          (USART_CR1_PCE | USART_CR1_PS)
#define LL_USART_STOPBITS_1          0x00000000U
#define LL_USART_STOPBITS_2          0x00002000U
#define LL_USART_HWCONTROL_NONE      0x00000000U
#define LL_USART_HWCONTROL_RTS       0x00000100U
#define LL_USART_HWCONTROL_CTS       0x00000200U
#define LL_USART_HWCONTROL_RTS_CTS   0x00000300U
#define LL_USART_OVERSAMPLING_16     0x00000000U
#define LL_USART_OVERSAMPLING_8      USART_CR1_OVER8
#define LL_USART_FIFOTHRESHOLD_1_8   0x00000000U


typedef enum {
	SUCCESS = 0,
	ERROR = !SUCCESS
} ErrorStatus;


typedef struct {
	uint32 CR1;
	uint32 CR2;
	uint32 CR3;
	uint32 BRR;
	uint32 PRESC;
	uint32 ISR;
	uint32 RDR;
	uint32 TDR;
} USART_TypeDef;


typedef struct {
	uint32 PrescalerValue;
	uint32 BaudRate;
	uint32 DataWidth;
	uint32 StopBits;
	uint32 Parity;
	uint32 TransferDirection;
	uint32 HardwareFlowControl;
	uint32 OverSampling;
} LL_USART_InitTypeDef;


inline USART_TypeDef simUsart1 = {};
inline USART_TypeDef simUsart2 = {};
inline USART_TypeDef simLpuart1 = {};
inline USART_TypeDef simUnknownUsart = {};

#define USART1 (&simUsart1)
#define USART2 (&simUsart2)
#define LPUART1 (&simLpuart1)


// One call of a DeInit function: the instance it was given and whether it was the LPUART function.
struct SimDeInitCall {
	const USART_TypeDef *instance;
	bool lpuart;
};


inline std::vector<SimDeInitCall> simDeInitCalls;

// A test turns this off to keep the transmission complete flag down after a write, so the wait for it runs out.
inline bool simTransmitCompletes = true;


// Test input: a frame as the receiver shifts it in. Raises RXNE.
inline void SimUsartReceive(USART_TypeDef *usartx, uint32 frame) {
	usartx->RDR = frame & 0x1FFU;
	usartx->ISR |= USART_ISR_RXNE;
}


inline void SimResetInstance(USART_TypeDef *usartx) {
	usartx->CR1 = 0;
	usartx->CR2 = 0;
	usartx->CR3 = 0;
	usartx->BRR = 0;
	usartx->PRESC = 0;
	usartx->ISR = USART_ISR_TXE | USART_ISR_TC;
	usartx->RDR = 0;
	usartx->TDR = 0;
}


// As in the vendor driver, an enabled USART is not configured and the call returns ERROR.
inline ErrorStatus LL_USART_Init(USART_TypeDef *usartx, LL_USART_InitTypeDef *init) {
	if ((usartx->CR1 & USART_CR1_UE) != 0) {
		return ERROR;
	}

	usartx->CR1 = init->DataWidth | init->Parity | init->TransferDirection | init->OverSampling;
	usartx->CR2 = init->StopBits;
	usartx->CR3 = init->HardwareFlowControl;
	usartx->BRR = init->BaudRate;
	usartx->PRESC = init->PrescalerValue;
	return SUCCESS;
}


inline ErrorStatus LL_USART_DeInit(const USART_TypeDef *usartx) {
	if (usartx == USART1 || usartx == USART2) {
		SimResetInstance(const_cast<USART_TypeDef *>(usartx));
		simDeInitCalls.push_back({ usartx, false });
		return SUCCESS;
	}

	simDeInitCalls.push_back({ usartx, false });
	return ERROR;
}


inline ErrorStatus LL_LPUART_DeInit(const USART_TypeDef *usartx) {
	if (usartx == LPUART1) {
		SimResetInstance(const_cast<USART_TypeDef *>(usartx));
		simDeInitCalls.push_back({ usartx, true });
		return SUCCESS;
	}

	simDeInitCalls.push_back({ usartx, true });
	return ERROR;
}


inline void LL_USART_ConfigAsyncMode(USART_TypeDef *) { }
inline void LL_USART_SetTXFIFOThreshold(USART_TypeDef *, uint32) { }
inline void LL_USART_SetRXFIFOThreshold(USART_TypeDef *, uint32) { }


inline void LL_USART_DisableFIFO(USART_TypeDef *usartx) {
	usartx->CR1 &= ~USART_CR1_FIFOEN;
}


inline void LL_USART_Enable(USART_TypeDef *usartx) {
	usartx->CR1 |= USART_CR1_UE;
	if ((usartx->CR1 & USART_CR1_TE) != 0) {
		usartx->ISR |= USART_ISR_TEACK;
	}

	if ((usartx->CR1 & USART_CR1_RE) != 0) {
		usartx->ISR |= USART_ISR_REACK;
	}
}


inline void LL_USART_Disable(USART_TypeDef *usartx) {
	usartx->CR1 &= ~USART_CR1_UE;
	usartx->ISR &= ~(USART_ISR_TEACK | USART_ISR_REACK);
}


inline uint8 LL_USART_ReceiveData8(USART_TypeDef *usartx) {
	usartx->ISR &= ~USART_ISR_RXNE;
	return static_cast<uint8>(usartx->RDR);
}


inline void LL_USART_TransmitData8(USART_TypeDef *usartx, uint8 value) {
	usartx->TDR = value;
	usartx->ISR |= USART_ISR_TXE;
	if (simTransmitCompletes) {
		usartx->ISR |= USART_ISR_TC;
	}
}


inline bool LL_USART_IsActiveFlag_PE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_PE) != 0;
}


inline bool LL_USART_IsActiveFlag_FE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_FE) != 0;
}


inline bool LL_USART_IsActiveFlag_NE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_NE) != 0;
}


inline bool LL_USART_IsActiveFlag_ORE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_ORE) != 0;
}


inline bool LL_USART_IsActiveFlag_RXNE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_RXNE) != 0;
}


inline bool LL_USART_IsActiveFlag_TXE(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_TXE) != 0;
}


inline bool LL_USART_IsActiveFlag_TC(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_TC) != 0;
}


inline bool LL_USART_IsActiveFlag_TEACK(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_TEACK) != 0;
}


inline bool LL_USART_IsActiveFlag_REACK(USART_TypeDef *usartx) {
	SimStepTick();
	return (usartx->ISR & USART_ISR_REACK) != 0;
}


inline void LL_USART_ClearFlag_PE(USART_TypeDef *usartx) { usartx->ISR &= ~USART_ISR_PE; }
inline void LL_USART_ClearFlag_FE(USART_TypeDef *usartx) { usartx->ISR &= ~USART_ISR_FE; }
inline void LL_USART_ClearFlag_NE(USART_TypeDef *usartx) { usartx->ISR &= ~USART_ISR_NE; }
inline void LL_USART_ClearFlag_ORE(USART_TypeDef *usartx) { usartx->ISR &= ~USART_ISR_ORE; }
inline void LL_USART_ClearFlag_TC(USART_TypeDef *usartx) { usartx->ISR &= ~USART_ISR_TC; }


inline bool LL_USART_IsEnabledIT_PE(USART_TypeDef *usartx) { return (usartx->CR1 & USART_CR1_PEIE) != 0; }
inline bool LL_USART_IsEnabledIT_RXNE(USART_TypeDef *usartx) { return (usartx->CR1 & USART_CR1_RXNEIE) != 0; }
inline bool LL_USART_IsEnabledIT_TXE(USART_TypeDef *usartx) { return (usartx->CR1 & USART_CR1_TXEIE) != 0; }
inline bool LL_USART_IsEnabledIT_TC(USART_TypeDef *usartx) { return (usartx->CR1 & USART_CR1_TCIE) != 0; }
inline bool LL_USART_IsEnabledIT_ERROR(USART_TypeDef *usartx) { return (usartx->CR3 & USART_CR3_EIE) != 0; }


inline void LL_USART_EnableIT_PE(USART_TypeDef *usartx) { usartx->CR1 |= USART_CR1_PEIE; }
inline void LL_USART_EnableIT_RXNE(USART_TypeDef *usartx) { usartx->CR1 |= USART_CR1_RXNEIE; }
inline void LL_USART_EnableIT_TXE(USART_TypeDef *usartx) { usartx->CR1 |= USART_CR1_TXEIE; }
inline void LL_USART_EnableIT_TC(USART_TypeDef *usartx) { usartx->CR1 |= USART_CR1_TCIE; }
inline void LL_USART_EnableIT_ERROR(USART_TypeDef *usartx) { usartx->CR3 |= USART_CR3_EIE; }

inline void LL_USART_DisableIT_PE(USART_TypeDef *usartx) { usartx->CR1 &= ~USART_CR1_PEIE; }
inline void LL_USART_DisableIT_RXNE(USART_TypeDef *usartx) { usartx->CR1 &= ~USART_CR1_RXNEIE; }
inline void LL_USART_DisableIT_TXE(USART_TypeDef *usartx) { usartx->CR1 &= ~USART_CR1_TXEIE; }
inline void LL_USART_DisableIT_TC(USART_TypeDef *usartx) { usartx->CR1 &= ~USART_CR1_TCIE; }
inline void LL_USART_DisableIT_ERROR(USART_TypeDef *usartx) { usartx->CR3 &= ~USART_CR3_EIE; }
