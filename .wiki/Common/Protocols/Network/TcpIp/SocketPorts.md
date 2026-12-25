# TCP/IP: socket ports

The socket ports put the stack behind the socket contracts of the application. `SocketPort` is a [SocketAdapter](../../../../Periphery/Adapter/SocketAdapter.md) for one client connection. `SocketListenerPort` is a [SocketListenerAdapter](../../../../Periphery/Adapter/SocketListenerAdapter.md) with a pool of `SocketPort`s for the connections it accepts. `DatagramPort` is a [DatagramAdapter](../../../../Periphery/Adapter/DatagramAdapter.md) for one UDP socket. The HTTP, WebSocket and MQTT code uses those contracts, so it runs over the stack without a change.

The ports are in `SocketPort.h`, `SocketListenerPort.h` and `DatagramPort.h`, with the runner of `CooperativeRunner.h`. A port reaches its stack only through its runner, and the calls of the stack go through the runner's `Call()` and `Wait()`.

## Runner

`CooperativeRunner<InterfaceType>` is the runner of one task with no RTOS. It has no thread and no lock. `Call(function)` runs `function(stack)` at once and returns its result. `Wait(timeoutMs, condition)` polls the stack, asks `condition(stack)`, and repeats until the answer is true or `timeoutMs` has passed on the interface's clock. A timeout of 0 is one poll and one question, and `Wait` returns the last answer of the condition. The timeout is compared as a difference of two clock readings, so it holds across the wrap of the clock.

A runner is any type with `StackType`, `HasOwnThread`, `Call` and `Wait` (`StackRunner.h`). A port keeps no reference into the stack, so the runner with a thread of its own, below, takes the place of this one without a change of the port.

**Who polls.** The calls of a port that wait poll the stack through the runner while they wait: `Open()`, `Resolve()`, a read with an I/O timeout, and a write that finds no room. A read with an I/O timeout of 0 polls once when nothing is in the ring. A loop that makes only the calls that do not wait, for a while, must call the interface's `Poll()` itself: the acknowledgments, the retransmissions and the rest of a closed connection move only in `Poll()`.

The interface and its ports run in one task. The application calls `Poll()` in its loop, and the ports are called from the same task.

## Runner with a thread

`RtosRunner<InterfaceType, StackDepth, WaiterCount = 8>` (`RtosRunner.h`) runs the stack in a thread of its own. Several threads may each have a port on one runner, and a port waits for its event instead of polling the stack. `StackDepth` is the stack of the thread, in words. `WaiterCount` is the number of threads that may wait at once, from 1 to 24: a thread that finds none free asks again every `pollIntervalMs`.

**VHALConfig.h.** The runner needs the RTOS choice, `VHAL_RTOS_FREERTOS`, `VHAL_RTOS_ZEPHYR` or `VHAL_RTOS_HOST`, and nothing else. The tick rate is the RTOS's own. A wait is rounded up to whole ticks and one tick more, so a 2 ms wait is two ticks of 10 ms at 100 ticks per second. The tick rate is set in `FreeRTOSConfig.h` (`configTICK_RATE_HZ`).

```cpp
// VHALConfig.h of the application.
#define VHAL_RTOS_FREERTOS
```

**Settings.** `Start()` takes an `RtosRunnerSettings`: `pollIntervalMs` (2) is the longest wait of a pass for the turn of a caller that waits for the lock, the sleep of a link without a service handler, and the sleep of a waiter that finds no free bit. A pass that finds a frame waiting goes on at once, unless a caller waits for the lock. `maximumSleepMs` (100) is the longest sleep of the thread, for the timers that have no deadline of their own. `priority` (`aboveNormal`) must be above that of every thread that calls the runner: when a caller gives up the lock, the thread is ready at once and must run before the caller takes it back. `name` is that of the thread. `Start()` returns `busy` when the runner runs already, and `invalidParameter` for a zero interval.

**Example.** A web server runs in one thread and a client in another. The server's thread takes the connections with `Process()` and sleeps in `WaitForActivity()`, and the client's thread makes a request over its own port. Both use the runner, and the runner's thread runs the stack.

