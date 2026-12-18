#pragma once
// Register model of the ENS001 blocks that the ADC, I2C, timer and flash adapters write, for the host tests. The fields and their
// order are those of the device header (Port/ENS/001/Drivers/Device/CMSDK_CM0.h), at their device offsets. A register keeps what
// is written to it. The status registers are set by the test, and the adapters read them back as they do on the part. A bit that the device header gives a
// name and the adapter never reads is kept as written and has no effect here.


struct CMSDK_SYSCON_TypeDef {
	volatile uint32 CLK_CFG;
	volatile uint32 HSI_CTRL;
	volatile uint32 LSI_CTRL;
	volatile uint32 LSE_CTRL;
	volatile uint32 AHB_CLKEN;
	volatile uint32 APB_CLKEN;
	volatile uint32 PERI_CLKEN;
	volatile uint32 SLP_PCLKEN;
	volatile uint32 RST_CTRL;
	union {
		volatile uint32 RST_FLAG_STS;
		volatile uint32 RST_FLAG_CLR;
	};
	volatile uint32 PRST_KEY;
	volatile uint32 AHB_RST;
	volatile uint32 APB_RST;
	volatile uint32 SYS_CFG;
	volatile uint32 PMU_CTRL;
};


// The status word, SR, at offset 0x10. The read and the write alias I2C_STS_CLR share one word, so both are classes with the behaviour
// of the part. A read of SR that finds ADDR (bit 1) set clears it, as the datasheet says (p.116-117); each such clear is counted in
// simAddressClearCount. The datasheet marks the error and STOPF bits RC_W0 (p.124-125) without defining it. Test assumption, which
// hardware must confirm: a write to I2C_STS_CLR clears only the bits written as 1, and the other bits keep their value.
// A test sets I2C_STS before each interrupt entry, as the part shows the status at that entry. The ADDR clear is modelled on reads
// that take the value (the adapter's entry read); a discarded read, (void) SR, is not modelled.
inline uint32 simAddressClearCount = 0;


struct CMSDK_I2C_StatusRead {
	volatile uint32 bits;

	operator uint32() {
		uint32 value = bits;
		// While SB (bit 0) is set the address byte is not written yet, so a preset ADDR is not shown, and it is not cleared either. The
		// address write (CMSDK_I2C_DataRegister) clears SB and sets ADDR. This is the simulator's model of the master sequence, not a
		// datasheet claim: the datasheet describes ADDR for the slave (p.116-117).
		if (value & (1U << 0)) {
			return value & ~(1U << 1);
		}
		if (value & (1U << 1)) {
			bits = value & ~(1U << 1);
			simAddressClearCount++;
		}
		return value;
	}

	CMSDK_I2C_StatusRead& operator=(uint32 value) {
		bits = value;
		return *this;
	}
};


struct CMSDK_I2C_StatusClear {
	volatile uint32 bits;

	CMSDK_I2C_StatusClear& operator=(uint32 mask) {
		bits = bits & ~mask;
		return *this;
	}
};


struct CMSDK_I2C_TypeDef;


// The data register, DR at offset 0x00. A write while SB (bit 0) is set is the master's address byte: it clears SB and sets ADDR, so the
// blocking master waits for ADDR only after the address has gone out. Test-side model, see CMSDK_I2C_StatusRead.
struct CMSDK_I2C_DataRegister {
	volatile uint32 bits;
	// The block this register sits in. SimResetI2cBlock sets it.
	CMSDK_I2C_TypeDef* block;

	operator uint32() {
		return bits;
	}

	CMSDK_I2C_DataRegister& operator=(uint32 value);
};


struct CMSDK_I2C_TypeDef {
	CMSDK_I2C_DataRegister I2C_DR;
	volatile uint32 I2C_OAR;
	volatile uint32 I2C_CR1;
	volatile uint32 I2C_CR2;
	union {
		CMSDK_I2C_StatusRead I2C_STS;
		CMSDK_I2C_StatusClear I2C_STS_CLR;
	};
	volatile uint32 I2C_DBG;
};


inline CMSDK_I2C_DataRegister& CMSDK_I2C_DataRegister::operator=(uint32 value) {
	bits = value;
	if (block != nullptr && (block->I2C_STS.bits & (1U << 0))) {
		block->I2C_STS.bits = (block->I2C_STS.bits & ~(1U << 0)) | (1U << 1);
	}
	return *this;
}


