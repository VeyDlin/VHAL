#pragma once
#include "../../EventMode.h"
#include <System/System.h>
#include <Utilities/Result/Result.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"
#include "timers.h"
#include "event_groups.h"
#include "portmacro.h"
#include "FreeRTOSConfig.h"

#include <chrono>
#include <cstddef>
#include <limits>

using namespace std::chrono_literals;


namespace OS {
#if defined(__ARM_ARCH)
	extern "C" void xPortSysTickHandler(void);
#endif

	enum class ThreadPriority : std::uint8_t {
		clear = 0,
		idle = 1,
		low = 2,
		belowNormal = 3,
		normal = 4,
		aboveNormal = 5,
		high = 6,
		realtime = configMAX_PRIORITIES - 1
	};

	using tTaskContext = StaticTask_t;
	using tTaskHandle = TaskHandle_t;
	using tStack = StackType_t;

	using tTimerContext = StaticTimer_t;
	using tTimerHandle = TimerHandle_t;

	using tTaskEventMask = std::uint32_t;
	using tTime = TickType_t;

	using tEventHandle = EventGroupHandle_t;
	using tEvent = StaticEventGroup_t;
	using tEventBits = EventBits_t;

	using tMailBoxContext = StaticQueue_t;
	using tMailBoxHandle = QueueHandle_t;

	using tMutex = StaticSemaphore_t;
	using tMutexHandle = SemaphoreHandle_t;

	using TicksPerSecond = std::chrono::duration<tTime, std::ratio<portTICK_PERIOD_MS, 1000>>;


	struct RtosWrapper {
		static constexpr TicksPerSecond waitForEver = static_cast<TicksPerSecond>(portMAX_DELAY);
		static constexpr TicksPerSecond notWait = static_cast<TicksPerSecond>(0);

		// The bits of an event group that the user may set: all but the top byte, which the kernel keeps for its control bits
		// (eventEVENT_BITS_CONTROL_BYTES, event_groups.c lines 62 and 67 of ESP-IDF v5.5.2). EventBits_t is TickType_t (event_groups.h line 94),
		// so the width of the type gives the count: 8 with 16-bit ticks, 24 with 32-bit ticks.
		static constexpr std::size_t eventBitCount = (sizeof(EventBits_t) - 1U) * 8U;

		// A static thread's stack is an array of tStack of the length the wrapper gives, aligned as the port's stack needs. FreeRTOS
		// takes the depth in words as it is, so its layout does not change.
		static constexpr std::size_t stackAlignment = alignof(StackType_t);

		static constexpr std::size_t StackLength(std::size_t depth) {
			return depth;
		}

		// The depth of a stack of 32-bit words, in the kernel's unit. StackType_t is a word in the kernel's own ports and a byte in the FreeRTOS
		// of ESP-IDF, where a depth is a number of bytes.
		static constexpr std::size_t DepthOfWords(std::size_t words) {
			return (words * sizeof(std::uint32_t) + sizeof(StackType_t) - 1U) / sizeof(StackType_t);
		}

		static inline bool wInHandlerMode() {
			return System::IsInterrupt();
		}


		template<typename Owner, typename T>
		static inline void wCreateThreadStatic(T &thread, const char *pName, ThreadPriority prior, const std::uint32_t stackDepth, tStack *pStack) {
#if (configSUPPORT_STATIC_ALLOCATION == 1)
			if(pStack != nullptr) {
				thread.handle = xTaskCreateStatic(
					static_cast<TaskFunction_t>(Owner::Run),
					pName,
					stackDepth,
					&thread,
					static_cast<uint32_t>(prior),
					pStack,
					&thread.context
				);
			}
#else
			static_assert(sizeof(T) == 0, "static threads need configSUPPORT_STATIC_ALLOCATION == 1");
#endif
		}


		template<typename Owner, typename T>
		static inline void wCreateThread(T &thread, const char *pName, ThreadPriority prior, const std::uint32_t stackDepth) {
			thread.handle = (xTaskCreate(
				Owner::Run,
				pName,
				stackDepth,
				&thread,
				static_cast<uint32_t>(prior),
				&thread.handle
			) == pdTRUE) ? thread.handle : nullptr;
		}


		inline static void wStart() {
			vTaskStartScheduler();
		}


		inline static bool wIsSchedulerRun() {
#if (INCLUDE_xTaskGetSchedulerState == 1 )
			return xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED;
#else
			SystemAbort();
#endif
		}


		inline static void wHandleSysTickInterrupt() {
#if defined(__ARM_ARCH)
	#if (INCLUDE_xTaskGetSchedulerState == 1 )
				if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
	#endif
					xPortSysTickHandler();
	#if (INCLUDE_xTaskGetSchedulerState == 1 )
				}
	#endif
#else
			SystemAbort();
#endif
		}


		inline static void wSleep(const tTime timeOut) {
			vTaskDelay(timeOut);
		}


		inline static void wEnterCriticalSection() {
			System::CriticalSection(true);
		}


		inline static void wLeaveCriticalSection() {
			System::CriticalSection(false);
		}


		inline static void wSignal(tTaskHandle const &taskHandle, const tTaskEventMask mask) {
			if (wInHandlerMode()) {
				BaseType_t xHigherPriorityTaskWoken = pdFALSE;
				if(xTaskNotifyFromISR(taskHandle, mask, eSetBits, &xHigherPriorityTaskWoken) != pdFAIL) {
					portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
				}
			} else {
				xTaskNotify(taskHandle, mask, eSetBits);
			}
		}