```cpp
#include <Utilities/DataTypes.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


// The application's clock and random function. The random function must not repeat its sequence after a reset.
uint32 ApplicationNowMs();
uint32 ApplicationRandom();


inline constexpr auto BuildInterface() {
	return TcpIp::InterfaceBuilder().Clock<&ApplicationNowMs>().Random<&ApplicationRandom>().Tcp(8U).TcpListeners(1U);
}


using Stack = TcpIp::Interface<&BuildInterface>;
using Runner = RtosRunner<Stack, 512U>;
using Listener = SocketListenerPort<Runner, 2U>;
using ClientPort = SocketPort<Runner>;


void Hello(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder().Get("/hello", &Hello);
}>;


using Server = HttpServer<Routes, 2, 256, 128>;


// The server's thread: it takes what has come, then sleeps until the stack has something new.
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


// The memory of the client's thread: 64 KB of static memory, held by a heap.
inline uint8 clientMemory[65536U]{};


// The client's thread: one GET every second over its own connection, with the body read whole. A task of FreeRTOS never returns, so the loop
// goes on for the life of the program.
class ClientThread : public OS::ThreadStatic<1024U> {
public:
	explicit ClientThread(ClientPort& given) : port(given), heap(clientMemory), memory(heap), client(port, memory) {
	}


	void Execute() override {
		for (;;) {
			HttpClient::Request request;
			request.url = "http://192.168.1.10/hello";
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


// The application: the stack on the link, the runner, a listener on port 80 with the HTTP server over it, and the two threads. The object
// lives as long as the program.
class Application {
public:
	explicit Application(EthernetLink& link) : stack(link), runner(stack), listener(runner), server(listener), port(runner), serverThread(server, runner), clientThread(port) {
	}


	// Sets the address, binds the listener and the client port, then starts the runner's thread and the two application threads.
	ResultStatus Start() {
		ResultStatus addressed = stack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1));
		if (addressed != ResultStatus::ok) {
			return addressed;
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

		ResultStatus running = runner.Start();
		if (running != ResultStatus::ok) {
			return running;
		}

		OS::Rtos::CreateThread(serverThread, OS::ThreadPriority::normal, "http-server");
		OS::Rtos::CreateThread(clientThread, OS::ThreadPriority::normal, "http-client");
		return ResultStatus::ok;
	}


private:
	Stack stack;
	Runner runner;
	Listener listener;
	Server server;
	ClientPort port;
	ServerThread serverThread;
	ClientThread clientThread;
};
```

**Who calls what.** The runner's `Call()`, `Wait()` and `WaitForActivity()` may be called from any thread except the runner's own. They hold the lock of the stack while they run, so they must not be called from:

- the work function given to `SetWork()`, or a handler of the stack (UDP, DHCP, ARP);
- a function given to `Call()` or to the condition of `Wait()`.

Such a call locks the runner a second time. FreeRTOS deadlocks, and the host port stops with a message.

- `SetWork()` and `Start()` are called once, from one thread, before any other thread uses the runner. `SetWork()` runs its function in each pass of the thread, with the stack held.
- The thread polls the stack. `Wait()` does not poll: it asks its condition, and the thread's passes change what it asks.
- The service handler of the link only signals the thread, so a link may call it from an interrupt or from inside `SendFrame()`.
- The runner lives as long as the program. There is no `Stop()`: the OS layer cannot end a thread, so a runner must outlive its threads, and a port must not be destroyed while another thread waits in it.
- The time-outs of `Wait()` and `WaitForActivity()` run on the interface's clock, as they do with `CooperativeRunner`.

## SocketPort

`SocketPort<RunnerType, ResolverType = NoResolver>` is a client connection. It holds one connection at a time, as the host port does. It is built with the runner, and with a runner and a `DnsClient` over the same interface when it must resolve names. Without a resolver a name gives `notSupported`, and a dotted IPv4 address needs none.

