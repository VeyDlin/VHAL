#pragma once
#include <Adapter/Port/STM32/Common/UARTAdapterUsart.h>




using AUART = class UARTAdapterF4;


class UARTAdapterF4: public UARTAdapterUsart {
public:
	UARTAdapterF4() { }

	UARTAdapterF4(USART_TypeDef *uart):UARTAdapterUsart(uart) {

	}
};
