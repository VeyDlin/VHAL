#pragma once
#include <Adapter/Port/STM32/Common/UARTAdapterUsart.h>




using AUART = class UARTAdapterF1;


// The USART of the STM32F1. The register map and the flags are those of the F4 USART, and the adapter's behaviour is shared
// (UARTAdapterUsart.h). The F1 has no 8x oversampling bit, so that setting is refused.
class UARTAdapterF1: public UARTAdapterUsart {
public:
	UARTAdapterF1() { }

	UARTAdapterF1(USART_TypeDef *uart):UARTAdapterUsart(uart) {

	}


protected:
	virtual bool IsOverSamplingSupported(OverSampling value) const override {
		return value == OverSampling::B16;
	}
};
