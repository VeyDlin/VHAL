#pragma once
// The SocketAdapter port over the TCP connections of a TcpIp::Interface built with Tcp(). It holds one connection at a time, as the host port does,
// and it reaches the stack only through its runner (StackRunner.h): every call of the stack is a Call, and every wait is a Wait. The port keeps no
// reference into the stack, so a runner with a lock can take the place of CooperativeRunner without a change here.
//
// Statuses. Open follows SocketAdapterHost: noInit when deinitialized; invalidParameter for a connection that a listener accepted, an empty
// host, a port of 0, a connect timeout of 0 or above TcpIp::MaximumTcpIntervalMs; the old connection is closed first; notSupported for Udp and Tls.
// A dotted IPv4 address needs no resolver. A name needs a resolver given to the port, and without one it is notSupported. A resolver that is
// busy with another resolution returns busy. A failed resolution is notFound, the status SocketAdapterHost gives. One deadline,
// connectTimeoutMs, covers the resolution and the connect: the connect gets what is left. timeout when it passes, noConnection when the
// connection is refused, reset or has no route, busy when the stack has no free connection or no memory for one (outOfMemory of the stack, which
// the port reports as busy: the caller may try again when a connection has gone). After every failure the connection is aborted and
// its slot is free. noDelay is on, as the other ports set it.
//
// Who polls. The calls that wait (Open, Resolve, a Read with an I/O timeout, a Write that finds no room) poll the stack through the runner while
// they wait. A Read with an I/O timeout of 0 polls once when nothing is in the ring, and a Write that finds no room polls once even when its
// deadline has passed. A loop that makes only these calls, and none that waits, for a while must call the interface's Poll() itself: the
// acknowledgments, the retransmissions and the rest of a closed connection progress only in Poll().
//
// A resolution that passes the deadline is cancelled through the resolver's Cancel(), so the next name starts at once. The port cancels only a
// resolution that it started. A resolver that another port's resolution is running gives busy at once, and this port neither waits for that
// resolution nor cancels it. The resolver is a duck type with Start, Poll, GetState, GetResult and Cancel, as DnsClient has them.
//
// Read: noInit without an open connection; invalidParameter for size 0; timeout within the I/O timeout; connectionClosed after the peer's FIN once
// the bytes are taken; readError for a failed connection. The bytes that came before a failure are delivered first.
// Write: every byte goes into the send ring or the call fails. It waits for room for one deadline, the I/O timeout or the connect timeout when that
// is 0, and the deadline does not start again when the ring took bytes. timeout when it passes; writeError for a failed or closed connection.
// Close lets the connection go. What is in the send ring still goes out while the caller's loop polls the stack; a loop that stops polling after
// Close does not send the rest. Deinitialization and the destructor close too. The destructor needs the stack and the runner to be alive, so a
// port is declared after them.
//
// An accepted connection (Adopt, for SocketListenerPort) is already open, and Open refuses it.
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>


template <typename RunnerType, std::size_t PoolSize>
class SocketListenerPort;


// The resolver of a port that is given none. A name then returns notSupported, and no resolution is ever started.
struct NoResolver {
};


template <typename RunnerType, typename ResolverType = NoResolver>
class SocketPort : public SocketAdapter {
	static_assert(StackRunner<RunnerType>, "TcpIp: SocketPort needs a runner with Call and Wait, such as CooperativeRunner");
	static_assert(RunnerType::StackType::tcpEnabled, "TcpIp: SocketPort needs an interface built with Tcp()");


public:
	using StackType = typename RunnerType::StackType;


private:
	static constexpr bool resolverBuilt = !std::is_same_v<ResolverType, NoResolver>;

	RunnerType& runner;
	ResolverType* resolver = nullptr;
	TcpIp::TcpSocket handle{};
	// Set for a connection that a listener accepted. It is already open, so Open() refuses it.
	bool accepted = false;


	template <typename ListenerRunnerType, std::size_t ListenerPoolSize>
	friend class SocketListenerPort;


public:
	explicit SocketPort(RunnerType& given) : runner(given) {
	}


	SocketPort(RunnerType& given, ResolverType& resolverGiven) requires (resolverBuilt) : runner(given), resolver(&resolverGiven) {
	}


	SocketPort(const SocketPort&) = delete;
	SocketPort& operator=(const SocketPort&) = delete;

	// A connection that was never set up through SetParameters() can still be open, so it is closed here too.
	~SocketPort() {
		if (peripheryState == PeripheryState::initialized) {
			static_cast<void>(Deinitialization());
		} else {
			static_cast<void>(Close());
		}
	}


	// Closes the connection, then marks the port deinitialized (IAdapter's contract).
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		static_cast<void>(Close());
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus Open(const char *host, uint16 port) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Checked before Close(), which would otherwise close the accepted connection this port holds.
		if (accepted) {
			return ResultStatus::invalidParameter;
		}

