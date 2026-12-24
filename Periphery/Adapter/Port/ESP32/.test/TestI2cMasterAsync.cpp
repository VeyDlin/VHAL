#include <VHAL.h>
#include <driver/i2c_master.h>
#include <freertos/task.h>
#include <Adapter/Port/ESP32/Common/I2cAdapterESP.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Host tests for the asynchronous master of the ESP32 I2C adapter. The adapter creates a worker task on its first asynchronous
// call, and the shim's xTaskCreate keeps the task's code and argument. Each test runs that code on a thread of its own, with the thread's
// freertosCurrentTask set to the task, and joins the thread. Every join has a real-time guard: a thread that does not end in time ends the
// test binary with a failure, so a stuck worker can not hang the suite.

namespace {


constexpr int joinGuardMs = 2000;
constexpr int waitGuardMs = 2000;
constexpr uint8 deviceAddress = 0x42;


int failureCount = 0;


// The adapter's asynchronous state. The state is protected, and the public calls do not show it once the adapter is deinitialized.
class I2cAdapterESPProbe : public I2cAdapterESP {
public:
	using I2cAdapterESP::I2cAdapterESP;

	ResultStatus AsyncState() const {
		return state;
	}
};


// The callbacks run on the worker. Each writes its fields before it increments its count, so a test that sees the count reads them.
std::atomic<int> completeCount{ 0 };
std::atomic<int> errorCount{ 0 };
I2cAdapterESP::Error lastErrorKind = I2cAdapterESP::Error::None;
std::thread::id completeThread;
I2cAdapterESP *callbackAdapter = nullptr;
ResultStatus callbackDeinitStatus = ResultStatus::notSupported;
ResultStatus callbackStartStatus = ResultStatus::notSupported;
std::vector<uint8> callbackBytes = { 0xA1, 0xB2, 0xC3 };


void ExpectTrue(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cMasterAsync.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define I2C_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// A thread that runs one body. The flag is set when the body returns.
struct TestThread {
	std::thread thread;
	std::shared_ptr<std::atomic<bool>> finished;
};


template<typename Body>
TestThread StartThread(Body body) {
	TestThread test;
	test.finished = std::make_shared<std::atomic<bool>>(false);
	std::shared_ptr<std::atomic<bool>> finished = test.finished;
	test.thread = std::thread([body, finished]() {
		body();
		*finished = true;
	});
	return test;
}


// Joins a thread within joinGuardMs of real time. A thread that does not end is reported, and the binary ends with a failure: a detached
// thread would keep using this test's objects after they are gone.
void JoinThread(TestThread &test, int line) {
	std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(joinGuardMs);
	while (!*test.finished) {
		if (std::chrono::steady_clock::now() >= deadline) {
			failureCount++;
			std::fprintf(stderr, "TestI2cMasterAsync.cpp:%d: the thread did not end within %d ms\n", line, joinGuardMs);
			std::fflush(stderr);
			std::_Exit(1);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	test.thread.join();
}


// Waits, within waitGuardMs of real time, until pred holds. A wait that does not end fails the test and ends the binary.
template<typename Pred>
void WaitWithin(Pred pred, const char *expression, int line) {
	std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitGuardMs);
	while (!pred()) {
		if (std::chrono::steady_clock::now() >= deadline) {
			failureCount++;
			std::fprintf(stderr, "TestI2cMasterAsync.cpp:%d: the wait for %s did not end within %d ms\n", line, expression, waitGuardMs);
			std::fflush(stderr);
			std::_Exit(1);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}


#define I2C_WAIT(condition) \
	WaitWithin( \
		[&]() -> bool { \
			return (condition); \
		}, \
		#condition, __LINE__)


// The worker task the adapter created last. Its code and argument run on a thread, which is the task for freertosCurrentTask.
TestThread StartWorker() {
	const int index = freertosTaskCount - 1;
	TaskFunction_t code = freertosTaskCodes[index];
	void *argument = freertosTaskArguments[index];
	TaskHandle_t handle = &freertosTaskIds[index];

	return StartThread([code, argument, handle]() {
		freertosCurrentTask = handle;
		code(argument);
	});
}


bool CallLogHas(const std::string &name) {
	return std::find(freertosCallLog.begin(), freertosCallLog.end(), name) != freertosCallLog.end();
}


void OnComplete() {
	completeThread = std::this_thread::get_id();
	completeCount++;
}


void OnError(I2cAdapterESP::Error kind) {
	lastErrorKind = kind;
	errorCount++;
}


void ResetCallbacks() {
	completeCount = 0;
	errorCount = 0;
	lastErrorKind = I2cAdapterESP::Error::None;
	completeThread = std::thread::id();
	callbackAdapter = nullptr;
	callbackDeinitStatus = ResultStatus::notSupported;
	callbackStartStatus = ResultStatus::notSupported;
}


void ResetStub() {
	for (i2c_master_bus_t &bus : i2cStubRegistry.buses) {
		bus.inUse = false;
		bus.deviceCount = 0;
	}
	for (i2c_master_dev_t &device : i2cStubRegistry.devices) {
		device.inUse = false;
		device.bus = nullptr;
	}
	i2cStubRegistry.calls.clear();
	i2cStubRegistry.failCall = nullptr;
	i2cStubRegistry.transferResult = ESP_OK;
	i2cStubRegistry.transfersStarted = 0;
	i2cStubRegistry.transfersHeld = false;
	i2cStubRegistry.transmittedBytes.clear();
	freertosCallLog.clear();
	freertosLiveTasks.clear();
	{
		std::lock_guard<std::mutex> guard(freertosNotifyLock);
		freertosNotifyCounts.clear();
	}
	freertosTaskCount = 0;
	freertosCurrentTask = nullptr;
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
	ResetCallbacks();
}


// A master port on the first bus, with its callbacks set. The port is initialised in master mode.
void StartMaster(I2cAdapterESP &adapter) {
	I2cAdapterESP::Parameters parameters;
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::ok);
	adapter.SetOnComplete(OnComplete);
	adapter.SetOnError(OnError);
}


const std::vector<uint8> rawBytes = { 0xA1, 0xB2, 0xC3 };


// The start of a raw write (addressSize 0) sends exactly the data bytes, and its completion runs on the worker task.
void TestAsyncWriteCompletes() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	std::vector<uint8> bytes = rawBytes;
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();

	I2C_WAIT(completeCount == 1);
	I2C_TRUE(completeThread == worker.thread.get_id());
	I2C_TRUE(errorCount == 0);
	I2C_TRUE(adapter.Await() == ResultStatus::ok);
	I2C_TRUE(i2cStubRegistry.transmittedBytes == rawBytes);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	I2C_WAIT(completeCount == 2);
	I2C_TRUE(adapter.Await() == ResultStatus::ok);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// A read with addressSize 1 writes the register byte, then reads the data, and its completion runs on the worker task.
void TestAsyncReadCompletes() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	uint8 data[4] = {};
	const uint8 command = 0x10;
	I2C_TRUE(adapter.ReadByteArrayAsync(deviceAddress, command, 1, data, sizeof(data)) == ResultStatus::ok);
	TestThread worker = StartWorker();

	I2C_WAIT(completeCount == 1);
	I2C_TRUE(completeThread == worker.thread.get_id());
	I2C_TRUE(errorCount == 0);
	I2C_TRUE(adapter.Await() == ResultStatus::ok);
	I2C_TRUE(i2cStubRegistry.transmittedBytes == std::vector<uint8>({ command }));

	I2C_TRUE(adapter.ReadByteArrayAsync(deviceAddress, command, 1, data, sizeof(data)) == ResultStatus::ok);
	I2C_WAIT(completeCount == 2);
	I2C_TRUE(adapter.Await() == ResultStatus::ok);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// Each failure the IDF returns ends the transfer with its error kind: a NACK, a timeout of the bus lock, and any other failure.
// The next start is ok after each.
void TestErrorMapping() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	struct Case {
		esp_err_t code;
		I2cAdapterESP::Error kind;
	};
	const std::vector<Case> cases = {
		{ ESP_ERR_INVALID_STATE, I2cAdapterESP::Error::AcknowledgeFailure },
		{ ESP_ERR_TIMEOUT, I2cAdapterESP::Error::Busy },
		{ ESP_FAIL, I2cAdapterESP::Error::MisplacedStartStop },
	};

	std::vector<uint8> bytes = rawBytes;
	TestThread worker;
	int completed = 0;
	for (std::size_t index = 0; index < cases.size(); index++) {
		i2cStubRegistry.transferResult = cases[index].code;
		I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
		if (index == 0) {
			worker = StartWorker();
		}

		const int expectedErrors = static_cast<int>(index) + 1;
		I2C_WAIT(errorCount == expectedErrors);
		I2C_TRUE(lastErrorKind == cases[index].kind);
		I2C_TRUE(completeCount == completed);
		I2C_TRUE(adapter.Await() == ResultStatus::error);

		i2cStubRegistry.transferResult = ESP_OK;
		I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
		completed++;
		I2C_WAIT(completeCount == completed);
	}

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// While a transfer runs, a second asynchronous start and a blocking call return busy. After the release, both work.
void TestBusyWhileRunning() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	std::vector<uint8> bytes = rawBytes;
	const uint32 size = static_cast<uint32>(bytes.size());
	I2cStubHoldTransfers(true);
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), size) == ResultStatus::ok);
	TestThread worker = StartWorker();
	I2C_WAIT(i2cStubRegistry.transfersStarted == 1U);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), size) == ResultStatus::busy);
	I2C_TRUE(adapter.ReadByteArrayAsync(deviceAddress, 0x10, 1, bytes.data(), size) == ResultStatus::busy);
	I2C_TRUE(adapter.WriteByteArray(deviceAddress, 0, 0, bytes.data(), size) == ResultStatus::busy);

	I2cStubHoldTransfers(false);
	I2C_WAIT(completeCount == 1);
	I2C_TRUE(errorCount == 0);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), size) == ResultStatus::ok);
	I2C_WAIT(completeCount == 2);
	I2C_TRUE(adapter.WriteByteArray(deviceAddress, 0, 0, bytes.data(), size) == ResultStatus::ok);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// In slave mode both asynchronous calls return busy, and no task is created.
