#pragma once
// The DatagramAdapter port over the UDP sockets of a TcpIp::Interface (stage 1b-2). The adapter binds one socket of the interface: SetParameters
// opens it, or reopens it on the new port, and Close shuts it. SendTo and ReceiveFrom map onto the native SendTo and ReceiveFrom, and the
// adapter's contract statuses are kept: noInit before the first SetParameters, noConnection after Close, timeout when nothing arrives.
//
// The receive is cooperative, and it does not sleep. ReceiveFrom with a non-zero I/O timeout calls the interface's Poll(), tries the socket's
// queue, and repeats until the timeout has passed on the interface's clock. This is the bare-metal model: the caller's loop is the only thing that
// runs the stack, so Poll() must not run concurrently from another thread, and a Poll() that is not called does not receive. An RTOS model, which
// waits between polls, is a later stage.
//
// The template takes the interface by reference, so the port holds no copy of the stack. The interface must have Udp(), and for JoinMulticast
// and LeaveMulticast, MulticastGroups() too; without it those two calls return notSupported.
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <span>


template <typename InterfaceType>
class DatagramPort : public DatagramAdapter {
private:
	InterfaceType& stack;
	TcpIp::UdpSocket socket{};
	bool socketOpen = false;


public:
	explicit DatagramPort(InterfaceType& given) : stack(given) {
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

		if (!socketOpen) {
			return ResultStatus::noConnection;
		}

		return stack.SendTo(socket, to, data);
	}


	// Receives one datagram into buffer. With an I/O timeout of 0 it polls once and returns timeout when nothing is queued. Otherwise it polls
	// and checks the queue until the timeout has passed, on the interface's clock, and then it returns timeout.
	Result<Datagram> ReceiveFrom(std::span<uint8> buffer) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (!socketOpen) {
			return ResultStatus::noConnection;
		}

		uint32 start = stack.Now();
		for (;;) {
			stack.Poll();
			Result<TcpIp::UdpDatagram> received = stack.ReceiveFrom(socket, buffer);
			if (received.IsOk()) {
				Datagram result;
				result.size = received.Value().size;
				result.from = received.Value().from;
				result.truncated = received.Value().truncated;
				return result;
			}

			if (received.Error() != ResultStatus::timeout) {
				return received.Error();
			}

			if (ioTimeout == 0U || Ticks::Elapsed(stack.Now(), start, ioTimeout)) {
				return ResultStatus::timeout;
			}
		}
	}


	ResultStatus JoinMulticast(Ipv4Address group) override {
		if (!socketOpen) {
			return ResultStatus::noConnection;
		}

		if constexpr (InterfaceType::multicastEnabled) {
			return stack.JoinMulticast(socket, group);
		} else {
			return ResultStatus::notSupported;
		}
	}


	ResultStatus LeaveMulticast(Ipv4Address group) override {
		if (!socketOpen) {
			return ResultStatus::noConnection;
		}

		if constexpr (InterfaceType::multicastEnabled) {
			return stack.LeaveMulticast(socket, group);
		} else {
			return ResultStatus::notSupported;
		}
	}


	Result<uint16> GetLocalPort() override {
		if (!socketOpen) {
			return ResultStatus::noConnection;
		}

		return stack.LocalPortOf(socket);
	}


	// Closes the socket. Until the next SetParameters() the send and the receive return noConnection. Closing a closed socket is ok.
	ResultStatus Close() override {
		if (!socketOpen) {
			return ResultStatus::ok;
		}

		socketOpen = false;
		return stack.CloseUdp(socket);
	}


protected:
	// Binds the port of the parameters. An open socket is closed first, so SetParameters reopens it.
	ResultStatus Initialization() override {
		if (socketOpen) {
			static_cast<void>(Close());
		}

		Result<TcpIp::UdpSocket> opened = stack.OpenUdp(parameters.localPort, parameters.broadcast);
		if (opened.IsErr()) {
			return opened.Error();
		}

		socket = opened.Value();
		socketOpen = true;
		return ResultStatus::ok;
	}
};