		static_cast<void>(Close());
		if (parameters.protocol != SocketAdapter::Protocol::Tcp) {
			return ResultStatus::notSupported;
		}

		if (host == nullptr || host[0] == '\0' || port == 0U || parameters.connectTimeoutMs == 0U || parameters.connectTimeoutMs > TcpIp::MaximumTcpIntervalMs) {
			return ResultStatus::invalidParameter;
		}

		uint32 start = NowMs();
		Result<Ipv4Address> address = ResolveName(std::string_view(host), start, parameters.connectTimeoutMs);
		if (address.IsErr()) {
			return address.Error();
		}

		return Connect(address.Value(), port, start);
	}


	ResultStatus Close() override {
		TcpIp::TcpSocket socket = handle;
		handle = TcpIp::TcpSocket{};
		if (socket.IsValid()) {
			static_cast<void>(runner.Call([socket](StackType& stack) -> ResultStatus {
				return stack.CloseTcp(socket);
			}));
		}

		return ResultStatus::ok;
	}


	bool IsOpen() const override {
		return handle.IsValid();
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (host == nullptr || host[0] == '\0' || parameters.connectTimeoutMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		return ResolveName(std::string_view(host), NowMs(), parameters.connectTimeoutMs);
	}


	// The peer of the open connection, or noConnection with none open.
	Result<Endpoint> GetPeer() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		TcpIp::TcpSocket socket = handle;
		Result<TcpIp::TcpStatus> status = runner.Call([socket](StackType& stack) -> Result<TcpIp::TcpStatus> {
			return stack.StatusOf(socket);
		});
		if (status.IsErr()) {
			return ResultStatus::noConnection;
		}

		return status.Value().peer;
	}


	ResultStatus WriteByteArray(const uint8 *buffer, uint32 size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noInit;
		}

		uint32 limit = (ioTimeout > 0U) ? ioTimeout : parameters.connectTimeoutMs;
		uint32 start = NowMs();
		uint32 sent = 0U;
		while (sent < size) {
			TcpIp::TcpSocket socket = handle;
			Result<uint32> accepted = runner.Call([socket, buffer, sent, size](StackType& stack) -> Result<uint32> {
				return stack.SendTcp(socket, std::span<const uint8>(buffer + sent, size - sent));
			});
			if (accepted.IsOk() && accepted.Value() > 0U) {
				sent = sent + accepted.Value();
				continue;
			}

			if (accepted.IsErr() && accepted.Error() != ResultStatus::busy) {
				return ResultStatus::writeError;
			}

			// A call with no room polls once before it can say timeout, also when the deadline has passed (a zero budget is one poll).
			bool room = runner.Wait(RemainingMs(start, limit), [socket](StackType& stack) -> bool {
				Result<TcpIp::TcpStatus> status = stack.StatusOf(socket);
				return status.IsErr() || status.Value().error != ResultStatus::ok || status.Value().state == TcpIp::TcpState::closed || status.Value().writable > 0U;
			});
			if (!room) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noInit;
		}

		if (size == 0U) {
			return ResultStatus::invalidParameter;
		}

		uint32 start = NowMs();
		for (;;) {
			TcpIp::TcpSocket socket = handle;
			Result<uint32> received = runner.Call([socket, buffer, size](StackType& stack) -> Result<uint32> {
				return stack.ReceiveTcp(socket, std::span<uint8>(buffer, size));
			});
			if (received.IsOk()) {
				return received.Value();
			}

			if (received.Error() == ResultStatus::notExist || received.Error() == ResultStatus::connectionClosed) {
				return ResultStatus::connectionClosed;
			}

			if (received.Error() != ResultStatus::timeout) {
				return ResultStatus::readError;
			}

			// A zero budget is one poll and one question, so a read that has nothing still takes what has come.
			uint32 remaining = (ioTimeout == 0U) ? 0U : RemainingMs(start, ioTimeout);
			bool ready = runner.Wait(remaining, [socket](StackType& stack) -> bool {
				Result<TcpIp::TcpStatus> status = stack.StatusOf(socket);
				return status.IsErr() || status.Value().error != ResultStatus::ok || status.Value().state == TcpIp::TcpState::closed || status.Value().readable > 0U || status.Value().peerClosed;
			});
			if (!ready) {
				return ResultStatus::timeout;
			}
		}
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		static_cast<void>(Close());
		return AfterInitialization();
	}