void TestBusyInSlaveMode() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	I2cAdapterESP::Parameters parameters;
	parameters.mode = I2cAdapterESP::Mode::Slave;
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::ok);

	std::vector<uint8> bytes = rawBytes;
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::busy);
	I2C_TRUE(adapter.ReadByteArrayAsync(deviceAddress, 0x10, 1, bytes.data(), 2) == ResultStatus::busy);
	I2C_TRUE(!CallLogHas("xTaskCreate"));
	I2C_TRUE(freertosTaskCount == 0);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
}


// A blocking write creates no task. The first asynchronous start creates one.
void TestNoTaskBeforeTheFirstAsyncCall() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	std::vector<uint8> bytes = rawBytes;
	I2C_TRUE(adapter.WriteByteArray(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	I2C_TRUE(!CallLogHas("xTaskCreate"));
	I2C_TRUE(freertosTaskCount == 0);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	I2C_TRUE(CallLogHas("xTaskCreate"));
	I2C_TRUE(freertosTaskCount == 1);
	TestThread worker = StartWorker();

	I2C_WAIT(completeCount == 1);
	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// A port that is deinitialized returns noInit from both asynchronous calls, and creates no task.
void TestNoInit() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);
	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);

	std::vector<uint8> bytes = rawBytes;
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::noInit);
	I2C_TRUE(adapter.ReadByteArrayAsync(deviceAddress, 0x10, 1, bytes.data(), 2) == ResultStatus::noInit);
	I2C_TRUE(freertosTaskCount == 0);
}


