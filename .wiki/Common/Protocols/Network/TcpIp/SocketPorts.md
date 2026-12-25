# TCP/IP: socket ports

The socket ports put the stack behind the socket contracts of the application. `SocketPort` is a [SocketAdapter](../../../../Periphery/Adapter/SocketAdapter.md) for one client connection. `SocketListenerPort` is a [SocketListenerAdapter](../../../../Periphery/Adapter/SocketListenerAdapter.md) with a pool of `SocketPort`s for the connections it accepts. `DatagramPort` is a [DatagramAdapter](../../../../Periphery/Adapter/DatagramAdapter.md) for one UDP socket. The HTTP, WebSocket and MQTT code uses those contracts, so it runs over the stack without a change.

The ports are in `SocketPort.h`, `SocketListenerPort.h` and `DatagramPort.h`. A port reaches its stack only through its runner: every call of the stack goes through the runner's `Call()`, and every wait through its `Wait()`. There are two runners, `CooperativeRunner.h` and `RtosRunner.h`.

## Runner

Do you need a thread? With one task that makes the calls and polls the stack in its loop, `CooperativeRunner` is enough, and it costs nothing. You need `RtosRunner` when more than one thread uses the socket ports, or when a thread has to sleep until the stack has work to do.

| | `CooperativeRunner` | `RtosRunner` |
|---|---|---|
| Thread | None: the caller's task runs the stack | One thread of its own, with `StackDepth` words of stack |
| Lock | None | One `OS::Mutex` around each `Call()` and each pass of the thread |
| `Call(function)` | Runs `function(stack)` at once | Waits for the lock, runs the function, then checks the stack's next deadline |
| `Wait(timeoutMs, condition)` | Polls the stack and asks `condition(stack)` in a loop. It does not sleep | Asks the condition under the lock, then sleeps on an event until the thread signals a pass, or until the time-out. It does not poll |
| `WaitForActivity(seen, timeoutMs)` | Not available | Sleeps until a pass that a signal, a due deadline or a frame caused has counted, or until the time-out |
| Who may call | The one task | Any thread except the runner's own, under the rules of [Who calls what](#who-calls-what) |
| Cost | Nothing | The thread's stack, one mutex, one event, and one bit of an event group for each waiter |

`CooperativeRunner<InterfaceType>` has no thread and no lock. `Call(function)` runs `function(stack)` at once and returns its result. `Wait(timeoutMs, condition)` polls the stack, asks `condition(stack)`, and repeats until the answer is true or `timeoutMs` has passed on the interface's clock. A timeout of 0 is one poll and one question, and `Wait` returns the last answer of the condition. The timeout is compared as a difference of two clock readings, so it holds across the wrap of the clock.

