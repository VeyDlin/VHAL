#pragma once
#include "FakeTransport.h"
#include <Protocols/Network/Mqtt/Listener.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A connection of FakeListener. It refers to a FakeTransport of the listener's array, so the test reads what the broker wrote and
// sees the Close() the broker made, through the FakeTransport it filled.
class FakeListenerConnection {
private:
	FakeTransport& transport;


public:
	explicit FakeListenerConnection(FakeTransport& transportRef) : transport(transportRef) {
	}


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		return transport.Write(bytes, timeoutMs);
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		return transport.Read(buffer, timeoutMs);
	}


	ResultStatus Close() {
		return transport.Close();
	}


	bool IsOpen() const {
		return transport.IsOpen();
	}
};


// Scripted listener for the broker tests. Its connections are the entries of a fixed array of FakeTransport that the test fills. Each
// Offer() makes the next entry pending, and Accept() hands out the pending entries in order, already open. Before that, the test can
// script one failure for the next Accept(): FailAccept(timeout), FailAccept(busy) or FailAccept(noConnection). It applies once and is
// then cleared, as FakeTransport's FailWrite() does. Close() makes every later Accept() return noConnection.
//
// Every timeoutMs passed to Accept() is kept in acceptTimeouts, also for a refused Accept(). With no pending entry, Accept() returns
// timeout, as it would after waiting its limit. With clockMs set to a fake clock, that wait advances *clockMs by its timeoutMs first, so a
// broker's wait loop on the fake clock ends. Without it, the clock is left as it is.
template <std::size_t Capacity = 4U>
class FakeListener {
public:
	using ConnectionType = FakeListenerConnection;

	std::array<FakeTransport, Capacity> connections;
	std::vector<uint32> acceptTimeouts;
	std::size_t offeredCount = 0U;
	std::size_t acceptedCount = 0U;
	int closeCount = 0;
	uint32* clockMs = nullptr;

private:
	bool closed = false;
	ResultStatus pendingFailure = ResultStatus::ok;


public:
	void Offer() {
		if (offeredCount < Capacity) {
			offeredCount++;
		}
	}


	void FailAccept(ResultStatus status) {
		pendingFailure = status;
	}


	Result<ConnectionType> Accept(uint32 timeoutMs) {
		acceptTimeouts.push_back(timeoutMs);
		if (closed) {
			return ResultStatus::noConnection;
		}

		if (pendingFailure != ResultStatus::ok) {
			ResultStatus status = pendingFailure;
			pendingFailure = ResultStatus::ok;
			return status;
		}

		if (acceptedCount >= offeredCount) {
			if (clockMs != nullptr) {
				*clockMs += timeoutMs;
			}

			return ResultStatus::timeout;
		}

		FakeTransport& transport = connections[acceptedCount];
		acceptedCount++;
		transport.Open("client.example", 0);
		return ConnectionType(transport);
	}


	ResultStatus Close() {
		closeCount++;
		closed = true;
		return ResultStatus::ok;
	}
};


static_assert(Mqtt::Connection<FakeListenerConnection>, "FakeListenerConnection must satisfy Mqtt::Connection");
static_assert(Mqtt::Listener<FakeListener<>>, "FakeListener must satisfy Mqtt::Listener");
