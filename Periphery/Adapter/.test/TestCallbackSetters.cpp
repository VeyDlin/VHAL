#include <VHAL.h>
#include <Adapter/AdcAdapter.h>
#include <Adapter/CanAdapter.h>
#include <Adapter/CompAdapter.h>
#include <Adapter/DacAdapter.h>
#include <Adapter/DmaAdapter.h>
#include <Adapter/GpioAdapter.h>
#include <Adapter/I2cAdapter.h>
#include <Adapter/I2sAdapter.h>
#include <Adapter/PowerAdapter.h>
#include <Adapter/RtcAdapter.h>
#include <Adapter/SpiAdapter.h>
#include <Adapter/TimAdapter.h>
#include <Adapter/UartAdapter.h>
#include <Adapter/UsbDeviceAdapter.h>
#include <Adapter/Port/ENS/Adapter/WaveGeneratorAdapter.h>
#include <Adapter/Port/ESP32/Adapter/GPTimerAdapter.h>
#include <Adapter/Port/ESP32/Adapter/LedcAdapter.h>
#include <cstdio>
#include <type_traits>
#include <utility>

// Host tests for the Set-setters of the callback fields. A section is counted by the shim: simCriticalDepth is the number of
// open sections, and simCriticalHook runs at each enter and leave. The tests check two rules: the field is written inside the
// section, and a setter nests inside a section that is already open. A delegate setter is plain assignment inside the section.
// A callback field is a Callback::Function, which is trivially destructible, so no old callable is destroyed in a section.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCallbackSetters.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCallbackSetters.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define SETTER_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define SETTER_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// A callable that stores its id in lastId when it runs.
struct Recorder {
	int id;
	int* lastId;

	void operator()() const {
		*lastId = id;
	}
};


// A callable that counts its own destruction and the section depth at that moment. Only the object that owns the state
// counts: a move passes the ownership on, so a moved-from copy does not count.
struct DestroyProbe {
	int* destroyCount;
	int* depthAtDestroy;
	bool owns = true;

	DestroyProbe(int* count, int* depth)
		: destroyCount(count), depthAtDestroy(depth) { }

	DestroyProbe(const DestroyProbe& other)
		: destroyCount(other.destroyCount), depthAtDestroy(other.depthAtDestroy) { }

	DestroyProbe(DestroyProbe&& other) noexcept
		: destroyCount(other.destroyCount), depthAtDestroy(other.depthAtDestroy) {
		other.owns = false;
	}

	void operator()() const { }

	~DestroyProbe() {
		if (owns) {
			(*destroyCount)++;
			*depthAtDestroy = simCriticalDepth;
		}
	}
};


// A DMA adapter with no registers, as in TestDMAAdapter.cpp. Only the hooks the base needs are defined.
class FakeDma : public DmaAdapter<int> {
public:
	FakeDma() { }

	virtual void IrqHandler() override { }

	virtual ResultStatus GetStatus() override {
		return ResultStatus::ok;
	}

	virtual ResultStatus Stop() override {
		return ResultStatus::ok;
	}

protected:
	virtual ResultStatus StartTransfer(const uint8*, uint8*, uint32) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


// A USB device adapter with no hardware. The stubs do nothing; the tests only use the event delegates.
class FakeUsb : public UsbDeviceAdapter {
public:
	virtual ResultStatus Connect() override {
		return ResultStatus::ok;
	}

	virtual ResultStatus Disconnect() override {
		return ResultStatus::ok;
	}

	virtual bool IsConnected() const override {
		return false;
	}

	virtual ResultStatus SetAddress(uint8) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus OpenEndpoint(const EndpointConfig&) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus CloseEndpoint(uint8) override {
		return ResultStatus::ok;
	}

	virtual void CloseAllEndpoints() override { }

	virtual ResultStatus StartInTransfer(uint8, std::span<const uint8>, bool) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus StartOutTransfer(uint8, std::span<uint8>) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus Stall(uint8) override {
		return ResultStatus::ok;
	}

	virtual ResultStatus ClearStall(uint8) override {
		return ResultStatus::ok;
	}

	virtual bool IsStalled(uint8) const override {
		return false;
	}

	virtual ResultStatus RemoteWakeup() override {
		return ResultStatus::ok;
	}

	virtual uint16 GetFrameNumber() const override {
		return 0;
	}

	virtual void IrqHandler() override { }

