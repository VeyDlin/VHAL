#include <Bsp.h>
#include <OS/Rtos.h>


// The kernel's assert: configASSERT calls it with the file and the line. The values stay in variables that SWD reads, and the interrupts stop,
// so the device does not run on past a broken kernel.
namespace {
	const char* volatile kernelAssertFile __attribute__((used)) = nullptr;
	volatile int kernelAssertLine __attribute__((used)) = 0;
}


extern "C" void VhalKernelAssert(const char* file, int line) {
	kernelAssertFile = file;
	kernelAssertLine = line;
	__disable_irq();
	while (true) {}
}


// The stack of an overflowing thread is reported by its name, in place of the file of an assert.
extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char* taskName) {
	static_cast<void>(task);
	VhalKernelAssert(taskName, -1);
}


// The idle task is static, since the kernel has no heap: its memory is the two objects below.
extern "C" void vApplicationGetIdleTaskMemory(StaticTask_t** ppxIdleTaskTCBBuffer, StackType_t** ppxIdleTaskStackBuffer, uint32_t* pulIdleTaskStackSize) {
	static StaticTask_t idleTaskTcb;
	static StackType_t idleTaskStack[configMINIMAL_STACK_SIZE];
	*ppxIdleTaskTCBBuffer = &idleTaskTcb;
	*ppxIdleTaskStackBuffer = idleTaskStack;
	*pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
}


// The timer task's memory, for the same reason: the kernel has no heap.
extern "C" void vApplicationGetTimerTaskMemory(StaticTask_t** ppxTimerTaskTCBBuffer, StackType_t** ppxTimerTaskStackBuffer, uint32_t* pulTimerTaskStackSize) {
	static StaticTask_t timerTaskTcb;
	static StackType_t timerTaskStack[configTIMER_TASK_STACK_DEPTH];
	*ppxTimerTaskTCBBuffer = &timerTaskTcb;
	*ppxTimerTaskStackBuffer = timerTaskStack;
	*pulTimerTaskStackSize = configTIMER_TASK_STACK_DEPTH;
}