// Deinitialization waits for a running transfer. It has not returned after 20 ms, and returns once the transfer ends. onComplete ran before
// it returned, the task was deleted, and the worker thread ended.
void TestDeinitializationWaitsForTheTransfer() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	std::vector<uint8> bytes = rawBytes;
	I2cStubHoldTransfers(true);
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();
	I2C_WAIT(i2cStubRegistry.transfersStarted == 1U);

	struct DeinitState {
		std::atomic<bool> returned{ false };
		ResultStatus status = ResultStatus::notSupported;
		int completesAtReturn = -1;
	};
	std::shared_ptr<DeinitState> state = std::make_shared<DeinitState>();
	TestThread deinit = StartThread([state, &adapter]() {
		state->status = adapter.Deinitialization();
		state->completesAtReturn = completeCount.load();
		state->returned = true;
	});

	// The clock is not moved: the wait has no limit to pass, and it ends only when the transfer does.
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	I2C_TRUE(!state->returned);

	I2cStubHoldTransfers(false);
	JoinThread(deinit, __LINE__);
	I2C_TRUE(state->status == ResultStatus::ok);
	I2C_TRUE(state->completesAtReturn == 1);
	// The worker says that it has ended before it deletes itself, so the call log is read after its thread.
	JoinThread(worker, __LINE__);
	I2C_TRUE(CallLogHas("vTaskDelete"));
}