	virtual ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


// The name of the delegate that ran last: 'A' or 'B', or '-' when none ran.
char lastBusReset = '-';


void RecordBusResetA(void*, UsbSpeed) {
	lastBusReset = 'A';
}


void RecordBusResetB(void*, UsbSpeed) {
	lastBusReset = 'B';
}


// Compile check: taking the address of a member function instantiates its definition. Every setter of every base the shim
// compiles is named here. The bases with a template parameter are instantiated with int, as the other tests do.
void InstantiateEverySetter() {
	(void)&AdcAdapter<int>::SetOnInterrupt;
	(void)&AdcAdapter<int>::SetOnError;

	(void)&CanAdapter<int>::SetOnReceive;
	(void)&CanAdapter<int>::SetOnTransmitComplete;
	(void)&CanAdapter<int>::SetOnBusStateChanged;
	(void)&CanAdapter<int>::SetOnError;

	(void)&CompAdapter<int>::SetOnInterrupt;

	(void)&DacAdapter<int>::SetOnError;

	(void)&DmaAdapter<int>::SetOnTransferComplete;
	(void)&DmaAdapter<int>::SetOnHalfTransfer;
	(void)&DmaAdapter<int>::SetOnError;

	(void)&GpioAdapter<>::SetOnInterrupt;

	(void)&I2cAdapter<int>::SetOnSlaveRead;
	(void)&I2cAdapter<int>::SetOnSlaveWrite;
	(void)&I2cAdapter<int>::SetOnSlaveEndTransfer;
	(void)&I2cAdapter<int>::SetOnError;
	(void)&I2cAdapter<int>::SetOnComplete;
	(void)&I2cAdapter<int>::SetOnSlaveAddressMatch;
	(void)&I2cAdapter<int>::SetOnSlaveStop;

	(void)&I2sAdapter<int>::SetOnInterrupt;
	(void)&I2sAdapter<int>::SetOnError;

	(void)&PowerAdapter<int>::SetOnVoltageChange;

	(void)&RtcAdapter<int>::SetOnAlarm;
	(void)&RtcAdapter<int>::SetOnWakeup;

	(void)&SpiAdapter<int>::SetOnInterrupt;
	(void)&SpiAdapter<int>::SetOnError;

	(void)&TimAdapter<int>::SetOnInputCaptureEvent;
	(void)&TimAdapter<int>::SetOnOutputCompareEvent;
	(void)&TimAdapter<int>::SetOnUpdateEvent;
	(void)&TimAdapter<int>::SetOnBreakInputEvent;
	(void)&TimAdapter<int>::SetOnBreak2InputEvent;
	(void)&TimAdapter<int>::SetOnTriggerDetectionEvent;
	(void)&TimAdapter<int>::SetOnCommutationEvent;

	(void)&UartAdapter<int>::SetOnInterrupt;
	(void)&UartAdapter<int>::SetOnError;

	(void)&FakeUsb::SetOnBusReset;
	(void)&FakeUsb::SetOnSetup;
	(void)&FakeUsb::SetOnTransferComplete;
	(void)&FakeUsb::SetOnSuspend;
	(void)&FakeUsb::SetOnResume;
	(void)&FakeUsb::SetOnStartOfFrame;
	(void)&FakeUsb::SetOnError;

	(void)&WaveGeneratorAdapter<int>::SetOnInterrupt;

	(void)&GPTimerAdapter::SetOnAlarm;

	(void)&LedcAdapter::SetOnFadeEnd;
}


// The field holds the old callable when the setter enters the section and the new one when it leaves. Both boundaries run
// inside the section, at depth 1.
void TestFieldChangesInsideSection() {
	int lastId = 0;
	FakeDma dma;
	dma.SetOnTransferComplete(Recorder{ 1, &lastId });

	int idAtEnter = -1;
	int idAtLeave = -1;
	int depthAtEnter = -1;
	int depthAtLeave = -1;
	simCriticalHook = [&](bool isEnable) {
		lastId = 0;
		dma.onTransferComplete();
		if (isEnable) {
			idAtEnter = lastId;
			depthAtEnter = simCriticalDepth;
		} else {
			idAtLeave = lastId;
			depthAtLeave = simCriticalDepth;
		}
	};

	dma.SetOnTransferComplete(Recorder{ 2, &lastId });
	simCriticalHook = nullptr;

	SETTER_EQ(idAtEnter, 1);
	SETTER_EQ(idAtLeave, 2);
	SETTER_EQ(depthAtEnter, 1);
	SETTER_EQ(depthAtLeave, 1);
	SETTER_EQ(simCriticalDepth, 0);

	lastId = 0;
	dma.onTransferComplete();
	SETTER_EQ(lastId, 2);
}


// The runtime destruction check is gone: a Callback::Function is trivially destructible, so a setter replaces the field with one
// plain copy inside the section and destroys nothing. A callable with a destructor is refused at compile time by the Function
// (its Store static_asserts), so a DestroyProbe can no longer be stored. The checks below pin the field types the setters use.
static_assert(!std::is_trivially_destructible_v<DestroyProbe>, "DestroyProbe has a destructor, so a Callback::Function refuses it");

static_assert(std::is_trivially_destructible_v<decltype(std::declval<AdcAdapter<int>&>().onInterrupt)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<AdcAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<CanAdapter<int>&>().onReceive)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<CanAdapter<int>&>().onTransmitComplete)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<CanAdapter<int>&>().onBusStateChanged)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<CanAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<CompAdapter<int>&>().onInterrupt)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<DacAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<DmaAdapter<int>&>().onTransferComplete)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<DmaAdapter<int>&>().onHalfTransfer)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<DmaAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<GpioAdapter<>&>().onInterrupt)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onSlaveRead)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onSlaveWrite)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onSlaveEndTransfer)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onError)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onComplete)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onSlaveAddressMatch)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2cAdapter<int>&>().onSlaveStop)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2sAdapter<int>&>().onInterrupt)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<I2sAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<PowerAdapter<int>&>().onVoltageChange)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<RtcAdapter<int>&>().onAlarm)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<RtcAdapter<int>&>().onWakeup)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<SpiAdapter<int>&>().onInterrupt)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<SpiAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onInputCaptureEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onOutputCompareEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onUpdateEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onBreakInputEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onBreak2InputEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onTriggerDetectionEvent)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<TimAdapter<int>&>().onCommutationEvent)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<UartAdapter<int>&>().onInterrupt)>);
static_assert(std::is_trivially_destructible_v<decltype(std::declval<UartAdapter<int>&>().onError)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<WaveGeneratorAdapter<int>&>().onInterrupt)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<GPTimerAdapter&>().onAlarm)>);