A runner is any type with `StackType`, `HasOwnThread`, `Call` and `Wait` (`StackRunner.h`), and with `Wake()` when `HasOwnThread` is true. `HasOwnThread` is false for `CooperativeRunner` and true for `RtosRunner`. A port reads it where the two differ: for a name that another thread is resolving (see [SocketPort](#socketport)), and in `Close()`, which wakes the thread.

**Who polls.** With `CooperativeRunner`, the calls of a port that wait poll the stack while they wait: `Open()`, `Resolve()`, a read with an I/O timeout, and a write that finds no room. A read with an I/O timeout of 0 polls once when nothing is in the ring. A loop that makes only the calls that do not wait, for a while, must call the interface's `Poll()` itself: the acknowledgments, the retransmissions and the rest of a closed connection move only in `Poll()`.

With `RtosRunner`, only the runner's thread polls the stack. A waiting call of a port asks its condition and sleeps; the thread's passes change what it asks.

## Runner with a thread

`RtosRunner<InterfaceType, StackDepth, WaiterCount = 8>` (`RtosRunner.h`) runs the stack in a thread of its own. Several threads may each have a port on one runner, and each port waits for its own event instead of polling the stack. `StackDepth` is the stack of the thread, in words, as `Thread.h` gives it. `WaiterCount` is the number of threads that may wait at once. It is the number of bits of the waiters' event group, from 1 to 24. FreeRTOS gives an event group 24 bits when `configUSE_16_BIT_TICKS` is 0, and 8 bits when it is 1, so with 16-bit ticks use at most 8 waiters. A thread that finds no free bit asks again every `pollIntervalMs`.

### How to turn it on

The runner needs the RTOS choice and nothing more. The FreeRTOS kernel needs static allocation, since a thread is a `ThreadStatic`, and it needs at least six priority levels, since `aboveNormal` is 5. The examples on this page use these settings.

```text
// VHALConfig.h of the application
#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS
```

```text
// FreeRTOSConfig.h of the application
#define configSUPPORT_STATIC_ALLOCATION 1
#define configTICK_RATE_HZ ((TickType_t)1000)
#define configUSE_16_BIT_TICKS 0
```

Set `configTICK_RATE_HZ` for the rounding that the next section describes. A runner's wait is never shorter than the time asked, and never shorter than one tick.

`Start(settings)` takes an `RtosRunnerSettings`:

| Setting | Default | Meaning for latency and power |
|---|---|---|
| `pollIntervalMs` | 2 | The sleep of a pass when the link has no service handler, so the thread wakes this often for frames. It is also the sleep of a waiter that finds no free bit. Shorter means lower latency and more wake-ups |
| `maximumSleepMs` | 100 | The longest sleep of a pass. The DHCP and DNS timers have no deadline of their own, so they run this late at most. Longer means fewer wake-ups and less power |
| `priority` | `aboveNormal` | The priority of the thread, which is advice for latency and not a rule of correctness: see [Who calls what](#who-calls-what) |
| `name` | `"tcpip"` | The name of the thread |

A link with a service handler (see [EthernetLink](../EthernetLink.md#service)) wakes the thread when it has work, so the thread sleeps until then and `pollIntervalMs` is not used for the link. `Start()` installs that handler on the link. Install it before the link starts, since a link refuses a handler once it runs. An NCM function refuses it once it is configured, so start the runner before the device. A link that refuses the handler is polled every `pollIntervalMs`.

The rounding: `OS::Rtos` rounds each wait up to whole ticks and then one tick more. At 100 ticks per second a `pollIntervalMs` of 2 is 20 ms, and a `maximumSleepMs` of 100 is 110 ms. At 1000 ticks per second they are 3 ms and 101 ms. So at 100 ticks per second a link without a service handler is polled only every 20 ms. Use 1000 ticks per second, or a link with the handler, when the poll interval matters.

No latency or power figure is given here, since none has been measured on a board. The RAM and text of the runner are measured in the demo of step 5 (see [Readme](Readme.md#stage-plan)).

`Start()` returns `busy` when the runner runs already, and `invalidParameter` for a zero `pollIntervalMs` or `maximumSleepMs`. Both are cut to 30000 ms.

`GetUnusedStackBytes()` returns the unused stack of the runner's thread, from the port's measure of the thread. It is `noInit` before `Start()`, and `notSupported` where the port does not measure stacks, as the host does. A status page reads it next to the stacks of the other threads.

### Who calls what

The runner's `Call()`, `Wait()` and `WaitForActivity()` may be called from any thread except the runner's own. They hold the lock of the stack while they run, so they must not be called from:

- the work function given to `SetWork()`, or a handler of the stack (UDP, DHCP, ARP);
- a function given to `Call()`, or the condition of `Wait()`.

Such a call locks the stack's mutex a second time. FreeRTOS blocks the caller for ever, and the host port stops with a message.

- `SetWork()` and `Start()` are called once, from one thread, before any other thread uses the runner. `SetWork()` runs its function in each pass of the thread, with the stack held, after the thread has polled the stack. Its work is short: it must not wait or sleep.
- The thread polls the stack. `Wait()` does not poll: it asks its condition, and the thread's passes change what it asks.
- `Wake()` makes the thread's pass now, and every waiting call asks its condition again after it. It takes no lock, so it may be called from any thread, from an interrupt and from inside a call of the stack. The ports call it after each `Close()`, so a wait for a closed port ends at once. An application calls it when its work function has something to do. A pass that `Wake()` causes counts for `WaitForActivity()`, as a signal of the link does. Before `Start()` it does nothing.
- The service handler of the link only signals the thread, so a link may call it from an interrupt or from inside `SendFrame()`.
- The runner lives as long as the program. There is no `Stop()`: the OS layer cannot end a thread, so a runner must outlive its threads, and a port must not be destroyed while another thread waits in it.
- The time-outs of `Wait()` and `WaitForActivity()` run on the interface's clock, as they do with `CooperativeRunner`.
- The clock function of the stack is called from the thread and from the callers, with the lock and without it. It must be safe to call from several threads at once.

**Priorities.** A caller that finds the stack's lock free, and nobody waiting for it, takes the lock at once. Otherwise it takes the gate and waits for the lock with the gate held, so the callers that come after it wait at the gate, and the one that has just given the lock back cannot take it again before the one that waits. A caller that loops does not keep the thread out, and the thread does not keep a caller out, on one core or on two. The gate is not a strict queue: FreeRTOS wakes the first task that waits for a mutex and does not hand the mutex over, so a task that is still on its way to the gate can be overtaken a few times. For latency, give the thread a priority above that of its callers: a caller of higher priority runs ahead of the thread while it holds the stack, and the thread then waits for it.

### What goes wrong

Each item says what one sees.

- **A caller above the thread's priority.** The thread waits for the stack while that caller runs. A caller that loops without a wait keeps the stack from its passes, so the acknowledgments and retransmissions come late, and the connections of the peer give up. Give the thread the highest priority of the tasks that call the runner, for latency.
- **A call of the runner inside `Call()`, a `Wait()` condition, the work function, or a stack handler.** That is a second lock of the mutex. On FreeRTOS the task stops in its lock for ever, and the whole stack stops with it. On the host the port prints `VHAL host port: a second lock of a mutex by its owner, with no time-out: this is a deadlock` and aborts.
- **A port destroyed while another thread waits in it.** The waiting thread then uses freed memory: a fault or a corrupted slot on the target, and a heap-use-after-free report under the sanitizers.
- **A thread stack that is too small.** The thread overflows its stack, and writes into the memory next to it. With `configCHECK_FOR_STACK_OVERFLOW` FreeRTOS calls its hook. Without it the fault comes later, somewhere else. The host port does not use `StackDepth`, so a host test does not show it.
- **A clock function that is not safe for threads.** The thread reads the clock without the lock while a caller reads it with the lock. A clock whose 32-bit read is not atomic, or whose state is changed by an interrupt, gives a torn value, and a time-out that is far too long or too short. A connection then stalls or gives up early.
- **A work function or a handler that waits.** It holds the stack while it waits, so each caller's `Call()` waits too, up to its time-out. A `Sleep()` in the work function stops the stack for its length.
- **`SetWork()` or `Start()` called after another thread has used the runner.** A race: the thread may run the old work function, or none. `Start()` the second time returns `busy`.
- **A handler that calls the link or the stack.** A service handler that runs in an interrupt must only signal. A handler that calls the link or the runner from an interrupt can block or abort.

### Example: a web server and a client on a USB NCM link

The example is a whole program for a device with one USB CDC-NCM function. The device gives the host an address with a DHCP server, serves `GET /hello` on port 80, and asks the host for `/hello` once a second. Its threads are the runner's, the HTTP server's and the client's. The device's own addresses are `192.168.7.1`, and the host has `192.168.7.2`.

The `Application` object is made at start-up and lives as long as the program: `ApplicationInit()` is called from `main` after the board is set up, and the scheduler starts after it. Priorities: the runner's thread is `aboveNormal`, the server's thread `normal`, and the client's `belowNormal`, so every caller is below the runner.

The work function runs each pass after the stack has taken the frames. The USB device's `Process()` moves the frames between the link and the host, and the DHCP server's `Poll()` answers the hosts that ask for an address. Both run with the stack held, so neither calls the runner.

The example compiles with the host port of the OS layer, as the wiki check does. The `VHALConfig.h` lines above are for the FreeRTOS build.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/UsbDeviceAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/DhcpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Usb/Class/Cdc/NcmFunction.h>
#include <Protocols/Usb/Class/Cdc/UsbCdcNcmBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDeviceBuilder.h>
#include <Protocols/Usb/Descriptor/UsbHexStringDescriptor.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();

// The USB device adapter of the board, from the BSP.
UsbDeviceAdapter& BoardUsbAdapter();


// UDP for the DHCP server, and TCP with a listener for the HTTP server. The client's connection and the pool come from the same TCP table.
inline constexpr auto BuildInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Udp(1U).DhcpServer().Tcp(4U).TcpListeners(1U);
}


using Stack = TcpIp::Interface<&BuildInterface>;
using Runner = RtosRunner<Stack, 512U>;
using Listener = SocketListenerPort<Runner, 2U>;
using ClientPort = SocketPort<Runner>;
using DhcpServerType = TcpIp::DhcpServer<Stack, 4U>;


// The USB device: one CDC-NCM function, with the endpoint addresses that the configuration builder assigns. A product uses its own IDs.
using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0005)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("Ethernet")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcNcmBuilder().Name("Ethernet")));
}>;


using NetworkFunction = NcmFunction<2048, 2048, 4, 4>;


void Hello(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/hello", &Hello);
}>;


using Server = HttpServer<Routes, 2, 256, 128>;


// The server's thread: it takes what has come, then sleeps until the stack has something new. It loops for ever.
class ServerThread : public OS::ThreadStatic<512U> {
public:
	ServerThread(Server& given, Runner& runner) : server(given), stackRunner(runner) {
	}


	void Execute() override {
		uint32 seen = 0U;
		for (;;) {
			server.Process();
			seen = stackRunner.WaitForActivity(seen, 100U);
		}
	}


private:
	Server& server;
	Runner& stackRunner;
};


// The memory of the client: 8 KB of static memory, held by a heap.
inline uint8 clientMemory[8192U]{};


// The client's thread: one GET of the host's /hello every second, with the body read whole. It loops for ever.
class ClientThread : public OS::ThreadStatic<1024U> {
public:
	explicit ClientThread(ClientPort& given) : port(given), heap(clientMemory), memory(heap), client(port, memory) {
	}


	void Execute() override {
		for (;;) {
			HttpClient::Request request;
			request.url = "http://192.168.7.2/hello";
			if (client.Send(request) == ResultStatus::ok) {
				static_cast<void>(client.ReadBody([](std::span<const uint8> piece) -> ResultStatus {
					static_cast<void>(piece);
					return ResultStatus::ok;
				}));
			}

			OS::Rtos::Sleep(std::chrono::milliseconds(1000));
		}
	}


private:
	ClientPort& port;
	Memory::Heap<> heap;
	Memory::AllocatorOf<Memory::Heap<>> memory;
	HttpClient client;
};


// The application: the USB device with its NCM function, the stack over the function, a DHCP server that gives the host its address, an
// HTTP server on port 80 and an HTTP client. The runner has a thread of its own, and so do the server and the client. The object lives as
// long as the program.
class Application {
public:
	explicit Application(UsbDeviceAdapter& adapter) : ncm(Usb::Function(0)), functions{ &ncm }, usb(adapter, Usb::Set, functions), stack(ncm), runner(stack), dhcp(stack), listener(runner), server(listener), port(runner), serverThread(server, runner), clientThread(port) {
	}


	// Sets the identity, the address, the DHCP server, the listener and the client port. Then it starts the runner, which installs the service
	// handler on the link, and the USB device, which the link refuses to take a handler after. Then it starts the two threads.
	ResultStatus Start() {
		ResultStatus identified = SetIdentity();
		if (identified != ResultStatus::ok) {
			return identified;
		}

		// The link is down until the device starts, so the announcement of the address reports notReady. The address is kept.
		ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 7, 1), Ipv4Address(255, 255, 255, 0), Ipv4Address());
		if (addressed != ResultStatus::ok && addressed != ResultStatus::notReady) {
			return addressed;
		}

		TcpIp::DhcpServerSettings leases;
		leases.firstAddress = Ipv4Address(192, 168, 7, 100);
		leases.router = Ipv4Address(192, 168, 7, 1);
		ResultStatus leasing = dhcp.Start(leases);
		if (leasing != ResultStatus::ok) {
			return leasing;
		}

		SocketListenerAdapter::Parameters parameters;
		parameters.port = 80U;
		parameters.backlog = 2U;
		ResultStatus bound = listener.SetParameters(parameters);
		if (bound != ResultStatus::ok) {
			return bound;
		}

		ResultStatus prepared = port.SetParameters(SocketAdapter::Parameters());
		if (prepared != ResultStatus::ok) {
			return prepared;
		}

		server.SetTimeouts(5000U, 5000U);
		runner.SetWork([this]() -> void {
			Work();
		});

		RtosRunnerSettings settings;
		settings.priority = OS::ThreadPriority::aboveNormal;
		settings.name = "tcpip";
		ResultStatus running = runner.Start(settings);
		if (running != ResultStatus::ok) {
			return running;
		}

		ResultStatus connected = usb.Start(UsbDeviceAdapter::Parameters());
		if (connected != ResultStatus::ok) {
			return connected;
		}

		OS::Rtos::CreateThread(serverThread, OS::ThreadPriority::normal, "http-server");
		OS::Rtos::CreateThread(clientThread, OS::ThreadPriority::belowNormal, "http-client");
		return ResultStatus::ok;
	}


private:
	// Runs in each pass of the runner's thread, with the stack held, after the stack has taken the frames that waited. The device moves the
	// frames between the link and the host, and the DHCP server answers the hosts that ask for an address.
	void Work() {
		usb.Process();
		dhcp.Poll();
	}


	// Sets the host's MAC string and the device's own MAC address. Both must be set before the device starts.
	ResultStatus SetIdentity() {
		constexpr std::array<uint8, 6> hostMac = { 0x02, 0x00, 0x00, 0xAB, 0xCD, 0xEF };
		ResultStatus described = MakeUsbHexStringDescriptor(hostMac, macDescriptor);
		if (described != ResultStatus::ok) {
			return described;
		}

		ResultStatus named = usb.SetRuntimeString(ncm.MacStringIndex(), macDescriptor);
		if (named != ResultStatus::ok) {
			return named;
		}

		const MacAddress deviceMac = { { 0x02, 0x00, 0x00, 0xAB, 0xCD, 0xF0 } };
		return ncm.SetMacAddress(deviceMac);
	}


	NetworkFunction ncm;
	std::array<UsbFunction*, 1> functions;
	UsbDevice usb;
	Stack stack;
	Runner runner;
	DhcpServerType dhcp;
	Listener listener;
	Server server;
	ClientPort port;
	ServerThread serverThread;
	ClientThread clientThread;
	// The run-time string is kept by the device until it stops, so it lives in the object.
	std::array<uint8, 2 + 2 * 6 * 2> macDescriptor{};
};


