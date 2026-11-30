#pragma once
// Register model of the ENS001 blocks that the ADC, I2C and timer adapters write, for the host tests. The fields and their order
// are those of the device header (Port/ENS/001/Drivers/Device/CMSDK_CM0.h). A register keeps what is written to it. The status
// registers are set by the test, and the adapters read them back as they do on the part. A bit that the device header gives a
// name and the adapter never reads is kept as written and has no effect here.


struct CMSDK_SYSCON_TypeDef {
	volatile uint32 APB_CLKEN;
};


struct CMSDK_I2C_TypeDef {
	volatile uint32 I2C_DR;
	volatile uint32 I2C_OAR;
	volatile uint32 I2C_CR1;
	volatile uint32 I2C_CR2;
	union {
		volatile uint32 I2C_STS;
		volatile uint32 I2C_STS_CLR;
	};
	volatile uint32 I2C_DBG;
};


struct CMSDK_ADC_TypeDef {
	volatile uint32 ADC_CONFG;
	volatile uint32 ADC_CTRL;
	volatile uint32 ADC_IER;
	union {
		volatile uint32 ADC_ISR;
		volatile uint32 ADC_INT_CLR;
	};
	volatile uint32 ADC_SR;
	volatile uint32 ADC_CLK_DIV;
	volatile uint32 ADC_SAMP_TIME;
	volatile uint32 ADC_DATA;
	volatile uint32 ADC_CH_SEL;
	volatile uint32 ADC_EOC_CONFG;
};


struct CMSDK_MTPREG_TypeDef {
	volatile uint32 MTP_CR;
	union {
		volatile uint32 MTP_SR;
		volatile uint32 MTP_CLR;
	};
	volatile uint32 MTP_ACLR;
	volatile uint32 MTP_KEYR;
	volatile uint32 MTP_IER;
	volatile uint32 MTP_UCR;
	volatile uint32 MTP_INF_EPM_ADR;
	volatile uint32 MTP_INF_EPM_WDATA;
	volatile uint32 MTP_INF_EPM_RDATA;
	volatile uint32 MTP_DBG;
	volatile uint32 MTP_DEVICE_ID1;
	volatile uint32 MTP_DEVICE_ID2;
	volatile uint32 MTP_DEVICE_ID3;
	volatile uint32 MTP_OSCA_FT;
	volatile uint32 MTP_OSC32K_RTTRIM;
	volatile uint32 MTP_BG_TRIM;
};


struct CMSDK_TIMER_TypeDef {
	volatile uint32 CTRL;
	volatile uint32 VALUE;
	volatile uint32 RELOAD;
	union {
		volatile uint32 INTSTATUS;
		volatile uint32 INTCLEAR;
	};
};


// The clock register of the part. The adapters set the bit of their block before they configure it.
inline CMSDK_SYSCON_TypeDef simSyscon;
#define CMSDK_SYSCON (&simSyscon)

// The two I2C blocks and the two timers, as the device header names them.
inline CMSDK_I2C_TypeDef simI2c0;
inline CMSDK_I2C_TypeDef simI2c1;
#define CMSDK_I2C0 (&simI2c0)
#define CMSDK_I2C1 (&simI2c1)

inline CMSDK_TIMER_TypeDef simTimer0;
inline CMSDK_TIMER_TypeDef simTimer1;
#define CMSDK_TIMER0 (&simTimer0)
#define CMSDK_TIMER1 (&simTimer1)

inline CMSDK_ADC_TypeDef simAdc;

// The memory-mapped flash controller, at the base address of the device header.
inline CMSDK_MTPREG_TypeDef simMtp;
#define CMSDK_MTP_BASE (0x10000000UL)
#define CMSDK_MTPREG (&simMtp)
