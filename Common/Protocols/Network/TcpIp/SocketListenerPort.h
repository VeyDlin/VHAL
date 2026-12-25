#pragma once
// The SocketListenerAdapter port over the listeners of a TcpIp::Interface built with Tcp() and TcpListeners(). It binds a port with ListenTcp, and
// hands out the connections that the stack establishes, each as a SocketPort from a pool that the port owns, so accepting needs no heap. Like
// SocketPort, it reaches the stack only through its runner (StackRunner.h), so a runner with a lock can take the place of CooperativeRunner.
//
// Statuses. Accept: noInit when deinitialized; noConnection when the listener is closed; busy when every pooled port is open, and then nothing is
// taken from the stack, so the connection waits there; timeout when no connection is established within the accept timeout, and an accept timeout
// of 0 polls the stack once before it answers. SetParameters: the backlog counts as 1 when it is 0, since the stack refuses a backlog of 0. Before
// the new listener is opened, the listener and every pooled connection are closed, so an open listener is rebound at once. A failed binding gives
// the stack's addressAlreadyInUse (the port is held by a listener) or busy (every listener of the interface is open), and noConnection for any
// other failure. The host port gives noConnection for both, and these two statuses name their cause. The connections have noDelay on, as
// SocketPort sets it, so a response that is written in several pieces is not held back by the Nagle algorithm. Close: the connections that nobody accepted
// are reset and the port is freed; the accepted connections stay open. Deinitialization and the destructor close everything.
//
// Who polls. Accept waits through the runner, which polls the stack while it waits, as the other socket ports do. A loop that only accepts, and
// reads or writes the accepted connections with no wait, must call the interface's Poll() itself.
//
// The pool holds SocketPort<RunnerType> objects, so the connections are the type that Mqtt::SocketListener and the HTTP and WebSocket servers take.
//
// Threads. The accepting thread makes the calls of the listener: Accept, GetLocalPort, SetParameters and Deinitialization. Accept() is called by one
// thread only. Close() may come from any thread at any time: it stops the listening, and a waiting Accept() ends with noConnection at once, since
// Close() wakes the runner. A connection that Accept() has taken from the stack when the Close() comes is still handed out. Accept, Close and
// GetLocalPort read and write the listener only inside a call of the runner, with the stack call that goes with it. An accepted connection has an
// owner, the thread that uses it, and a Close() of that connection may come from any thread, as SocketPort says. A free slot is found and adopted
// inside the runner's lock: the accepting thread checks that the slot is free, and adopts the connection in the call that takes it from the stack, so the
// owner of a connection that it has closed makes no call on it after Close() returns. SetParameters and Deinitialization close every pooled
// connection, so they are not called while the owners use them.
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <concepts>
#include <cstddef>
#include <utility>


// An interface that has listeners: ListenTcp exists for it, which is the case when the builder has TcpListeners().
template <typename InterfaceType>
concept TcpListenerStack = requires(InterfaceType& stack, TcpIp::TcpListenerSettings settings) {
	stack.ListenTcp(static_cast<uint16>(0U), settings);
};


template <typename RunnerType, std::size_t PoolSize>
class SocketListenerPort : public SocketListenerAdapter {
	static_assert(StackRunner<RunnerType>, "TcpIp: SocketListenerPort needs a runner with Call and Wait, such as CooperativeRunner");
	static_assert(RunnerType::StackType::tcpEnabled, "TcpIp: SocketListenerPort needs an interface built with Tcp()");
	static_assert(TcpListenerStack<typename RunnerType::StackType>, "TcpIp: SocketListenerPort needs an interface built with TcpListeners()");
	static_assert(PoolSize > 0U, "TcpIp: SocketListenerPort needs at least one pooled connection");


public:
	using StackType = typename RunnerType::StackType;
	using ConnectionType = SocketPort<RunnerType>;


private:
	RunnerType& runner;
	std::array<ConnectionType, PoolSize> connections;
	// Read and written only inside a call of the runner, with the stack call that goes with it, so a Close() from another thread is safe.
	TcpIp::TcpListener listener{};


public:
	explicit SocketListenerPort(RunnerType& given) : SocketListenerPort(given, std::make_index_sequence<PoolSize>{}) {
	}


	SocketListenerPort(const SocketListenerPort&) = delete;
	SocketListenerPort& operator=(const SocketListenerPort&) = delete;