// A Deinitialization that waits longer than the adapter's timeout plus 100 ms gives up, changes nothing, and a later call finishes the work.
// The clock moves only inside that wait, from the delay hook the wait calls on this thread, so no other thread writes System::tickLow.
void TestDeinitializationGivesUpAfterTheLimit() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);
	adapter.SetTimeout(1000);

	std::vector<uint8> bytes = rawBytes;
	I2cStubHoldTransfers(true);
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();
	I2C_WAIT(i2cStubRegistry.transfersStarted == 1U);

	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		System::tickLow = System::tickLow + delay;
		return true;
	};
	ResultStatus limited = adapter.Deinitialization();
	System::rtosDelayMsHandle = nullptr;
	I2C_TRUE(limited == ResultStatus::timeout);
	I2C_TRUE(!CallLogHas("vTaskDelete"));

	I2cStubHoldTransfers(false);
	I2C_WAIT(completeCount == 1);
	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
	I2C_TRUE(CallLogHas("vTaskDelete"));
}


// onComplete calls Deinitialization. The call returns on the worker without waiting for itself, and the worker ends with no deadlock.
void TestDeinitializationFromTheCallback() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);
	callbackAdapter = &adapter;
	adapter.SetOnComplete([]() {
		completeThread = std::this_thread::get_id();
		completeCount++;
		callbackDeinitStatus = callbackAdapter->Deinitialization();
	});

	std::vector<uint8> bytes = rawBytes;
	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, bytes.data(), static_cast<uint32>(bytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();

	JoinThread(worker, __LINE__);
	I2C_TRUE(completeCount == 1);
	I2C_TRUE(callbackDeinitStatus == ResultStatus::ok);
	I2C_TRUE(CallLogHas("vTaskDelete"));
}


// The two calls the ESP32 port does not make asynchronously stay notSupported.
void TestAsyncOnlyCallsStayNotSupported() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);

	uint8 list[4] = {};
	I2C_TRUE(adapter.CheckDeviceAsync(deviceAddress) == ResultStatus::notSupported);
	Result<uint8> scan = adapter.ScanAsync(list, sizeof(list));
	I2C_TRUE(scan.IsErr() && scan.Error() == ResultStatus::notSupported);
	I2C_TRUE(!CallLogHas("xTaskCreate"));

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
}


