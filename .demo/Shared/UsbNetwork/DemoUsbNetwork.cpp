#include <UsbNetwork/DemoUsbNetwork.h>
#include <UsbNetwork/BoardContract.h>
#include <UsbNetwork/Descriptors/NetworkDescriptors.h>
#include <UsbNetwork/Network/NetworkStack.h>
#include <UsbNetwork/Network/StreamService.h>
#include <UsbNetwork/Network/WebService.h>
#include <Board.h>
#include <DemoProducts.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Usb/Descriptor/UsbHexStringDescriptor.h>
#include <Protocols/Usb/Descriptor/UsbSerialNumber.h>
#include <array>
#include <span>


// The kernel's assert, defined by each board's kernel hooks: it stops with interrupts off and keeps the file and the line for SWD.
extern "C" [[noreturn]] void VhalKernelAssert(const char* file, int line);


static_assert(UsbNetworkBoard<Board>, "Board must give the members of UsbNetwork/BoardContract.h");


namespace DemoUsbNetwork {
uint32 StackNowMs() {
	return Board::NowMs();
}


uint32 StackRandomWord() {
	return Board::RandomWord();
}


namespace {
	// The NCM function, the USB device on it, the stack over the function and its DHCP server. Everything is static, as the demo's objects are.
	NetworkNcm ncm(NetworkUsb::Function(0));
	std::array<UsbFunction*, 1> functions = { &ncm };
	UsbDevice usb(Board::UsbAdapter(), NetworkUsb::Set, functions);
	Stack stack(ncm);
	Runner runner(stack);
	DhcpServerType dhcp(stack);

	// The threads: the HTTP server, and the three stream services, each with its own listener and one connection at a time.
	WebThread webThread(runner);
	StreamService echoService(StreamKind::echo, 7U, runner);
	StreamService discardService(StreamKind::discard, 9U, runner);
	StreamService charactersService(StreamKind::characters, 19U, runner);

	// The serial number and the MAC string are kept in static storage, because the device keeps their spans until it stops.
	std::array<uint8, 2 + 4 * Board::UniqueIdSize> serialDescriptor{};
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
		std::array<uint8, Board::UniqueIdSize> uniqueId{};
		Board::ReadUniqueId(uniqueId);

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

	// The board is the only server on this wire. After a restart it answers the PC, which asks for its old address, at once. Without this the PC
	// asks in vain for about 25 seconds before it starts anew.
	TcpIp::DhcpServerSettings leases;
	leases.firstAddress = Ipv4Address(192, 168, 7, 100);
	leases.authoritative = true;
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

	if (usb.Start(UsbDeviceAdapter::Parameters{ .highSpeed = Board::HighSpeed }) != ResultStatus::ok) {
		Halt("usb");
	}

	OS::Rtos::CreateThread(webThread, OS::ThreadPriority::normal, "web");
	OS::Rtos::CreateThread(echoService, OS::ThreadPriority::belowNormal, "echo");
	OS::Rtos::CreateThread(discardService, OS::ThreadPriority::belowNormal, "discard");
	OS::Rtos::CreateThread(charactersService, OS::ThreadPriority::belowNormal, "characters");

	Board::StartScheduler();
}
}