	// A listener that was never set up through SetParameters() can still hold connections, so they are closed here too.
	~SocketListenerPort() {
		if (peripheryState == PeripheryState::initialized) {
			static_cast<void>(Deinitialization());
		} else {
			static_cast<void>(Close());
			CloseConnections();
		}
	}


	// Closes the listener and every pooled connection, then marks the port deinitialized (IAdapter's contract).
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		static_cast<void>(Close());
		for (ConnectionType& connection : connections) {
			static_cast<void>(connection.Deinitialization());
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	Result<SocketAdapter *> Accept() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// The listener and a free slot are read in one call. The slot is checked before the stack is asked, so with every slot in use the connection
		// stays in the stack.
		TcpIp::TcpListener current{};
		ConnectionType *slot = nullptr;
		runner.Call([this, &current, &slot](StackType& stack) {
			static_cast<void>(stack);
			current = listener;
			slot = FreeConnection();
		});
		if (!current.IsValid()) {
			return ResultStatus::noConnection;
		}

		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		// The connection is adopted in the call that takes it from the stack, so no other call comes between the two.
		ResultStatus outcome = ResultStatus::timeout;
		runner.Wait(acceptTimeout, [current, slot, &outcome](StackType& stack) -> bool {
			Result<TcpIp::TcpSocket> result = stack.AcceptTcp(current);
			if (result.IsOk()) {
				slot->Adopt(result.Value());
				outcome = ResultStatus::ok;
				return true;
			}

			outcome = result.Error();
			return outcome != ResultStatus::timeout;
		});

		if (outcome != ResultStatus::ok) {
			return outcome == ResultStatus::timeout ? ResultStatus::timeout : ResultStatus::noConnection;
		}

		SocketAdapter *connection = slot;
		return connection;
	}


	Result<uint16> GetLocalPort() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		Result<uint16> port = runner.Call([this](StackType& stack) -> Result<uint16> {
			if (!listener.IsValid()) {
				return ResultStatus::noConnection;
			}

			return stack.LocalPortOf(listener);
		});
		if (port.IsErr()) {
			return ResultStatus::noConnection;
		}

		return port.Value();
	}


	// Stops listening: the connections that nobody accepted are reset, and the port is freed. The accepted connections stay open.
	ResultStatus Close() override {
		runner.Call([this](StackType& stack) {
			if (listener.IsValid()) {
				static_cast<void>(stack.CloseTcpListener(listener));
				listener = TcpIp::TcpListener{};
			}
		});
		if constexpr (RunnerType::HasOwnThread) {
			runner.Wake();
		}

		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		static_cast<void>(Close());
		CloseConnections();

		TcpIp::TcpListenerSettings settings;
		settings.backlog = static_cast<uint8>(parameters.backlog == 0U ? 1U : parameters.backlog);
		settings.noDelay = true;
		uint16 port = parameters.port;
		Result<TcpIp::TcpListener> opened = runner.Call([this, port, settings](StackType& stack) -> Result<TcpIp::TcpListener> {
			Result<TcpIp::TcpListener> result = stack.ListenTcp(port, settings);
			if (result.IsOk()) {
				listener = result.Value();
			}

			return result;
		});
		if (opened.IsErr()) {
			return OpenFailure(opened.Error());
		}

		return AfterInitialization();
	}


private:
	// Opens the pool with one SocketPort per index. A SocketPort is not copyable, so each element is built from its own prvalue.
	template <std::size_t... Index>
	SocketListenerPort(RunnerType& given, std::index_sequence<Index...>) :
		runner(given),
		connections{ (static_cast<void>(Index), ConnectionType(given))... } {
	}


	// The first pooled connection that holds no connection, or nullptr. Called with the stack held.
	ConnectionType *FreeConnection() {
		for (ConnectionType& connection : connections) {
			if (!connection.handle.IsValid()) {
				return &connection;
			}
		}

		return nullptr;
	}


	void CloseConnections() {
		for (ConnectionType& connection : connections) {
			static_cast<void>(connection.Close());
		}
	}


	// The stack's refusals that name their cause are kept. Any other failure of the binding is noConnection, as the host port gives it.
	static ResultStatus OpenFailure(ResultStatus failure) {
		if (failure == ResultStatus::addressAlreadyInUse || failure == ResultStatus::busy) {
			return failure;
		}

		return ResultStatus::noConnection;
	}
};