static_assert(std::is_trivially_destructible_v<decltype(std::declval<LedcAdapter&>().onFadeEnd)>);


// A setter called while the caller's section is open nests: the depth comes back to the caller's level.
void TestNestedInsideOpenSection() {
	int lastId = 0;
	FakeDma dma;
	dma.SetOnTransferComplete(Recorder{ 3, &lastId });

	uint32 entersBefore = simCriticalEnters;
	System::CriticalSection(true);
	dma.SetOnTransferComplete(Recorder{ 5, &lastId });

	SETTER_EQ(simCriticalDepth, 1);
	SETTER_EQ(simCriticalEnters - entersBefore, 2);

	dma.onTransferComplete();
	SETTER_EQ(lastId, 5);

	System::CriticalSection(false);
	SETTER_EQ(simCriticalDepth, 0);
}


// A setter with a null callable clears the field.
void TestSetterWithEmptyCallable() {
	int lastId = 0;
	FakeDma dma;
	dma.SetOnError(Recorder{ 6, &lastId });

	dma.SetOnError(nullptr);
	SETTER_TRUE(!dma.onError);
}


// The delegate setter assigns inside one section. The field holds the old delegate at enter and the new one at leave.
void TestDelegateSetter() {
	FakeUsb usb;
	SETTER_TRUE(!usb.onBusReset);

	usb.SetOnBusReset(Callback::Delegate<void(UsbSpeed speed)>::FromRaw(RecordBusResetA));
	lastBusReset = '-';
	usb.onBusReset(static_cast<UsbSpeed>(1));
	SETTER_TRUE(lastBusReset == 'A');

	char seenAtEnter = '-';
	char seenAtLeave = '-';
	int depthAtEnter = -1;
	int depthAtLeave = -1;
	simCriticalHook = [&](bool isEnable) {
		lastBusReset = '-';
		usb.onBusReset(static_cast<UsbSpeed>(0));
		if (isEnable) {
			seenAtEnter = lastBusReset;
			depthAtEnter = simCriticalDepth;
		} else {
			seenAtLeave = lastBusReset;
			depthAtLeave = simCriticalDepth;
		}
	};

	uint32 entersBefore = simCriticalEnters;
	usb.SetOnBusReset(Callback::Delegate<void(UsbSpeed speed)>::FromRaw(RecordBusResetB));
	simCriticalHook = nullptr;

	SETTER_EQ(simCriticalEnters - entersBefore, 1);
	SETTER_TRUE(seenAtEnter == 'A');
	SETTER_TRUE(seenAtLeave == 'B');
	SETTER_EQ(depthAtEnter, 1);
	SETTER_EQ(depthAtLeave, 1);
	SETTER_EQ(simCriticalDepth, 0);

	lastBusReset = '-';
	usb.onBusReset(static_cast<UsbSpeed>(2));
	SETTER_TRUE(lastBusReset == 'B');
}


}


int main() {
	InstantiateEverySetter();
	TestFieldChangesInsideSection();
	TestNestedInsideOpenSection();
	TestSetterWithEmptyCallable();
	TestDelegateSetter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestCallbackSetters: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestCallbackSetters: all checks passed\n");
	return 0;
}
