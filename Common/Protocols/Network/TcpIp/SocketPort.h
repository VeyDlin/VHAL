#pragma once
// The SocketAdapter port over the TCP connections of a TcpIp::Interface built with Tcp(). It holds one connection at a time, as the host port does,
// and it reaches the stack only through its runner (StackRunner.h): every call of the stack is a Call, and every wait is a Wait. The port keeps no
// reference into the stack, so a runner with a lock can take the place of CooperativeRunner without a change here.
//
// Statuses. Open follows SocketAdapterHost: noInit when deinitialized; invalidParameter for a connection that a listener accepted, an empty
// host, a port of 0, a connect timeout of 0 or above TcpIp::MaximumTcpIntervalMs; the old connection is closed first; notSupported for Udp and Tls.
// A dotted IPv4 address needs no resolver. A name needs a resolver given to the port, and without one it is notSupported. A resolver that is
// busy with another resolution returns busy, unless the runner has a thread of its own (RunnerType::HasOwnThread): then the port waits for the
// resolver until its own deadline, and returns timeout when the resolver is still busy then. A failed resolution is notFound, the status
// SocketAdapterHost gives. One deadline, connectTimeoutMs, covers the resolution and the connect: the connect gets what is left. timeout when it
// passes, noConnection when the connection is refused, reset or has no route, busy when the stack has no free connection or no memory for one
// (outOfMemory of the stack, which the port reports as busy: the caller may try again when a connection has gone). After every failure the
// connection is aborted and its slot is free. noDelay is on, as the other ports set it.
//
// Who polls. The calls that wait (Open, Resolve, a Read with an I/O timeout, a Write that finds no room) poll the stack through the runner while
// they wait. A Read with an I/O timeout of 0 polls once when nothing is in the ring, and a Write that finds no room polls once even when its
// deadline has passed. A loop that makes only these calls, and none that waits, for a while must call the interface's Poll() itself: the
// acknowledgments, the retransmissions and the rest of a closed connection progress only in Poll().
//
// A resolution that passes the deadline is cancelled through the resolver's Cancel(), so the next name starts at once. The port cancels only a
// resolution that it started, also when its deadline passes while it waits for its turn. The resolver is a duck type with Start, Poll, GetState,
// GetResult and Cancel, as DnsClient has them.
//
// Read: noInit without an open connection; invalidParameter for size 0; timeout within the I/O timeout; connectionClosed after the peer's FIN once
// the bytes are taken, and also when Close() ends a call that waits; readError for a failed connection. The bytes that came before a failure are
// delivered first.
// Write: every byte goes into the send ring or the call fails. It waits for room for one deadline, the I/O timeout or the connect timeout when that
// is 0, and the deadline does not start again when the ring took bytes. timeout when it passes; writeError for a failed or closed connection, and
// for one that Close() closes while the call waits.
// Close lets the connection go. What is in the send ring still goes out while the caller's loop polls the stack; a loop that stops polling after
// Close does not send the rest. Deinitialization and the destructor close too. The destructor needs the stack and the runner to be alive, so a
// port is declared after them, and a port is not destroyed while another thread is in one of its calls.
//
// Threads. One thread at a time makes the calls of a port, with two exceptions. Close() may come from another thread at any time: a Read or a
// Write that waits in the port then ends, as Read and Write say above, and Close() wakes the runner's thread (RunnerType::HasOwnThread), so the
// wait ends at once and not at the runner's next pass. A Read and a Write may run in two threads at the same time, one reading while the other
// writes. Open, SetParameters, SetIoTimeout, Resolve, Deinitialization and GetPeer are the owner's calls, and they do not run
// while another thread calls the port. A Close() from another thread during an Open() ends that Open(), with noConnection, whether it waits for
// the resolution or for the connect: no connection is left open after the Close() has returned. Resolve() called alone is the owner's call and has
// no open to end, so a Close() does not end it.
//
// Who touches which member, and when. handle and closeCount are read and written only inside a call of the runner, and the runner's lock orders
// the calls: Close, the start and the steps of Read and Write, the connect, the abort, IsOpen() and the adoption. closeCount counts the Close() calls,
// and an Open() ends when it has changed since the Open() took it. accepted is written by the adoption and read by
// Open(). peripheryState, parameters and ioTimeout belong to the owner of the port. The owner is the thread that opens the port, or the thread that
// Accept() hands a pooled connection to, and it uses them outside a call. A pooled connection changes hands in this order: the owner calls Close(),
// which clears handle inside the lock; the accepting thread finds the slot free and adopts the next connection into it in the call that takes the connection from the stack,
// and writes accepted, peripheryState, parameters and ioTimeout only in that call; the new owner takes the port when Accept() returns it. The old
// owner makes no call on the port after its Close() returns, since the base class checks peripheryState before some calls (Write<T>, ReadExact).
// A Read or a Write takes its connection, its limit and the port's state in the call that starts it, and makes its first attempt in the same call.
// After that it touches the port only inside calls, and every call of the stack names the connection it took. Its later attempts are the conditions
// of its waits, which run with the stack held. An attempt that moved bytes ends its wait, so the bytes are not sent twice. The stack refuses a handle whose connection has closed, since the slot's generation
// has moved on. So a call that Close() or an adoption overtakes ends with connectionClosed or writeError, and it reads or writes nothing of the
// slot's next connection.
// A function given to Call or Wait never calls the runner.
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
#include <optional>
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

	// The time budget of a Read or a Write: when the call started on the stack's clock, its limit in milliseconds, and the time left of the limit. The
	// time left is read in each call of the stack, so the next wait of the call is given what is left, and not the whole limit.
	struct Budget {
		uint32 startMs = 0U;
		uint32 limitMs = 0U;
		uint32 leftMs = 0U;
	};


	RunnerType& runner;
	ResolverType* resolver = nullptr;
	TcpIp::TcpSocket handle{};
	// The number of Close() calls. An Open() takes it, and it ends when the count has changed. Guarded by the runner's lock.
	uint32 closeCount = 0U;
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

		uint32 generation = ReleaseOldConnection();
		if (parameters.protocol != SocketAdapter::Protocol::Tcp) {
			return ResultStatus::notSupported;
		}

		if (host == nullptr || host[0] == '\0' || port == 0U || parameters.connectTimeoutMs == 0U || parameters.connectTimeoutMs > TcpIp::MaximumTcpIntervalMs) {
			return ResultStatus::invalidParameter;
		}

		uint32 start = NowMs();
		Result<Ipv4Address> address = ResolveName(std::string_view(host), start, parameters.connectTimeoutMs, generation);
		if (address.IsErr()) {
			return address.Error();
		}

		return Connect(address.Value(), port, start, generation);
	}


	// Lets the connection go, and frees the port. A Read or a Write that waits for this connection ends, and a call that follows finds no connection.
	ResultStatus Close() override {
		runner.Call([this](StackType& stack) {
			closeCount++;
			CloseHandle(stack);
		});
		if constexpr (RunnerType::HasOwnThread) {
			runner.Wake();
		}

		return ResultStatus::ok;
	}


	bool IsOpen() const override {
		return runner.Call([this](StackType& stack) -> bool {
			static_cast<void>(stack);
			return handle.IsValid();
		});
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (host == nullptr || host[0] == '\0' || parameters.connectTimeoutMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		return ResolveName(std::string_view(host), NowMs(), parameters.connectTimeoutMs, std::nullopt);
	}


	// The peer of the open connection, or noConnection with none open.
	Result<Endpoint> GetPeer() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return runner.Call([this](StackType& stack) -> Result<Endpoint> {
			if (!handle.IsValid()) {
				return ResultStatus::noConnection;
			}

			Result<TcpIp::TcpStatus> status = stack.StatusOf(handle);
			if (status.IsErr()) {
				return ResultStatus::noConnection;
			}

			return status.Value().peer;
		});
	}


	// The first attempt runs in the call that reads the port's state, and each later attempt is the condition of a wait. An attempt that moves bytes
	// ends its wait at once, so the bytes are moved in the lock in which they became possible, and no other call follows. A wait with no room asks
	// once more after its poll, also when its time is up, so a zero budget is one poll and one question.
	ResultStatus WriteByteArray(const uint8 *buffer, uint32 size) override {
		TcpIp::TcpSocket socket{};
		Budget budget{};
		uint32 sent = 0U;
		ResultStatus outcome = runner.Call([this, buffer, size, &socket, &budget, &sent](StackType& stack) -> ResultStatus {
			if (peripheryState == PeripheryState::deinitialized || !handle.IsValid()) {
				return ResultStatus::noInit;
			}

			socket = handle;
			budget = StartBudget(stack, true);
			ResultStatus first = size == 0U ? ResultStatus::ok : SendRest(stack, socket, buffer, size, sent);
			UpdateLeft(stack, budget);
			return first;
		});
		if (outcome == ResultStatus::noInit) {
			return outcome;
		}

		while (outcome != ResultStatus::writeError && sent < size) {
			bool moved = runner.Wait(budget.leftMs, [socket, buffer, size, &budget, &sent, &outcome](StackType& stack) -> bool {
				outcome = SendRest(stack, socket, buffer, size, sent);
				UpdateLeft(stack, budget);
				return outcome != ResultStatus::busy;
			});
			if (!moved) {
				return ResultStatus::timeout;
			}
		}

		return outcome;
	}


	// The first attempt runs in the call that reads the port's state, and each later attempt is the condition of a wait, as in WriteByteArray.
	// A read with no data is one poll and one question, so it still takes what has come.
	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		TcpIp::TcpSocket socket{};
		Budget budget{};
		Result<uint32> received = runner.Call([this, buffer, size, &socket, &budget](StackType& stack) -> Result<uint32> {
			if (peripheryState == PeripheryState::deinitialized || !handle.IsValid()) {
				return ResultStatus::noInit;
			}

			if (size == 0U) {
				return ResultStatus::invalidParameter;
			}

			socket = handle;
			budget = StartBudget(stack, false);
			Result<uint32> first = ReceiveOnce(stack, socket, buffer, size);
			UpdateLeft(stack, budget);
			return first;
		});
		if (received.IsErr() && received.Error() == ResultStatus::timeout) {
			// The wait ends with the last answer, which is timeout when no data has come. Otherwise the answer is the bytes or the error.
			static_cast<void>(runner.Wait(budget.leftMs, [socket, buffer, size, &budget, &received](StackType& stack) -> bool {
				received = ReceiveOnce(stack, socket, buffer, size);
				UpdateLeft(stack, budget);
				return !(received.IsErr() && received.Error() == ResultStatus::timeout);
			}));
		}

		return received;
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
	// Takes over a connection that the listener accepted. It runs inside a call of the runner, and the slot is free: it holds no connection, so
	// it closes none, since a call of the runner must not call the runner again.
	void Adopt(TcpIp::TcpSocket socket) {
		handle = socket;
		accepted = true;
		peripheryState = PeripheryState::initialized;
		parameters = Parameters{};
		ioTimeout = DefaultIoTimeoutMs;
	}


	// Starts the budget of a Read or a Write, with the stack's clock read in the call. A Write has no non-blocking form, so with an I/O timeout of 0 it
	// waits up to the connect timeout. Called with the stack held.
	Budget StartBudget(StackType& stack, bool writing) const {
		Budget budget;
		budget.startMs = stack.Now();
		budget.limitMs = (writing && ioTimeout == 0U) ? parameters.connectTimeoutMs : ioTimeout;
		budget.leftMs = budget.limitMs;
		return budget;
	}


	// Sets the time left of the budget from the stack's clock. Called with the stack held.
	static void UpdateLeft(StackType& stack, Budget& budget) {
		uint32 elapsed = stack.Now() - budget.startMs;
		budget.leftMs = elapsed >= budget.limitMs ? 0U : budget.limitMs - elapsed;
	}


	// One attempt to send the bytes that are still to go, with the stack held. ok when the send ring took some of them, which sent counts; busy when
	// the ring is full; writeError when the connection failed or was closed (Send answers these before it looks at the ring).
	static ResultStatus SendRest(StackType& stack, TcpIp::TcpSocket socket, const uint8 *buffer, uint32 size, uint32& sent) {
		Result<uint32> accepted = stack.SendTcp(socket, std::span<const uint8>(buffer + sent, size - sent));
		if (accepted.IsOk() && accepted.Value() > 0U) {
			sent = sent + accepted.Value();
			return ResultStatus::ok;
		}

		if (accepted.IsErr() && accepted.Error() != ResultStatus::busy) {
			return ResultStatus::writeError;
		}

		return ResultStatus::busy;
	}


	// One attempt to take bytes, with the stack held: the bytes taken, connectionClosed after the peer's FIN or for a connection that is gone, timeout
	// when nothing has come yet, and readError for a failed connection.
	static Result<uint32> ReceiveOnce(StackType& stack, TcpIp::TcpSocket socket, uint8 *buffer, uint32 size) {
		Result<uint32> received = stack.ReceiveTcp(socket, std::span<uint8>(buffer, size));
		if (received.IsOk()) {
			return received;
		}

		if (received.Error() == ResultStatus::notExist || received.Error() == ResultStatus::connectionClosed) {
			return ResultStatus::connectionClosed;
		}

		return received.Error() == ResultStatus::timeout ? ResultStatus::timeout : ResultStatus::readError;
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


	// Releases the connection of the handle, without counting it as a Close(), and returns the count of the Close() calls at that moment. An Open()
	// takes this count, so a Close() that comes later ends it, and one that came before does not.
	uint32 ReleaseOldConnection() {
		return runner.Call([this](StackType& stack) -> uint32 {
			CloseHandle(stack);
			return closeCount;
		});
	}


	// Releases the connection of the handle. Called inside a call of the runner.
	void CloseHandle(StackType& stack) {
		if (handle.IsValid()) {
			static_cast<void>(stack.CloseTcp(handle));
			handle = TcpIp::TcpSocket{};
		}
	}


	// True when an Open() that took generation has been ended by a Close(). Called inside a call of the runner, or inside a wait.
	bool Ended(std::optional<uint32> generation) const {
		return generation.has_value() && generation.value() != closeCount;
	}


	// Ended, read in a call of the runner of its own, for the places that are outside a call.
	bool EndedNow(std::optional<uint32> generation) {
		return runner.Call([this, generation](StackType& stack) -> bool {
			static_cast<void>(stack);
			return Ended(generation);
		});
	}


	// Ends an Open() that a Close() has ended during its resolution. owned tells whether this port started the resolution that runs: only then it is
	// cancelled, since nothing else starts one while it runs. The call returns noConnection, as a Close() during the connect does.
	Result<Ipv4Address> EndedResolution(bool owned) {
		if (owned) {
			runner.Call([this](StackType& stack) {
				static_cast<void>(stack);
				resolver->Cancel();
			});
		}

		return ResultStatus::noConnection;
	}


	// A literal is answered at once. A name goes to the resolver, which is given the time left of limitMs since start. A port without a resolver
	// refuses a name with notSupported. generation is the count that an Open() took; Resolve() gives none, and then nothing ends it.
	Result<Ipv4Address> ResolveName(std::string_view host, uint32 start, uint32 limitMs, std::optional<uint32> generation) {
		Ipv4Address literal;
		if (TcpIp::AddressCodec::ParseIpv4Literal(host, literal)) {
			return literal;
		}

		if constexpr (resolverBuilt) {
			return ResolveWithResolver(host, start, limitMs, generation);
		} else {
			return ResultStatus::notSupported;
		}
	}


	// Starts this port's resolution in one call of the runner. A name that the resolver answers at once (a cached name) is taken in the same call,
	// so that no other port can start a resolution and overwrite the answer first. answered tells whether outcome holds the answer.
	ResultStatus StartResolution(std::string_view host, bool& answered, Result<Ipv4Address>& outcome) {
		return runner.Call([this, host, &answered, &outcome](StackType& stack) -> ResultStatus {
			static_cast<void>(stack);
			return TryStart(host, answered, outcome);
		});
	}


	// Starts the resolution in the resolver. The caller holds the stack.
	ResultStatus TryStart(std::string_view host, bool& answered, Result<Ipv4Address>& outcome) {
		ResultStatus started = resolver->Start(host);
		answered = started == ResultStatus::ok && resolver->GetState() == TcpIp::DnsState::finished;
		if (answered) {
			outcome = resolver->GetResult();
		}

		return started;
	}


	// The resolver runs through its Start, and its Poll and state inside the runner's wait. A runner with a thread of its own waits for the resolver
	// while another port's resolution runs, until this port's deadline. Without one the port answers busy at once.
	Result<Ipv4Address> ResolveWithResolver(std::string_view host, uint32 start, uint32 limitMs, std::optional<uint32> generation) {
		bool answered = false;
		Result<Ipv4Address> outcome = ResultStatus::notReady;
		ResultStatus started = StartResolution(host, answered, outcome);
		if constexpr (RunnerType::HasOwnThread) {
			while (started == ResultStatus::busy) {
				bool available = runner.Wait(RemainingMs(start, limitMs), [this, host, generation, &answered, &outcome, &started](StackType& stack) -> bool {
					static_cast<void>(stack);
					if (Ended(generation)) {
						return true;
					}

					started = TryStart(host, answered, outcome);
					return started != ResultStatus::busy;
				});
				if (!available) {
					// The resolution in the resolver is another port's, so it is not cancelled.
					return ResultStatus::timeout;
				}

				if (EndedNow(generation)) {
					return EndedResolution(started == ResultStatus::ok && !answered);
				}
			}
		}

		if (EndedNow(generation)) {
			return EndedResolution(started == ResultStatus::ok && !answered);
		}

		if (started == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		if (started != ResultStatus::ok) {
			return ResultStatus::notFound;
		}

		if (!answered) {
			runner.Wait(RemainingMs(start, limitMs), [this, generation, &answered, &outcome](StackType& stack) -> bool {
				static_cast<void>(stack);
				resolver->Poll();
				if (resolver->GetState() == TcpIp::DnsState::finished) {
					outcome = resolver->GetResult();
					answered = true;
					return true;
				}

				return Ended(generation);
			});
			if (!answered) {
				// Nothing else starts a resolution while this one runs, so the resolver still holds this port's, and Cancel ends only that.
				runner.Call([this](StackType& stack) {
					static_cast<void>(stack);
					resolver->Cancel();
				});
				return EndedNow(generation) ? ResultStatus::noConnection : ResultStatus::timeout;
			}
		}

		if (outcome.IsErr()) {
			return ResultStatus::notFound;
		}

		return outcome.Value();
	}


	// Opens the connection to address and port, with the time left of the connect timeout since start, and waits for the handshake.
	ResultStatus Connect(Ipv4Address address, uint16 port, uint32 start, uint32 generation) {
		uint32 remaining = RemainingMs(start, parameters.connectTimeoutMs);
		if (remaining == 0U) {
			return ResultStatus::timeout;
		}

		TcpIp::TcpSocketSettings settings;
		settings.noDelay = true;
		settings.connectTimeoutMs = remaining;
		Endpoint peer{ address, port };
		// The check and the connect are in one call, and handle is stored in it too, so a Close() cannot come between them.
		Result<TcpIp::TcpSocket> opened = runner.Call([this, peer, settings, generation](StackType& stack) -> Result<TcpIp::TcpSocket> {
			if (closeCount != generation) {
				return ResultStatus::noConnection;
			}

			Result<TcpIp::TcpSocket> result = stack.ConnectTcp(peer, settings);
			if (result.IsOk()) {
				handle = result.Value();
			}

			return result;
		});
		if (opened.IsErr()) {
			bool noRoom = opened.Error() == ResultStatus::busy || opened.Error() == ResultStatus::outOfMemory;
			return noRoom ? ResultStatus::busy : ResultStatus::noConnection;
		}

		TcpIp::TcpSocket socket = opened.Value();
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


	// Aborts the connection of the handle, and frees its slot. The slot is free after the abort, inside the same call.
	void AbortHandle() {
		runner.Call([this](StackType& stack) {
			if (handle.IsValid()) {
				static_cast<void>(stack.AbortTcp(handle));
				handle = TcpIp::TcpSocket{};
			}
		});
	}
};