// Called from main after the board is set up, before the scheduler starts. Its object lives as long as the program.
ResultStatus ApplicationInit() {
	static Application application(BoardUsbAdapter());
	return application.Start();
}
```

## SocketPort

`SocketPort<RunnerType, ResolverType = NoResolver>` is a client connection. It holds one connection at a time, as the host port does. It is built with the runner, and with a runner and a `DnsClient` over the same interface when it must resolve names. Without a resolver a name gives `notSupported`, and a dotted IPv4 address needs none.

- `SetParameters()` sets the connect timeout (`SocketAdapter::Parameters::connectTimeoutMs`, 10000 ms by default). The I/O timeout is `SocketAdapter::DefaultIoTimeoutMs`, 10000 ms, until `SetIoTimeout()` changes it.
- `Open(host, port)` returns `noInit` after `Deinitialization()`, and `invalidParameter` for a connection that a listener accepted (see below), an empty host, a port of 0, and a connect timeout of 0 or above 2147483647. It closes the old connection first. It returns `notSupported` for `Udp` and `Tls`, and for a name without a resolver.
- A resolver that is busy with another resolution gives `busy`, and a failed resolution gives `notFound`. With a runner that has a thread of its own (`HasOwnThread` is true) the port waits for the resolver until its own deadline, and then it starts its own name, or gives `timeout` when the resolver is still busy. One deadline, the connect timeout, covers the resolution and the connect: the connect gets what is left. The resolution is cancelled when the deadline passes, so the next name starts at once. The port cancels only a resolution that it started, also when its deadline passes while it waits for the stack.
- `Open()` gives `timeout` when the deadline passes, `busy` when the stack has no free connection or no memory for one, and `noConnection` for any other refusal of the stack, and for a connection that is refused, reset or has no route. After every failure the connection is aborted and its slot is free.
- `ReadByteArray()` returns `noInit` without an open connection, `invalidParameter` for a size of 0, and `timeout` within the I/O timeout. It returns `connectionClosed` after the peer's FIN once the bytes are taken, and `readError` for a failed connection. The bytes that came before a failure are delivered first.
- `WriteByteArray()` puts every byte into the send ring or fails. It waits for room for one deadline: the I/O timeout, or the connect timeout when the I/O timeout is 0. The deadline does not start again when the ring took bytes. It returns `timeout` when the deadline passes, and `writeError` for a failed or closed connection.
- `Close()` lets the connection go. What is in the send ring still goes out while the loop polls the stack. A loop that stops polling after `Close()` does not send the rest. `Deinitialization()` and the destructor close too.
- `GetPeer()`, `Resolve()` and `IsOpen()` are as the host port gives them.

A connection that `SocketListenerPort` accepted is already open, and `Open()` refuses it.

### Threads of a port

One thread at a time makes the calls of a port. Two exceptions: `Close()` may come from another thread at any time, and a `ReadByteArray()` may run while another thread calls `WriteByteArray()` on the same port. A waiting read that another thread closes ends with `connectionClosed`, and a waiting write with `writeError`. With `RtosRunner`, `Close()` also wakes the runner's thread, so these waits end at once and not at the runner's next pass. The same contract holds for `DatagramPort`, where a waiting receive that another thread closes ends with `noConnection`, and for `SocketListenerPort`, where a waiting `Accept()` ends with `noConnection`. These cross-thread calls need a runner whose `Call()` and `Wait()` hold a lock, as `RtosRunner` does. `CooperativeRunner` has no lock and no thread, so its ports stay in one task. Each call of a read or a write names the connection that it took at its start, and the stack refuses that handle once the connection is closed, so a call never uses the connection of the slot's next owner. `Open()`, `SetParameters()`, `SetIoTimeout()`, `Resolve()` and `Deinitialization()` are the owner's calls, and they do not run while another thread calls the port. A `Close()` from another thread during an `Open()` ends that `Open()` with `noConnection`, whether it waits for the name's resolution or for the connect, and no connection is left open after the `Close()` has returned. `Resolve()` called alone has no open to end, so a `Close()` does not end it.

### Example: an HTTP Client

The example is a client of a device on the network. Its stack has an address and a DNS server. `Start()` sets them and gives the port its connect timeout. `GetHello()` sends one GET to `service.lan`: the port resolves the name through the `DnsClient`, the `HttpClient` writes the request and reads the status and the body, and the body's first bytes are copied into the caller's array.

```cpp
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