		inline static tTaskEventMask wWaitForSignal(const tTaskEventMask mask, tTime timeOut) {
			uint32_t ulNotifiedValue = 0U;
			xTaskNotifyWait(0U, std::numeric_limits<uint32>::max(), &ulNotifiedValue, timeOut);
			return (ulNotifiedValue & mask);
		}


		inline static bool wTaskSuspend(tTaskHandle const &taskHandle) {
#if (INCLUDE_vTaskSuspend == 1)
			vTaskSuspend(taskHandle);
			return true;
#else
			return false;
#endif
		}


		inline static void wTaskResume(tTaskHandle const &taskHandle) {
			if (wInHandlerMode()) {
				xTaskResumeFromISR(taskHandle);
			} else {
				vTaskResume(taskHandle);
			}
		}


		// The kernel's high-water mark is in words, so it is scaled to bytes here. A null handle means the calling task to FreeRTOS, so a thread
		// that was not created is refused before the kernel is asked. The kernel gives the mark when INCLUDE_uxTaskGetStackHighWaterMark is 1.
		inline static Result<uint32> wGetUnusedStackBytes([[maybe_unused]] tTaskHandle const &taskHandle) {
#if (INCLUDE_uxTaskGetStackHighWaterMark == 1)
			if (taskHandle == nullptr) {
				return ResultStatus::noInit;
			}

			return static_cast<uint32>(uxTaskGetStackHighWaterMark(taskHandle) * sizeof(tStack));
#else
			return ResultStatus::notSupported;
#endif
		}


		inline static tEventHandle wCreateEvent(tEvent &event) {
#if (configSUPPORT_STATIC_ALLOCATION == 1)
			return xEventGroupCreateStatic(&event);
#else
			return xEventGroupCreate();
#endif
		}


		inline static void wDeleteEvent(tEventHandle &eventHandle) {
			vEventGroupDelete(eventHandle);
		}


		inline static void wSignalEvent(tEventHandle const &eventHandle, const tEventBits mask) {
			if (wInHandlerMode()) {
				BaseType_t xHigherPriorityTaskWoken = pdFALSE;
				if (xEventGroupSetBitsFromISR(eventHandle, mask, &xHigherPriorityTaskWoken) != pdFAIL) {
					portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
				}
			} else {
				xEventGroupSetBits(eventHandle, mask);
			}
		}


		inline static tEventBits wWaitEvent(tEventHandle const &eventHandle, const tEventBits mask, tTime timeOut, OS::EventMode mode) {
			BaseType_t xWaitForAllBits = (mode == OS::EventMode::waitAllBits) ? pdTRUE : pdFALSE;
			return xEventGroupWaitBits(eventHandle, mask, pdTRUE, xWaitForAllBits, timeOut);
		}


		inline static tMutexHandle wCreateMutex(tMutex &mutex) {
#if (configSUPPORT_STATIC_ALLOCATION == 1)
			return xSemaphoreCreateMutexStatic(&mutex);
#else
			return xSemaphoreCreateMutex();
#endif
		}


		inline static void wDeleteMutex(tMutexHandle &handle) {
			vSemaphoreDelete(handle);
		}


		inline static bool wLockMutex(tMutexHandle const &handle, tTime timeOut) {
			if (wInHandlerMode()) {
				BaseType_t xHigherPriorityTaskWoken = pdFALSE;
				auto status = xSemaphoreTakeFromISR(handle,  &xHigherPriorityTaskWoken);
			    if (status != pdFAIL) {
			    	// portYIELD_FROM_ISR exists in every FreeRTOS port; portEND_SWITCHING_ISR is missing in ESP-IDF.
			    	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
			    }
			    return static_cast<bool>(status);
			} else {
				return static_cast<bool>(xSemaphoreTake(handle, timeOut));
			}
		}


		inline static void wUnLockMutex(tMutexHandle const &handle) {
			if (wInHandlerMode()) {
				xSemaphoreGiveFromISR(handle, nullptr);
			} else {
				xSemaphoreGive(handle);
			}
		}


		inline static void wSleepUntil(tTime &last, const tTime timeOut) {
			#if INCLUDE_vTaskDelayUntil
				vTaskDelayUntil(&last, timeOut);
			#else
				SystemAbort();
			#endif
		}


		inline static tTime wGetTicks() {
			if (wInHandlerMode()) {
				return xTaskGetTickCountFromISR();
			} else {
				return xTaskGetTickCount();
			}
		}


		inline static bool wMailBoxPut(tMailBoxHandle &handle, const void *pItem, tTime timeOut) {
			if (wInHandlerMode()) {
				return (xQueueSendFromISR(handle, pItem, nullptr) == pdTRUE);
			} else {
				return (xQueueSend(handle, pItem, timeOut) == pdTRUE);
			}
		}


		inline static tMailBoxHandle wMailBoxCreate(std::uint16_t length, std::uint16_t itemSize, std::uint8_t *pBuffer, tMailBoxContext &context) {
#if (configSUPPORT_STATIC_ALLOCATION == 1)
			return xQueueCreateStatic(length, itemSize, pBuffer, &context);
#else
			return xQueueCreate(length, itemSize);
#endif
		}


		inline static bool wMailBoxGet(tMailBoxHandle &handle, void *pItem, tTime timeOut) {
			if (wInHandlerMode()) {
				return (xQueueReceiveFromISR(handle, pItem, nullptr) == pdTRUE);
			} else {
				return (xQueueReceive(handle, pItem, timeOut) == pdTRUE);
			}
		}


		inline static void wMailBoxDelete(tMailBoxHandle &queue) {
			vQueueDelete(queue);
		}
	};
}