// The first completion starts the next transfer. The second completion ends the test, so the callback starts nothing more.
void OnCompleteStartsNext() {
	completeThread = std::this_thread::get_id();
	completeCount++;
	if (completeCount == 1) {
		callbackStartStatus = callbackAdapter->WriteByteArrayAsync(deviceAddress, 0, 0, callbackBytes.data(), static_cast<uint32>(callbackBytes.size()));
	}
}


// The first completion starts a transfer, and then stops the worker while that transfer is pending.
void OnCompleteStartsThenStops() {
	completeThread = std::this_thread::get_id();
	completeCount++;
	callbackStartStatus = callbackAdapter->WriteByteArrayAsync(deviceAddress, 0, 0, callbackBytes.data(), static_cast<uint32>(callbackBytes.size()));
	callbackDeinitStatus = callbackAdapter->Deinitialization();
}


// onComplete starts the next asynchronous transfer, as a VUB link does. The second transfer runs and completes on the same worker.
void TestStartFromTheCallback() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);
	callbackAdapter = &adapter;
	adapter.SetOnComplete(OnCompleteStartsNext);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, callbackBytes.data(), static_cast<uint32>(callbackBytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();

	I2C_WAIT(completeCount == 2);
	I2C_TRUE(callbackStartStatus == ResultStatus::ok);
	I2C_TRUE(completeThread == worker.thread.get_id());
	I2C_TRUE(errorCount == 0);
	I2C_TRUE(i2cStubRegistry.transfersStarted == 2U);
	I2C_TRUE(adapter.Await() == ResultStatus::ok);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	JoinThread(worker, __LINE__);
}


// A stop while a request is pending: the worker does not run the request, and it fails it with busy, so state is not left busy.
// Only the worker's own callback can make this order: a start from another task is refused once the stop is set.
void TestPendingRequestAtStopFailsAsBusy() {
	ResetStub();
	I2cAdapterESPProbe adapter(I2C_NUM_0, 4, 5);
	StartMaster(adapter);
	callbackAdapter = &adapter;
	adapter.SetOnComplete(OnCompleteStartsThenStops);

	I2C_TRUE(adapter.WriteByteArrayAsync(deviceAddress, 0, 0, callbackBytes.data(), static_cast<uint32>(callbackBytes.size())) == ResultStatus::ok);
	TestThread worker = StartWorker();
	JoinThread(worker, __LINE__);

	I2C_TRUE(completeCount == 1);
	I2C_TRUE(callbackStartStatus == ResultStatus::ok);
	I2C_TRUE(callbackDeinitStatus == ResultStatus::ok);
	I2C_TRUE(i2cStubRegistry.transfersStarted == 1U);
	I2C_TRUE(errorCount == 1);
	I2C_TRUE(lastErrorKind == I2cAdapterESP::Error::Busy);
	I2C_TRUE(adapter.AsyncState() == ResultStatus::error);
	I2C_TRUE(CallLogHas("vTaskDelete"));
}


void RunTest(void (*test)()) {
	test();
}


}


int main() {
	RunTest(TestNoTaskBeforeTheFirstAsyncCall);
	RunTest(TestAsyncWriteCompletes);
	RunTest(TestAsyncReadCompletes);
	RunTest(TestErrorMapping);
	RunTest(TestBusyWhileRunning);
	RunTest(TestBusyInSlaveMode);
	RunTest(TestNoInit);
	RunTest(TestDeinitializationWaitsForTheTransfer);
	RunTest(TestDeinitializationGivesUpAfterTheLimit);
	RunTest(TestDeinitializationFromTheCallback);
	RunTest(TestStartFromTheCallback);
	RunTest(TestPendingRequestAtStopFailsAsBusy);
	RunTest(TestAsyncOnlyCallsStayNotSupported);

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2cMasterAsync: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2cMasterAsync: all checks passed\n");
	return 0;
}