// Sets every register of an I2C block to zero, and links the data register to its block. The block has no copy assignment, since its
// status word is a class.
inline void SimResetI2cBlock(CMSDK_I2C_TypeDef& block) {
	block.I2C_DR.block = nullptr;
	block.I2C_DR.bits = 0;
	block.I2C_DR.block = &block;
	block.I2C_OAR = 0;
	block.I2C_CR1 = 0;
	block.I2C_CR2 = 0;
	block.I2C_STS = 0;
	block.I2C_DBG = 0;
}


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


struct CMSDK_UART_TypeDef {
	union {
		volatile uint32 RBR;
		volatile uint32 THR;
	};
	volatile uint32 IER;
	union {
		volatile uint32 IIR;
		volatile uint32 FCR;
	};
	volatile uint32 LCR;
	volatile uint32 MCR;
	volatile uint32 LSR;
	volatile uint32 MSR;
	volatile uint32 SCR;
	volatile uint32 DLL;
	volatile uint32 DLH;
	volatile uint32 FSR;
	volatile uint32 DBG;
	volatile uint32 PMU;
	volatile uint32 MDR;
};


struct CMSDK_SPI_TypeDef {
	union {
		volatile uint32 RBR;
		volatile uint32 THR;
	};
	volatile uint32 IER;
	union {
		volatile uint32 INTSTATUS;
		volatile uint32 INTCLEAR;
	};
	volatile uint32 CTRL1;
	volatile uint32 CTRL2;
	volatile uint32 FCR;
	volatile uint32 FSR;
	volatile uint32 DBG;
};


struct CMSDK_ANAC_TypeDef {
	volatile uint32 COMP0_CTRL;
	volatile uint32 COMP1_CTRL;
	volatile uint32 PGA_CTRL;
	volatile uint32 CHARGE_CTRL;
	volatile uint32 PMU_CTRL;
	volatile uint32 BOOST_CTRL;
	volatile uint32 ANA_BIST;
};


