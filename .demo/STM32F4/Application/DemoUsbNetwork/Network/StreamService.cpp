#include <DemoUsbNetwork/Network/StreamService.h>
#include <OS/Rtos.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <chrono>
#include <cstddef>


using namespace std::chrono_literals;


namespace DemoUsbNetwork {
namespace {
	// The I/O timeout of a connection: a write that finds no room for this long ends the connection, and a read waits this long per call.
	constexpr uint32 StreamIoTimeoutMs = 2000U;
	// The longest wait of Accept(), so the thread checks its listener at this interval when no peer comes.
	constexpr uint32 StreamAcceptTimeoutMs = 1000U;
	constexpr std::chrono::milliseconds RetryInterval = 200ms;
	// RFC 864: a line is 72 characters of the printable ring and a CR LF. The characters of the ring are the 95 printable ASCII codes.
	constexpr uint32 CharactersPerLine = 72U;
	constexpr uint32 PrintableCount = 95U;
	constexpr uint32 FirstPrintable = 32U;
	constexpr std::size_t LineBytes = CharactersPerLine + 2U;
}


StreamService::StreamService(StreamKind given, uint16 servicePort, Runner& runner)
	: kind(given), port(servicePort), listener(runner) {
}


// Opens the listener, retrying while it cannot bind (the link is not up yet), then serves one connection after another for the life of the
// program. The peer's connection is closed by the service when the connection ends, so the pooled connection is free for the next one.
void StreamService::Execute() {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = port;
	parameters.backlog = 1U;
	while (listener.SetParameters(parameters) != ResultStatus::ok) {
		OS::Rtos::Sleep(RetryInterval);
	}
	listener.SetAcceptTimeout(StreamAcceptTimeoutMs);

	for (;;) {
		Result<SocketAdapter*> accepted = listener.Accept();
		if (accepted.IsErr()) {
			if (accepted.Error() != ResultStatus::timeout) {
				OS::Rtos::Sleep(RetryInterval);
			}
			continue;
		}

		SocketAdapter* peer = accepted.Value();
		peer->SetIoTimeout(StreamIoTimeoutMs);
		Serve(*peer);
		static_cast<void>(peer->Close());
	}
}


void StreamService::Serve(SocketAdapter& peer) {
	while (true) {
		bool goOn = false;
		switch (kind) {
			case StreamKind::echo:
				goOn = EchoStep(peer);
				break;

			case StreamKind::discard:
				goOn = DiscardStep(peer);
				break;

			case StreamKind::characters:
				goOn = CharactersStep(peer);
				break;
		}

		if (!goOn) {
			return;
		}
	}
}


// Reads what the peer sent and writes it back. A read that times out goes on; any other read result, a closed or reset connection included,
// ends the connection.
bool StreamService::EchoStep(SocketAdapter& peer) {
	Result<uint32> received = peer.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	if (received.IsErr()) {
		return received.Error() == ResultStatus::timeout;
	}

	return peer.WriteByteArray(buffer.data(), received.Value()) == ResultStatus::ok;
}


bool StreamService::DiscardStep(SocketAdapter& peer) {
	Result<uint32> received = peer.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	if (received.IsErr()) {
		return received.Error() == ResultStatus::timeout;
	}

	return true;
}


// Writes whole lines of the ring, as many as fit in the buffer, and goes on until a write fails. The ring moves one character per line, so
// the lines differ and a reader sees the whole set.
bool StreamService::CharactersStep(SocketAdapter& peer) {
	std::size_t lines = buffer.size() / LineBytes;
	for (std::size_t line = 0U; line < lines; line++) {
		for (uint32 index = 0U; index < CharactersPerLine; index++) {
			uint32 ringIndex = (nextCharacter + index) % PrintableCount;
			buffer[line * LineBytes + index] = static_cast<uint8>(FirstPrintable + ringIndex);
		}

		buffer[line * LineBytes + CharactersPerLine] = '\r';
		buffer[line * LineBytes + CharactersPerLine + 1U] = '\n';
		nextCharacter = (nextCharacter + 1U) % PrintableCount;
	}

	return peer.WriteByteArray(buffer.data(), static_cast<uint32>(lines * LineBytes)) == ResultStatus::ok;
}
}
