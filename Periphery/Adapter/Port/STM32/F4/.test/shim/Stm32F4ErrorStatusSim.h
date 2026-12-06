#pragma once
// The ErrorStatus type of the F4 vendor header, stm32f4xx.h, as the vendor declares it. The LL shims that return ErrorStatus
// include this header, so the name is declared once for every host test.


typedef enum
{
  SUCCESS = 0U,
  ERROR = !SUCCESS
} ErrorStatus;