private:
	// Takes over a connection that a listener accepted. The connection is open and initialized; Open() refuses it.
	void Adopt(TcpIp::TcpSocket socket) {
		static_cast<void>(Close());
		handle = socket;
		accepted = true;
		peripheryState = PeripheryState::initialized;
		parameters = Parameters{};
		ioTimeout = DefaultIoTimeoutMs;
	}


	uint32 NowMs() {
		return runner.Call([](StackType& stack) -> uint32 {
			return stack.Now();
		});
	}


	// The time left of limitMs since start. The difference is taken in 32 bits, so the deadline holds across the wrap of the clock.
	uint32 RemainingMs(uint32 start, uint32 limitMs) {
		uint32 elapsed = NowMs() - start;
		return elapsed >= limitMs ? 0U : limitMs - elapsed;
	}


	// A literal is answered at once. A name goes to the resolver, which is given the time left of limitMs since start. A port without a resolver
	// refuses a name with notSupported.
	Result<Ipv4Address> ResolveName(std::string_view host, uint32 start, uint32 limitMs) {
		Ipv4Address literal;
		if (TcpIp::AddressCodec::ParseIpv4Literal(host, literal)) {
			return literal;
		}

		if constexpr (resolverBuilt) {
			return ResolveWithResolver(host, start, limitMs);
		} else {
			return ResultStatus::notSupported;
		}
	}


	// The resolver runs through its Start, and its Poll and state inside the runner's wait. It holds no reference of its own into the stack past
	// a call of the runner.
	Result<Ipv4Address> ResolveWithResolver(std::string_view host, uint32 start, uint32 limitMs) {
		ResultStatus started = runner.Call([this, host](StackType& stack) -> ResultStatus {
			static_cast<void>(stack);
			return resolver->Start(host);
		});
		if (started == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		if (started != ResultStatus::ok) {
			return ResultStatus::notFound;
		}

		bool finished = runner.Call([this](StackType& stack) -> bool {
			static_cast<void>(stack);
			return resolver->GetState() == TcpIp::DnsState::finished;
		});
		if (!finished) {
			finished = runner.Wait(RemainingMs(start, limitMs), [this](StackType& stack) -> bool {
				static_cast<void>(stack);
				resolver->Poll();
				return resolver->GetState() == TcpIp::DnsState::finished;
			});
		}

		if (!finished) {
			runner.Call([this](StackType& stack) {
				static_cast<void>(stack);
				resolver->Cancel();
			});
			return ResultStatus::timeout;
		}

		Result<Ipv4Address> result = runner.Call([this](StackType& stack) -> Result<Ipv4Address> {
			static_cast<void>(stack);
			return resolver->GetResult();
		});
		if (result.IsErr()) {
			return ResultStatus::notFound;
		}

		return result.Value();
	}


	// Opens the connection to address and port, with the time left of the connect timeout since start, and waits for the handshake.
	ResultStatus Connect(Ipv4Address address, uint16 port, uint32 start) {
		uint32 remaining = RemainingMs(start, parameters.connectTimeoutMs);
		if (remaining == 0U) {
			return ResultStatus::timeout;
		}

		TcpIp::TcpSocketSettings settings;
		settings.noDelay = true;
		settings.connectTimeoutMs = remaining;
		Endpoint peer{ address, port };
		Result<TcpIp::TcpSocket> opened = runner.Call([peer, settings](StackType& stack) -> Result<TcpIp::TcpSocket> {
			return stack.ConnectTcp(peer, settings);
		});
		if (opened.IsErr()) {
			bool noRoom = opened.Error() == ResultStatus::busy || opened.Error() == ResultStatus::outOfMemory;
			return noRoom ? ResultStatus::busy : ResultStatus::noConnection;
		}

		TcpIp::TcpSocket socket = opened.Value();
		handle = socket;
		bool settled = runner.Wait(RemainingMs(start, parameters.connectTimeoutMs), [socket](StackType& stack) -> bool {
			Result<TcpIp::TcpStatus> status = stack.StatusOf(socket);
			// The handshake is over when the state is neither SYN-SENT nor SYN-RECEIVED: a simultaneous open is still in SYN-RECEIVED.
			return status.IsErr() || status.Value().error != ResultStatus::ok || (status.Value().state != TcpIp::TcpState::synSent && status.Value().state != TcpIp::TcpState::synReceived);
		});

		Result<TcpIp::TcpStatus> status = runner.Call([socket](StackType& stack) -> Result<TcpIp::TcpStatus> {
			return stack.StatusOf(socket);
		});
		if (settled && status.IsOk() && status.Value().error == ResultStatus::ok) {
			return ResultStatus::ok;
		}

		ResultStatus failure = ResultStatus::timeout;
		if (settled) {
			failure = (status.IsOk() && status.Value().error == ResultStatus::connectionTimedOut) ? ResultStatus::timeout : ResultStatus::noConnection;
		}

		AbortHandle();
		return failure;
	}


	// Aborts the connection of the handle, and frees its slot.
	void AbortHandle() {
		TcpIp::TcpSocket socket = handle;
		handle = TcpIp::TcpSocket{};
		if (socket.IsValid()) {
			static_cast<void>(runner.Call([socket](StackType& stack) -> ResultStatus {
				return stack.AbortTcp(socket);
			}));
		}
	}
};