// Two UDP sockets for the DNS client, and one TCP connection for the HTTP client.
inline constexpr auto BuildClientInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Udp(2U).Tcp(1U);
}


using ClientInterface = TcpIp::Interface<&BuildClientInterface>;
using ClientRunner = CooperativeRunner<ClientInterface>;
using ClientResolver = TcpIp::DnsClient<ClientInterface>;
using ClientPort = SocketPort<ClientRunner, ClientResolver>;


// The memory of the HTTP client: 8 KB of static memory, held by a heap.
inline uint8 httpMemory[8192U]{};


class ApiClient {
public:
	explicit ApiClient(EthernetLink& link) : stack(link), runner(stack), resolver(stack, &ApplicationRandom), port(runner, resolver), heap(httpMemory), memory(heap), client(port, memory) {
	}


	// Sets the address of the interface, the DNS server, and the connect timeout of the port.
	ResultStatus Start() {
		ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 1, 20), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
		if (addressed != ResultStatus::ok) {
			return addressed;
		}

		resolver.SetServers(Ipv4Address(192, 168, 1, 1), std::nullopt);
		SocketAdapter::Parameters parameters;
		parameters.connectTimeoutMs = 5000U;
		return port.SetParameters(parameters);
	}


	// Gets http://service.lan/hello. The first bytes of the body are copied into body, and length is how many there are. Returns the status code.
	Result<uint16> GetHello(std::array<uint8, 64U>& body, std::size_t& length) {
		HttpClient::Request request;
		request.url = "http://service.lan/hello";
		ResultStatus sent = client.Send(request);
		if (sent != ResultStatus::ok) {
			return sent;
		}

		length = 0U;
		ResultStatus read = client.ReadBody([&body, &length](std::span<const uint8> piece) -> ResultStatus {
			for (uint8 byte : piece) {
				if (length < body.size()) {
					body[length] = byte;
					length++;
				}
			}

			return ResultStatus::ok;
		});
		if (read != ResultStatus::ok) {
			return read;
		}

		return client.GetStatusCode();
	}


