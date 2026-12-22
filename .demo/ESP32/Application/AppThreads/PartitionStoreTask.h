#pragma once
#include <Application.h>
#include <DemoPartitionStore/DemoPartitionStore.h>


// The partition store demo's task. ESP-IDF counts the task stack in bytes (components/freertos/FreeRTOS-Kernel/include/freertos/task.h:315-316).
// The store and the partition object are static, so the stack holds only the frames.
class PartitionStoreTask : public ThreadStatic<4096> {
public:
	void Execute() override {
		DemoPartitionStore::Run();
	}
};
