#pragma once
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalSystem.h>
#include <algorithm>
#include <cstddef>
#include <deque>
#include <span>
#include <vector>


// Scripted transport for the client tests. The incoming bytes are queued as chunks, and one Read() returns bytes of at most one
// chunk, so a test splits the stream at any byte. An empty queue reads as a timeout (0 bytes, no wait). Every byte the client writes is
// kept in written, and the timeout of each Write() call is kept in writeTimeouts (also for a refused write). A failure is set before
// the call it should hit: FailOpen, FailWrite and FailRead apply to the next call of that kind and are then cleared. CloseFromPeer()
// makes Read() return noConnection once the queued chunks are read. It does not close the transport: the client must call Close(),
// as it does with a real connection. With clockMs set to a fake clock, an empty read advances *clockMs by its timeout before it returns 0,
// as a read that waits for the time would, so a client's wait loop on the fake clock ends. Without it, the clock is left as it is.
// With advancesSystemClock set (and clockMs null), an empty read calls System::DelayMs(timeoutMs) instead, so the simulated system clock that
// the client reads moves as it does on the target, where the reconnect wait uses the same clock.
class FakeTransport {
public:
	std::deque<std::vector<uint8>> chunks;
	std::vector<uint8> written;
	std::vector<uint32> readTimeouts;
	std::vector<uint32> writeTimeouts;
	int openCount = 0;
	int closeCount = 0;
	int writeCount = 0;
	int readCount = 0;
	bool peerClosed = false;
	bool advancesSystemClock = false;
	uint32* clockMs = nullptr;

private:
	bool open = false;
	ResultStatus pendingOpenFailure = ResultStatus::ok;
	ResultStatus pendingWriteFailure = ResultStatus::ok;
	ResultStatus pendingReadFailure = ResultStatus::ok;


public:
	void Queue(std::span<const uint8> bytes) {
		chunks.emplace_back(bytes.begin(), bytes.end());
	}


	void CloseFromPeer() {
		peerClosed = true;
	}


	void FailOpen(ResultStatus status) {
		pendingOpenFailure = status;
	}


	void FailWrite(ResultStatus status) {
		pendingWriteFailure = status;
	}


	void FailRead(ResultStatus status) {
		pendingReadFailure = status;
	}


	ResultStatus Open(const char* host, uint16 port) {
		(void)host;
		(void)port;
		openCount++;
		if (pendingOpenFailure != ResultStatus::ok) {
			ResultStatus status = pendingOpenFailure;
			pendingOpenFailure = ResultStatus::ok;
			return status;
		}

		open = true;
		return ResultStatus::ok;
	}


	ResultStatus Close() {
		closeCount++;
		open = false;
		return ResultStatus::ok;
	}


	bool IsOpen() const {
		return open;
	}


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		writeCount++;
		writeTimeouts.push_back(timeoutMs);
		if (!open) {
			return ResultStatus::noInit;
		}

		if (pendingWriteFailure != ResultStatus::ok) {
			ResultStatus status = pendingWriteFailure;
			pendingWriteFailure = ResultStatus::ok;
			return status;
		}

		written.insert(written.end(), bytes.begin(), bytes.end());
		return ResultStatus::ok;
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		readCount++;
		readTimeouts.push_back(timeoutMs);
		if (!open) {
			return ResultStatus::noInit;
		}

		if (pendingReadFailure != ResultStatus::ok) {
			ResultStatus status = pendingReadFailure;
			pendingReadFailure = ResultStatus::ok;
			return status;
		}

		if (chunks.empty()) {
			if (peerClosed) {
				return ResultStatus::noConnection;
			}

			if (clockMs != nullptr) {
				*clockMs += timeoutMs;
			} else if (advancesSystemClock) {
				System::DelayMs(timeoutMs);
			}

			return static_cast<uint32>(0);
		}

		std::vector<uint8>& chunk = chunks.front();
		std::size_t count = std::min(buffer.size(), chunk.size());
		std::copy(chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(count), buffer.begin());
		chunk.erase(chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(count));
		if (chunk.empty()) {
			chunks.pop_front();
		}

		return static_cast<uint32>(count);
	}
};


static_assert(Mqtt::Transport<FakeTransport>, "FakeTransport must satisfy Mqtt::Transport");
