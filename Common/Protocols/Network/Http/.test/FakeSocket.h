#pragma once
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Utilities/Result/Result.h>
#include <cstring>
#include <functional>
#include <string>
#include <vector>



// Scripted SocketAdapter. Reads return the bytes of one slice at a time, so each slice behaves like one packet.
// A slice equal to CloseMarker makes one read return connectionClosed, then the script continues: that is a server
// that closed an idle keep-alive connection.
class FakeSocket : public SocketAdapter {
public:
	static inline const char *CloseMarker = "\x01" "CLOSE";

	std::vector<std::string> slices;
	std::string written;
	int openCount = 0;
	std::string lastHost;
	uint16 lastPort = 0;
	// What a read returns once the slices run out. connectionClosed is the normal end of a close-delimited body.
	ResultStatus endStatus = ResultStatus::connectionClosed;
	// Runs before every read, so a test can defragment the heap while the client is mid-parse.
	std::function<void()> beforeRead;
	// Connect timeout in Parameters when Open() was called, and the I/O timeout each read ran with, in order.
	uint32 connectTimeoutAtOpen = 0;
	std::vector<uint32> readTimeouts;
	// The I/O timeout that each write ran with, in order. A write that is refused before it reaches the socket adds nothing.
	std::vector<uint32> writeTimeouts;
	// What every write returns. A value other than ok refuses the write, and the write adds nothing.
	ResultStatus writeStatus = ResultStatus::ok;
	// The size and the address of the buffer of each accepted write, in order. A test counts the writes that reach the socket with them.
	std::vector<uint32> writeSizes;
	std::vector<const uint8 *> writePointers;
	// The number of writes that are accepted. The write after the last accepted one fails with writeError, and so do the writes after it.
	std::size_t writesAllowed = static_cast<std::size_t>(-1);

private:
	uint32 ioTimeoutMs = 10000;
	bool open = false;
	std::size_t nextSlice = 0;
	std::size_t offsetInSlice = 0;

public:
	ResultStatus Open(const char *host, uint16 port) override {
		open = true;
		openCount++;
		lastHost = host;
		lastPort = port;
		connectTimeoutAtOpen = parameters.connectTimeoutMs;
		return ResultStatus::ok;
	}


	ResultStatus Close() override {
		open = false;
		return ResultStatus::ok;
	}


	bool IsOpen() const override {
		return open;
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		(void)host;
		return ResultStatus::notFound;
	}


	ResultStatus WriteByteArray(const uint8 *buffer, uint32 size) override {
		if (writeStatus != ResultStatus::ok) {
			return writeStatus;
		}

		if (writeSizes.size() >= writesAllowed) {
			return ResultStatus::writeError;
		}

		writeSizes.push_back(size);
		writePointers.push_back(buffer);
		writeTimeouts.push_back(ioTimeoutMs);
		written.append(reinterpret_cast<const char *>(buffer), size);
		return ResultStatus::ok;
	}


	void SetIoTimeout(uint32 val) override {
		SocketAdapter::SetIoTimeout(val);
		ioTimeoutMs = val;
	}


	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		readTimeouts.push_back(ioTimeoutMs);
		if (beforeRead) {
			beforeRead();
		}

		while (nextSlice < slices.size() && offsetInSlice >= slices[nextSlice].size()) {
			nextSlice++;
			offsetInSlice = 0;
		}

		if (nextSlice >= slices.size()) {
			return endStatus;
		}

		if (slices[nextSlice] == CloseMarker) {
			nextSlice++;
			offsetInSlice = 0;
			return ResultStatus::connectionClosed;
		}

		const std::string& slice = slices[nextSlice];
		uint32 available = static_cast<uint32>(slice.size() - offsetInSlice);
		uint32 count = (size < available) ? size : available;
		std::memcpy(buffer, slice.data() + offsetInSlice, count);
		offsetInSlice += count;
		return count;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


// A listener that hands out one scripted connection. The test fills the slices of its socket and sets pending.
class FakeListener : public SocketListenerAdapter {
public:
	FakeSocket socket;
	bool pending = false;


	Result<SocketAdapter *> Accept() override {
		if (!pending) {
			return ResultStatus::timeout;
		}

		pending = false;
		socket.Open("fake", 0U);
		return static_cast<SocketAdapter *>(&socket);
	}


	Result<uint16> GetLocalPort() override {
		return static_cast<uint16>(0U);
	}


	ResultStatus Close() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};