private:
	ClientInterface stack;
	ClientRunner runner;
	ClientResolver resolver;
	ClientPort port;
	Memory::Heap<> heap;
	Memory::AllocatorOf<Memory::Heap<>> memory;
	HttpClient client;
};
```

The client's loop calls `stack.Poll()` once in each pass, and `GetHello()` is called from the same task. The waits inside `Send()` and `ReadBody()` poll the stack themselves.

## SocketListenerPort

`SocketListenerPort<RunnerType, PoolSize>` is a listener. It binds a port with `ListenTcp()` and hands out the connections that the stack establishes. Each one is a `SocketPort` from the pool that the port owns, so accepting needs no heap. The pool has `PoolSize` connections, and the stack's backlog holds the rest until one is free.

- `SetParameters()` closes the listener and every pooled connection first, then listens on `port` with `backlog`. A backlog of 0 counts as 1, since the stack refuses a backlog of 0. The connections have `noDelay` on, as `SocketPort` sets it, so a response written in several pieces is not held back by the Nagle algorithm.
- A failed binding gives the stack's `addressAlreadyInUse`, when a listener holds the port, or `busy`, when every listener of the interface is open. Any other failure is `noConnection`.
- `Accept()` returns `noInit` after `Deinitialization()`, and `noConnection` when the listener is closed. With every pooled port open it returns `busy` without taking anything from the stack, so the connection waits there. It returns `timeout` when no connection is established within the accept timeout, and an accept timeout of 0 polls the stack once before it answers. The accept timeout is 10000 ms by default, and `SetAcceptTimeout()` changes it.
- `GetLocalPort()` gives the port the listener is bound to. It is the one that the interface chose for a port of 0.
- `Close()` stops listening. The connections that nobody accepted are reset, and the port is freed. The accepted connections stay open.
- `Deinitialization()` and the destructor close everything.

A pooled port is free when its connection is closed. A connection that the application closes frees its pool slot.

`Accept()` is called by one thread, the accepting thread, which also makes the other calls of the listener: `GetLocalPort()`, `SetParameters()` and `Deinitialization()`. `Close()` may come from any thread at any time. It stops the listening, and a waiting `Accept()` ends with `noConnection` at once, since `Close()` wakes the runner. A connection that `Accept()` has already taken from the stack when the `Close()` comes is still handed out. The owner of an accepted connection may use it on its own thread, and it may call `Close()` from any thread. The slot is adopted by the next connection in one call of the runner, so the owner makes no call on a connection after its `Close()` returns.

### Example: an HTTP Server

The example is a web server with one route, `GET /hello`, on port 80. It runs on an `EthernetLink`, which is the link of the board. The interface has four connections, two in the pool and two for the backlog. `Start()` sets the address and binds the listener. `Step()` is the loop: the interface takes the frames that waited, then the HTTP server accepts a connection into a free pool slot and steps every open one.

```cpp
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


