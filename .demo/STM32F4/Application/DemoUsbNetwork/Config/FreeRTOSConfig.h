#pragma once

// FreeRTOS V10.6.2 for the STM32F411 (ARM_CM4F port). Static allocation only: every task, queue and event group is a member of an object of the
// demo, and no heap file is linked. The idle task's memory is given by DemoUsbNetwork.cpp (vApplicationGetIdleTaskMemory).

#if defined(__cplusplus)
extern "C" {
#endif

extern uint32_t SystemCoreClock;
void xPortSysTickHandler(void);
// Called by configASSERT. It stops with interrupts off, and keeps the file and the line in variables for SWD.
void VhalKernelAssert(const char* file, int line) __attribute__((noreturn));

#if defined(__cplusplus)
}
#endif

#define configENABLE_FPU                         1
#define configENABLE_MPU                         0

#define configUSE_PREEMPTION                     1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION  0
#define configUSE_TICKLESS_IDLE                  0
#define configCPU_CLOCK_HZ                       (SystemCoreClock)
#define configTICK_RATE_HZ                       ((TickType_t)1000)
#define configMAX_PRIORITIES                     (7)
#define configMINIMAL_STACK_SIZE                 ((uint16_t)128)
#define configMAX_TASK_NAME_LEN                  (16)
#define configUSE_16_BIT_TICKS                   0
#define configIDLE_SHOULD_YIELD                  1
#define configUSE_TASK_NOTIFICATIONS             1
#define configUSE_MUTEXES                        1
#define configUSE_RECURSIVE_MUTEXES              0
#define configUSE_COUNTING_SEMAPHORES            0
#define configUSE_TRACE_FACILITY                 0
#define configUSE_IDLE_HOOK                      0
#define configUSE_TICK_HOOK                      0
#define configUSE_MALLOC_FAILED_HOOK             0
#define configCHECK_FOR_STACK_OVERFLOW           2
#define configUSE_NEWLIB_REENTRANT               0

#define configSUPPORT_STATIC_ALLOCATION          1
#define configSUPPORT_DYNAMIC_ALLOCATION         0

// The timer task is needed by OS::Event's signal from an interrupt, which the FreeRTOS event group macro sends through the timer task's queue
// when configUSE_TRACE_FACILITY is 0 (event_groups.h). The demo has no software timer of its own. Its memory is given by DemoUsbNetwork.cpp.
#define configUSE_TIMERS                         1
#define configTIMER_TASK_PRIORITY                (configMAX_PRIORITIES - 1)
#define configTIMER_QUEUE_LENGTH                 4
#define configTIMER_TASK_STACK_DEPTH             128

// The interrupt priorities of Cortex-M4 with four implemented bits (configPRIO_BITS 4). The kernel runs at the lowest level; an interrupt
// that calls a FromISR function must be at level 5 or below in number, that is above configMAX_SYSCALL_INTERRUPT_PRIORITY in urgency
// (configMAX_SYSCALL_INTERRUPT_PRIORITY is 5). The USB interrupt is at 6 (Bsp.cpp), so it may signal the runner's thread.
#define configPRIO_BITS                          4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY  15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY          (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

#define INCLUDE_vTaskPrioritySet                 0
#define INCLUDE_uxTaskPriorityGet                0
#define INCLUDE_vTaskDelete                      0
#define INCLUDE_vTaskSuspend                     1
#define INCLUDE_vTaskDelayUntil                  1
#define INCLUDE_vTaskDelay                       1
#define INCLUDE_xTaskGetSchedulerState           1
#define INCLUDE_uxTaskGetStackHighWaterMark      1
#define INCLUDE_xTaskGetIdleTaskHandle           0
#define INCLUDE_xTimerPendFunctionCall           1

// The kernel's ARM SVC and PendSV handlers are the vector table entries themselves, as in the STM32G0 demo (see the comment there).
#define vPortSVCHandler                          SVC_Handler
#define xPortPendSVHandler                       PendSV_Handler

#define configASSERT(condition) \
	do { \
		if ((condition) == 0) { \
			VhalKernelAssert(__FILE__, __LINE__); \
		} \
	} while (0)
