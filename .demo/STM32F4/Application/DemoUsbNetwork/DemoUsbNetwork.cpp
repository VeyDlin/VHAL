#include <DemoUsbNetwork/DemoUsbNetwork.h>
#include <DemoUsbNetwork/Descriptors/NetworkDescriptors.h>
#include <DemoUsbNetwork/Network/Entropy.h>
#include <DemoUsbNetwork/Network/NetworkStack.h>
#include <DemoUsbNetwork/Network/StreamService.h>
#include <DemoUsbNetwork/Network/WebService.h>
#include <Bsp.h>
#include <DemoProducts.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Usb/Descriptor/UsbHexStringDescriptor.h>
#include <Protocols/Usb/Descriptor/UsbSerialNumber.h>
#include <array>
#include <span>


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


namespace DemoUsbNetwork {
uint32 StackNowMs() {
	return static_cast<uint32>(System::GetMs());
}


uint32 StackRandomWord() {
	return Entropy::NextWord();
}


namespace {
	// The NCM function, the USB device on it, the stack over the function and its DHCP server. Everything is static, as the demo's objects are.
	NetworkNcm ncm(NetworkUsb::Function(0));
	std::array<UsbFunction*, 1> functions = { &ncm };
	UsbDevice usb(Bsp::usbAdapter, NetworkUsb::Set, functions);
	Stack stack(ncm);
	Runner runner(stack);
	DhcpServerType dhcp(stack);

	// The threads: the HTTP server, and the three stream services, each with its own listener and one connection at a time.
	WebThread webThread(runner);
	StreamService echoService(StreamKind::echo, 7U, runner);
	StreamService discardService(StreamKind::discard, 9U, runner);
	StreamService charactersService(StreamKind::characters, 19U, runner);

	// The serial number and the MAC string are kept in static storage, because the device keeps their spans until it stops.
	std::array<uint8, 2 + 4 * Bsp::UniqueIdSize> serialDescriptor{};
	std::array<uint8, 2 + 4 * 6> macDescriptor{};

	const std::array<ThreadEntry, 4> threadList = { {
		{ "web", &webThread },
		{ "echo", &echoService },
		{ "discard", &discardService },
		{ "characters", &charactersService }
	} };


	// Reads the unique ID once and derives from it the serial number, the host's MAC (the string the host shows for its own adapter) and the
	// device's MAC. The same bytes give the same values after a reboot.
	ResultStatus SetIdentity() {
		std::array<uint8, Bsp::UniqueIdSize> uniqueId{};
		Bsp::ReadUniqueId(uniqueId);

		ResultStatus status = MakeUsbSerialNumberDescriptor(uniqueId, serialDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = usb.SetSerialNumber(serialDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::array<uint8, 6> hostMac{};
		MacAddress deviceMac{};
		DemoProducts::NetworkMacsFromUniqueId(uniqueId.data(), hostMac.data(), deviceMac.bytes);
		status = MakeUsbHexStringDescriptor(hostMac, macDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = usb.SetRuntimeString(ncm.MacStringIndex(), macDescriptor);
		if (status != ResultStatus::ok) {
			return status;
		}

		return ncm.SetMacAddress(deviceMac);
	}


	// The start failed: the demo does not run, and the kernel's assert values say where (the name of the step is the file).
	[[noreturn]] void Halt(const char* step) {
		VhalKernelAssert(step, 0);
	}
}


Runner& GetRunner() {
	return runner;
}


NetworkNcm& GetNetwork() {
	return ncm;
}


std::span<const ThreadEntry> GetThreads() {
	return threadList;
}


void Run() {
	if (SetIdentity() != ResultStatus::ok) {
		Halt("identity");
	}

	// The link is down until the host configures the device, so the address reports notReady and is kept.
	ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 7, 1), Ipv4Address(255, 255, 255, 0), Ipv4Address());
	if (addressed != ResultStatus::ok && addressed != ResultStatus::notReady) {
		Halt("address");
	}

	TcpIp::DhcpServerSettings leases;
	leases.firstAddress = Ipv4Address(192, 168, 7, 100);
	if (dhcp.Start(leases) != ResultStatus::ok) {
		Halt("dhcp");
	}

	runner.SetWork([]() -> void {
		usb.Process();
		dhcp.Poll();
	});

	RtosRunnerSettings settings;
	settings.priority = OS::ThreadPriority::aboveNormal;
	settings.name = "tcpip";
	if (runner.Start(settings) != ResultStatus::ok) {
		Halt("runner");
	}

	if (usb.Start(UsbDeviceAdapter::Parameters()) != ResultStatus::ok) {
		Halt("usb");
	}

	OS::Rtos::CreateThread(webThread, OS::ThreadPriority::normal, "web");
	OS::Rtos::CreateThread(echoService, OS::ThreadPriority::belowNormal, "echo");
	OS::Rtos::CreateThread(discardService, OS::ThreadPriority::belowNormal, "discard");
	OS::Rtos::CreateThread(charactersService, OS::ThreadPriority::belowNormal, "characters");

	OS::Rtos::Start();
}
}
