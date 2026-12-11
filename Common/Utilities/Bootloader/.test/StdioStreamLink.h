#pragma once
#include <Protocols/VUB/LinkTraits.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif


// Simulator stream link for the VUB stack: the COBS frames of the chain as a plain byte stream over stdin and stdout, with no packet
// framing of its own. A reader thread moves stdin into a queue, which the program drains into the stack on its main thread.
class StdioStreamLink {
public:
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(128).HalfDuplex().Starts(VUB::Initiator::Either);


	StdioStreamLink() {
#ifdef _WIN32
		_setmode(_fileno(stdin), _O_BINARY);
		_setmode(_fileno(stdout), _O_BINARY);
#endif
	}


	// Starts the reader. The thread is never joined: the simulator leaves the process with std::_Exit().
	void Start() {
		readerThread = std::thread([this]() -> void {
			this->ReadLoop();
		});
		readerThread.detach();
	}


	// Writes all the bytes to stdout and flushes, so a frame leaves whole. The stack retries a write that takes fewer bytes.
	Result<std::size_t> Write(std::span<const uint8> bytes) {
		std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), stdout);
		if (written != bytes.size()) {
			return std::size_t{0};
		}

		if (std::fflush(stdout) != 0) {
			return std::size_t{0};
		}

		return written;
	}


	// Hands every byte received so far to the sink, in order: sink.Feed(byte) for each.
	template<typename Sink>
	void DrainInto(Sink& sink) {
		while (true) {
			std::vector<uint8> bytes;

			{
				std::lock_guard<std::mutex> lock(queueMutex);

				if (receivedBytes.empty()) {
					return;
				}

				bytes.assign(receivedBytes.begin(), receivedBytes.end());
				receivedBytes.clear();
			}

			for (uint8 byte : bytes) {
				sink.Feed(byte);
			}
		}
	}


	// True once stdin reached its end of file and every byte has been drained.
	bool IsInputFinished() {
		std::lock_guard<std::mutex> lock(queueMutex);
		return inputClosed.load() && receivedBytes.empty();
	}


private:
	std::mutex queueMutex;
	std::deque<uint8> receivedBytes;
	std::atomic<bool> inputClosed{false};
	std::thread readerThread;


	void ReadLoop() {
		while (true) {
			uint8 byte = 0;

			if (std::fread(&byte, 1, 1, stdin) != 1) {
				break;
			}

			std::lock_guard<std::mutex> lock(queueMutex);
			receivedBytes.push_back(byte);
		}

		inputClosed.store(true);
	}
};
