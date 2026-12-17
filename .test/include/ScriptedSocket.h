#pragma once
#include <Adapter/SocketAdapter.h>
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>


// SocketAdapter fake for byte-exact tests, shared by the WebSocket and MQTT tests. Reads come from a script; writes are recorded.
// Time is simulated: a read that times out advances nowMs by the I/O timeout the client set (none when that is 0), so handshake,
// close and poll deadlines pass without sleeping.
class ScriptedSocket : public SocketAdapter {
public:
	static constexpr uint32 kSocketTimeoutMs = 1000;

	struct Step {
		std::vector<uint8> bytes;
		ResultStatus status = ResultStatus::ok;
	};


	std::deque<Step> script;
	std::vector<uint8> written;
	uint32 nowMs = 0;
	bool opened = false;
	int openCount = 0;
	int closeCount = 0;
	std::string lastHost;
	uint16 lastPort = 0;
	int writeCalls = 0;
	int failWriteCall = -1;
	// Connect timeout in Parameters when Open() was called, and the I/O timeout each read and each write ran with, in order.
	uint32 connectTimeoutAtOpen = 0;
	uint32 ioTimeoutMs = kSocketTimeoutMs;
	std::vector<uint32> readTimeouts;
	std::vector<uint32> writeTimeouts;


	void Queue(const std::vector<uint8>& bytes) {
		Step step;
		step.bytes = bytes;
		script.push_back(step);
	}


	void QueueText(const std::string& text) {
		Queue(std::vector<uint8>(text.begin(), text.end()));
	}


	void QueueStatus(ResultStatus status) {
		Step step;
		step.status = status;
		script.push_back(step);
	}


	ResultStatus Open(const char* host, uint16 hostPort) override {
		opened = true;
		openCount++;
		lastHost = host;
		lastPort = hostPort;
		connectTimeoutAtOpen = parameters.connectTimeoutMs;
		return ResultStatus::ok;
	}


	void SetIoTimeout(uint32 val) override {
		SocketAdapter::SetIoTimeout(val);
		ioTimeoutMs = val;
	}


	ResultStatus Close() override {
		if (opened) {
			closeCount++;
		}

		opened = false;
		return ResultStatus::ok;
	}


	bool IsOpen() const override {
		return opened;
	}


	Result<Ipv4Address> Resolve(const char* host) override {
		(void)host;
		return ResultStatus::notFound;
	}


	ResultStatus WriteByteArray(const uint8* buffer, uint32 size) override {
		writeCalls++;
		writeTimeouts.push_back(ioTimeoutMs);
		if (writeCalls == failWriteCall) {
			return ResultStatus::writeError;
		}

		written.insert(written.end(), buffer, buffer + size);
		return ResultStatus::ok;
	}


	Result<uint32> ReadByteArray(uint8* buffer, uint32 size) override {
		readTimeouts.push_back(ioTimeoutMs);
		while (!script.empty() && script.front().status == ResultStatus::ok && script.front().bytes.empty()) {
			script.pop_front();
		}

		if (script.empty()) {
			nowMs += ioTimeoutMs;
			return ResultStatus::timeout;
		}

		Step& step = script.front();
		if (step.status != ResultStatus::ok) {
			ResultStatus status = step.status;
			script.pop_front();
			if (status == ResultStatus::timeout) {
				nowMs += ioTimeoutMs;
			}

			return status;
		}

		uint32 count = std::min(size, static_cast<uint32>(step.bytes.size()));
		std::copy(step.bytes.begin(), step.bytes.begin() + count, buffer);
		step.bytes.erase(step.bytes.begin(), step.bytes.begin() + count);
		if (step.bytes.empty()) {
			script.pop_front();
		}

		return count;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


inline std::vector<uint8> Bytes(const std::string& text) {
	return std::vector<uint8>(text.begin(), text.end());
}


inline std::vector<uint8> Concat(std::vector<uint8> first, const std::vector<uint8>& second) {
	first.insert(first.end(), second.begin(), second.end());
	return first;
}