inline constexpr auto BuildServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Tcp(4U).TcpListeners(1U);
}


using ServerInterface = TcpIp::Interface<&BuildServerInterface>;
using ServerRunner = CooperativeRunner<ServerInterface>;
using ServerListener = SocketListenerPort<ServerRunner, 2U>;


// The route: GET /hello answers with the text "hello".
void Hello(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/hello", &Hello);
}>;


using Server = HttpServer<Routes, 2, 256, 128>;


// The web server: the stack on the link, a listener on port 80 with a pool of two connections, and the HTTP server over the listener.
class WebServer {
public:
	explicit WebServer(EthernetLink& link) : stack(link), runner(stack), listener(runner), server(listener) {
	}


	// Sets the address of the interface, and binds the listener on port 80.
	ResultStatus Start() {
		ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
		if (addressed != ResultStatus::ok) {
			return addressed;
		}

		server.SetTimeouts(5000U, 5000U);
		SocketListenerAdapter::Parameters parameters;
		parameters.port = 80U;
		parameters.backlog = 2U;
		return listener.SetParameters(parameters);
	}


	// One pass of the loop: the interface takes the frames that waited, then the HTTP server takes a connection and steps its connections.
	void Step() {
		stack.Poll();
		server.Process();
	}


private:
	ServerInterface stack;
	ServerRunner runner;
	ServerListener listener;
	Server server;
};
```

`HttpServer` takes the listener as a `SocketListenerAdapter&` and sets its accept timeout to 0, so `Process()` never waits. The HTTP server does not poll the stack itself. The `Poll()` of the interface comes first in each pass, so the frames that arrived are taken before the server looks for a connection.

## DatagramPort

`DatagramPort<RunnerType>` is the `DatagramAdapter` of one socket of an interface, built on a runner as `SocketPort` is: `DatagramPort<CooperativeRunner<InterfaceType>> port(runner)`. Its `SetParameters()` opens the socket on `localPort`, with `broadcast` as the socket's `allowBroadcast`, and `Close()` closes it. With `CooperativeRunner` the adapter is cooperative: it does not sleep, and it does not run in a second thread. `ReceiveFrom` polls the interface and then reads the socket, and it returns `timeout` when the I/O timeout is 0 and nothing is queued, or when the I/O timeout has passed on the interface's clock. `Poll()` of the interface must not run at the same time as the port's calls, so the application runs both from one task.

With `RtosRunner` the receive waits for the runner's event, and the thread signals it when a frame arrives or a deadline is due. `SendTo` and `ReceiveFrom` may then run in two threads at once, one sending while the other receives. `Close()` may come from any thread: it ends a waiting receive with `noConnection`, and a send after it gives `noConnection` too. Calls that set the port up, `SetParameters()`, `SetIoTimeout()`, `GetLocalPort()`, `JoinMulticast()` and `LeaveMulticast()`, run on one thread.

Before `SetParameters()` the port returns `noInit`, and after `Close()` it returns `noConnection`. The adapter's `GetLocalPort()` and `JoinMulticast()` follow the same rule. `JoinMulticast()` on an interface without `MulticastGroups()` returns `notSupported`.

```cpp
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/DatagramPort.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