struct CMSDK_WAVE_GEN_TypeDef {
	volatile uint32 WAVE_GEN_DRV_CONFIG_REG;
	volatile uint32 WAVE_GEN_DRV_CTRL_REG;
	volatile uint32 WAVE_GEN_DRV_REST_T_REG;
	volatile uint32 WAVE_GEN_DRV_SILENT_T_REG;
	volatile uint32 WAVE_GEN_DRV_HLF_WAVE_PRD_REG;
	volatile uint32 WAVE_GEN_DRV_NEG_HLF_WAVE_PRD_REG;
	volatile uint32 WAVE_GEN_DRV_CLK_FREQ_REG;
	volatile uint32 WAVE_GEN_DRV_IN_WAVE_ADDR_REG;
	volatile uint32 WAVE_GEN_DRV_IN_WAVE_REG;
	volatile uint32 WAVE_GEN_DRV_ALT_LIM_REG;
	volatile uint32 WAVE_GEN_DRV_ALT_SILENT_LIM_REG;
	volatile uint32 WAVE_GEN_DRV_DELAY_LIM_REG;
	volatile uint32 WAVE_GEN_DRV_NEG_SCALE_REG;
	volatile uint32 WAVE_GEN_DRV_NEG_OFFSET_REG;
	volatile uint32 WAVE_GEN_DRV_INT_REG;
	volatile uint32 WAVE_GEN_DRV_ISEL_REG;
	volatile uint32 WAVE_GEN_DRV_SW_CONFIG_REG;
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


struct CMSDK_GPIO_TypeDef {
	volatile uint32 DATAIN;
	volatile uint32 DATAOUT;
	volatile uint32 BITSET;
	volatile uint32 BITCLR;
	volatile uint32 OE;
	volatile uint32 IE;
	volatile uint32 PU;
	volatile uint32 PD;
	volatile uint32 CS;
	volatile uint32 SL;
	volatile uint32 OPDRV0;
	volatile uint32 OPDRV1;
	volatile uint32 ODEN;
	volatile uint32 ALTFL;
	volatile uint32 ALTFH;
	volatile uint32 ANAEN;
};


struct CMSDK_EXTI_TypeDef {
	volatile uint32 RTSR;
	volatile uint32 FTSR;
	volatile uint32 SWIER;
	union {
		volatile uint32 RISE_PEND_STS;
		volatile uint32 RISE_PEND_CLR;
	};
	union {
		volatile uint32 FALL_PEND_STS;
		volatile uint32 FALL_PEND_CLR;
	};
	volatile uint32 IMR;
	volatile uint32 EMR;
};


struct CMSDK_WDT_TypeDef {
	volatile uint32 LOAD;
	volatile uint32 VALUE;
	volatile uint32 CTRL;
	volatile uint32 INTCLR;
	volatile uint32 RAWINTSTAT;
	volatile uint32 MASKINTSTAT;
	volatile uint32 RESERVED0[762];
	volatile uint32 LOCK;
	volatile uint32 RESERVED1[191];
	volatile uint32 ITCR;
	volatile uint32 ITOP;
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

// The two UART blocks, as the device header names them.
inline CMSDK_UART_TypeDef simUart0;
inline CMSDK_UART_TypeDef simUart1;
#define CMSDK_UART0 (&simUart0)
#define CMSDK_UART1 (&simUart1)

// The two SPI blocks, as the device header names them.
inline CMSDK_SPI_TypeDef simSpi0;
inline CMSDK_SPI_TypeDef simSpi1;
#define CMSDK_SPI0 (&simSpi0)
#define CMSDK_SPI1 (&simSpi1)

// The wave generator block (driver A), with the interrupt field layout of the device header.
inline CMSDK_WAVE_GEN_TypeDef simWaveGen;
#define WAVE_GEN_DRVA_BLK0 (&simWaveGen)
#define CMSDK_WAVE_GEN_DRV_INT_EN_Pos 0
#define CMSDK_WAVE_GEN_DRV_INT_EN_Msk (0x01U << CMSDK_WAVE_GEN_DRV_INT_EN_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_CLR_Pos 1
#define CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_CLR_Msk (0x01U << CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_CLR_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_CLR_Pos 2
#define CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_CLR_Msk (0x01U << CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_CLR_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_STS_Pos 9
#define CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_STS_Msk (0x01U << CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_STS_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_STS_Pos 10
#define CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_STS_Msk (0x01U << CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_STS_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_FIRST_ADDR_Pos 8
#define CMSDK_WAVE_GEN_DRV_INT_FIRST_ADDR_Msk (0xFFU << CMSDK_WAVE_GEN_DRV_INT_FIRST_ADDR_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_SECOND_ADDR_Pos 16
#define CMSDK_WAVE_GEN_DRV_INT_SECOND_ADDR_Msk (0xFFU << CMSDK_WAVE_GEN_DRV_INT_SECOND_ADDR_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_READ_FIRST_ADDR_Pos 16
#define CMSDK_WAVE_GEN_DRV_INT_READ_FIRST_ADDR_Msk (0xFFU << CMSDK_WAVE_GEN_DRV_INT_READ_FIRST_ADDR_Pos)
#define CMSDK_WAVE_GEN_DRV_INT_READ_SECOND_ADDR_Pos 24
#define CMSDK_WAVE_GEN_DRV_INT_READ_SECOND_ADDR_Msk (0xFFU << CMSDK_WAVE_GEN_DRV_INT_READ_SECOND_ADDR_Pos)

// The analog block of the part: the comparators, the PGA, the charge and PMU controls, the boost and the BIST select. The device
// header names no base macro for it, so a test passes the instance to the adapter.
inline CMSDK_ANAC_TypeDef simAnac;

// The GPIO port and the external interrupt block, at the base addresses of the device header.
inline CMSDK_GPIO_TypeDef simGpio;
inline CMSDK_EXTI_TypeDef simExti;
#define CMSDK_GPIO (&simGpio)
#define CMSDK_EXTI (&simExti)

// The watchdog block, at the base address of the device header.
inline CMSDK_WDT_TypeDef simWdt;
#define CMSDK_WATCHDOG (&simWdt)

// The memory-mapped flash controller, at the base address of the device header.
inline CMSDK_MTPREG_TypeDef simMtp;
#define CMSDK_MTP_BASE (0x10000000U)
#define CMSDK_MTPREG (&simMtp)