- `SetParameters()` sets the connect timeout (`SocketAdapter::Parameters::connectTimeoutMs`, 10000 ms by default). The I/O timeout is `SocketAdapter::DefaultIoTimeoutMs`, 10000 ms, until `SetIoTimeout()` changes it.
- `Open(host, port)` returns `noInit` after `Deinitialization()`, and `invalidParameter` for a connection that a listener accepted (see below), an empty host, a port of 0, and a connect timeout of 0 or above 2147483647. It closes the old connection first. It returns `notSupported` for `Udp` and `Tls`, and for a name without a resolver.
- A resolver that is busy with another resolution gives `busy`, and a failed resolution gives `notFound`. With a runner that has a thread of its own (`HasOwnThread` is true) the port waits for the resolver until its own deadline, and then it starts its own name, or gives `timeout` when the resolver is still busy. One deadline, the connect timeout, covers the resolution and the connect: the connect gets what is left. The resolution is cancelled when the deadline passes, so the next name starts at once. The port cancels only a resolution that it started, also when its deadline passes while it waits for its turn.
- `Open()` gives `timeout` when the deadline passes, `busy` when the stack has no free connection or no memory for one, and `noConnection` for any other refusal of the stack, and for a connection that is refused, reset or has no route. After every failure the connection is aborted and its slot is free.
- `ReadByteArray()` returns `noInit` without an open connection, `invalidParameter` for a size of 0, and `timeout` within the I/O timeout. It returns `connectionClosed` after the peer's FIN once the bytes are taken, and `readError` for a failed connection. The bytes that came before a failure are delivered first.
- `WriteByteArray()` puts every byte into the send ring or fails. It waits for room for one deadline: the I/O timeout, or the connect timeout when the I/O timeout is 0. The deadline does not start again when the ring took bytes. It returns `timeout` when the deadline passes, and `writeError` for a failed or closed connection.
- `Close()` lets the connection go. What is in the send ring still goes out while the loop polls the stack. A loop that stops polling after `Close()` does not send the rest. `Deinitialization()` and the destructor close too.
- `GetPeer()`, `Resolve()` and `IsOpen()` are as the host port gives them.

A connection that `SocketListenerPort` accepted is already open, and `Open()` refuses it.

### Threads of a port

One thread at a time makes the calls of a port. Two exceptions: `Close()` may come from another thread at any time, and a `ReadByteArray()` may run while another thread calls `WriteByteArray()` on the same port. A waiting read that another thread closes ends with `connectionClosed`, and a waiting write with `writeError`. Each call of a read or a write names the connection that it took at its start, and the stack refuses that handle once the connection is closed, so a call never uses the connection of the slot's next owner. `Open()`, `SetParameters()`, `SetIoTimeout()`, `Resolve()` and `Deinitialization()` are the owner's calls, and they do not run while another thread calls the port.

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

`Accept()` is called by one thread, the accepting thread, which also makes the other calls of the listener. The owner of an accepted connection may use it on its own thread, and it may call `Close()` from any thread. The slot is adopted by the next connection in one call of the runner, so the owner makes no call on a connection after its `Close()` returns.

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

- **HTTP.** `HttpServer` takes a `SocketListenerAdapter`, and `HttpClient` takes a `SocketAdapter`, so both run over `SocketListenerPort` and `SocketPort`. The examples above are the two ends of one exchange. See [HttpServer](../Http/HttpServer.md) and [HttpClient and ServerSentEvents](../Http/Readme.md). The host tests `TestHttpOverStack` and `TestHttpOverStackLoss` run the same exchanges over two stacks, one of them with 1 % of the frames lost.
- **WebSocket.** `WebSocketServer` runs over an accepted `SocketAdapter`, which is a `SocketPort` from the listener's pool, and `WebSocketClient` over a `SocketPort`. See [WebSocketServer](../WebSocket/WebSocketServer.md). `TestWebSocketOverStack` runs the upgrade, the messages and the close over two stacks.
- **MQTT.** `Mqtt::SocketListener` takes a `SocketListenerAdapter`, so a broker runs over `SocketListenerPort`, and `Mqtt::SocketTransport` takes a `SocketAdapter`, so a client runs over `SocketPort`. See [Broker](../Mqtt/Broker.md) and [Transports](../Mqtt/Transports.md). `TestMqttOverStack` runs a broker and two clients over two stacks.

The stack has not run on a board with these ports yet. The host tests above run on a simulated wire, and the TAP tests run against the Linux kernel's TCP and `curl` when `VHAL_TAP` names a device.