uint32 NowMs();


inline constexpr auto BuildPortExample() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(1);
}


using PortExampleInterface = TcpIp::Interface<&BuildPortExample>;


// The same exchange as UdpExchange, through the DatagramAdapter contract. The port is cooperative: the receive polls the interface itself, and
// nothing sleeps.
inline ResultStatus PortExchange(PortExampleInterface& stack) {
	CooperativeRunner<PortExampleInterface> runner(stack);
	DatagramPort<CooperativeRunner<PortExampleInterface>> port(runner);

	DatagramAdapter::Parameters parameters;
	parameters.localPort = 5000U;
	ResultStatus opened = port.SetParameters(parameters);
	if (opened != ResultStatus::ok) {
		return opened;
	}

	const std::array<uint8, 2> data = { 0x68, 0x69 };
	ResultStatus sent = port.SendTo(Endpoint{ Ipv4Address(10, 0, 0, 2), 53U }, data);
	if (sent != ResultStatus::ok) {
		return sent;
	}

	std::array<uint8, 64> buffer{};
	Result<DatagramAdapter::Datagram> received = port.ReceiveFrom(buffer);
	if (received.IsErr()) {
		return received.Error();
	}

	return port.Close();
}
```

## Servers over the Ports

- **HTTP.** `HttpServer` takes a `SocketListenerAdapter`, and `HttpClient` takes a `SocketAdapter`, so both run over `SocketListenerPort` and `SocketPort`. The examples above are the two ends of one exchange. See [HttpServer](../Http/HttpServer.md) and [HttpClient and ServerSentEvents](../Http/Readme.md). The host tests `TestHttpOverStack` and `TestHttpOverStackLoss` run the same exchanges over two stacks, one of them with 1 % of the frames lost. `TestRtosRunnerHttp` runs an `HttpServer` in one thread and three clients in three threads.
- **WebSocket.** `WebSocketServer` runs over an accepted `SocketAdapter`, which is a `SocketPort` from the listener's pool, and `WebSocketClient` over a `SocketPort`. See [WebSocketServer](../WebSocket/WebSocketServer.md). `TestWebSocketOverStack` runs the upgrade, the messages and the close over two stacks.
- **MQTT.** `Mqtt::SocketListener` takes a `SocketListenerAdapter`, so a broker runs over `SocketListenerPort`, and `Mqtt::SocketTransport` takes a `SocketAdapter`, so a client runs over `SocketPort`. See [Broker](../Mqtt/Broker.md) and [Transports](../Mqtt/Transports.md). `TestMqttOverStack` runs a broker and two clients over two stacks.

The stack has not run on a board with these ports yet. The host tests above run on a simulated wire, and the TAP tests run against the Linux kernel's TCP and `curl` when `VHAL_TAP` names a device. The threaded tests of `RtosRunner` run on the PC with real threads, under the thread sanitizer.
