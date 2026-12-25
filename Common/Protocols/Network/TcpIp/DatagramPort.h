#pragma once
// The DatagramAdapter port over the UDP sockets of a TcpIp::Interface (stage 1b-2). The adapter binds one socket of the interface: SetParameters
// opens it, or reopens it on the new port, and Close shuts it. SendTo and ReceiveFrom map onto the native SendTo and ReceiveFrom, and the
// adapter's contract statuses are kept: noInit before the first SetParameters, noConnection after Close, timeout when nothing arrives.
//
// The port reaches the stack only through its runner (StackRunner.h), as SocketPort does: every call of the stack is a Call, and the receive
// is a Wait. With CooperativeRunner the receive polls the interface itself, and it does not sleep: ReceiveFrom with a non-zero I/O timeout polls
// the interface, tries the socket's queue, and repeats until the timeout has passed on the interface's clock. A runner with a thread of its own
// sleeps between the polls, and the template takes the place of the cooperative one without a change here.
//
// Threads. One thread calls SetParameters, SetIoTimeout, GetLocalPort, JoinMulticast, LeaveMulticast and the destructor. ReceiveFrom and SendTo
// may run in two threads at the same time: one receives while the other sends. Close() may come from any thread at any time: it ends a
// ReceiveFrom that waits, which then returns noConnection, and a SendTo that follows it returns noConnection too. Close() wakes the runner's
// thread, so the receive ends at once. The socket is read only inside a Call, so a call of the other thread never sees a half-closed socket.
// The port must not be destroyed while another thread is in one of its calls.
//
// The template takes the runner by reference, so the port holds no copy of the stack. The interface must have Udp(), and for JoinMulticast
// and LeaveMulticast, MulticastGroups() too; without it those two calls return notSupported.
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


template <typename RunnerType>
class DatagramPort : public DatagramAdapter {
	static_assert(StackRunner<RunnerType>, "TcpIp: DatagramPort needs a runner with Call and Wait, such as CooperativeRunner");

public:
	using StackType = typename RunnerType::StackType;


private:
	RunnerType& runner;
	TcpIp::UdpSocket socket{};
	bool socketOpen = false;


public:
	explicit DatagramPort(RunnerType& given) : runner(given) {
	}


	~DatagramPort() {
		if (peripheryState == PeripheryState::initialized) {
			static_cast<void>(Deinitialization());
		}
	}


	// Turns the port off: the socket is closed, and the port is deinitialized (IAdapter's contract).
	ResultStatus Deinitialization() override {
		ResultStatus before = BeforeDeinitialization();
		if (before != ResultStatus::ok) {
			return before;
		}

		ResultStatus status = Close();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus SendTo(const Endpoint& to, std::span<const uint8> data) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		return runner.Call([this, to, data](StackType& stack) -> ResultStatus {
			if (!socketOpen) {
				return ResultStatus::noConnection;
			}

			return stack.SendTo(socket, to, data);
		});
	}


	// Receives one datagram into buffer. With an I/O timeout of 0 it polls once and returns timeout when nothing is queued. Otherwise it waits
	// through the runner, and it returns timeout when the I/O timeout has passed on the interface's clock.
	Result<Datagram> ReceiveFrom(std::span<uint8> buffer) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		Datagram datagram;
		ResultStatus outcome = ResultStatus::timeout;
		static_cast<void>(runner.Wait(ioTimeout, [this, buffer, &datagram, &outcome](StackType& stack) -> bool {
			if (!socketOpen) {
				outcome = ResultStatus::noConnection;
				return true;
			}

			Result<TcpIp::UdpDatagram> received = stack.ReceiveFrom(socket, buffer);
			if (received.IsOk()) {
				datagram.size = received.Value().size;
				datagram.from = received.Value().from;
				datagram.truncated = received.Value().truncated;
				outcome = ResultStatus::ok;
				return true;
			}

			outcome = received.Error();
			return outcome != ResultStatus::timeout;
		}));

		if (outcome != ResultStatus::ok) {
			return outcome;
		}

		return datagram;
	}


	ResultStatus JoinMulticast(Ipv4Address group) override {
		return runner.Call([this, group](StackType& stack) -> ResultStatus {
			if (!socketOpen) {
				return ResultStatus::noConnection;
			}

			if constexpr (StackType::multicastEnabled) {
				return stack.JoinMulticast(socket, group);
			} else {
				static_cast<void>(stack);
				return ResultStatus::notSupported;
			}
		});
	}


	ResultStatus LeaveMulticast(Ipv4Address group) override {
		return runner.Call([this, group](StackType& stack) -> ResultStatus {
			if (!socketOpen) {
				return ResultStatus::noConnection;
			}

			if constexpr (StackType::multicastEnabled) {
				return stack.LeaveMulticast(socket, group);
			} else {
				static_cast<void>(stack);
				return ResultStatus::notSupported;
			}
		});
	}


	Result<uint16> GetLocalPort() override {
		return runner.Call([this](StackType& stack) -> Result<uint16> {
			if (!socketOpen) {
				return ResultStatus::noConnection;
			}

			return stack.LocalPortOf(socket);
		});
	}


	// Closes the socket. Until the next SetParameters() the send and the receive return noConnection. Closing a closed socket is ok.
	ResultStatus Close() override {
		ResultStatus status = runner.Call([this](StackType& stack) -> ResultStatus {
			if (!socketOpen) {
				return ResultStatus::ok;
			}

			socketOpen = false;
			return stack.CloseUdp(socket);
		});
		if constexpr (RunnerType::HasOwnThread) {
			runner.Wake();
		}

		return status;
	}


protected:
	// Binds the port of the parameters. An open socket is closed first, so SetParameters reopens it.
	ResultStatus Initialization() override {
		static_cast<void>(Close());

		uint16 localPort = parameters.localPort;
		bool broadcast = parameters.broadcast;
		return runner.Call([this, localPort, broadcast](StackType& stack) -> ResultStatus {
			Result<TcpIp::UdpSocket> opened = stack.OpenUdp(localPort, broadcast);
			if (opened.IsErr()) {
				return opened.Error();
			}

			socket = opened.Value();
			socketOpen = true;
			return ResultStatus::ok;
		});
	}
};
