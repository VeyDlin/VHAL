#pragma once
#include <Board.h>
#include <UsbNetwork/Network/NetworkStack.h>
#include <Adapter/SocketAdapter.h>
#include <OS/Thread.h>
#include <Utilities/DataTypes.h>
#include <array>


namespace DemoUsbNetwork {
	// The stream services of RFC 862 (echo, port 7), RFC 863 (discard, port 9) and RFC 864 (characters, port 19). Each one is a thread with a
	// listener of its own and one connection at a time, so a peer that stops reading holds only its own service: a write with no room for the
	// I/O timeout closes that connection, and the service takes the next one. The other services and the HTTP server do not wait for it.
	//
	// A connection ends when the peer closes it, when it resets it, or when a write times out. The read of an idle connection is not an end:
	// a read that times out only goes on waiting.
	enum class StreamKind : uint8 {
		echo,
		discard,
		characters
	};


	class StreamService : public OS::ThreadStatic<OS::StackWords(Board::StreamStackWords)> {
	public:
		StreamService(StreamKind given, uint16 servicePort, Runner& runner);
		StreamService(const StreamService&) = delete;
		StreamService& operator=(const StreamService&) = delete;


		void Execute() override;


	private:
		// Serves one connection until it ends. Returns when the connection is over.
		void Serve(SocketAdapter& peer);
		// One step of a connection: true to go on, false when the connection is over.
		bool EchoStep(SocketAdapter& peer);
		bool DiscardStep(SocketAdapter& peer);
		bool CharactersStep(SocketAdapter& peer);


	private:
		StreamKind kind;
		uint16 port;
		StreamListener listener;
		// The buffer of a read or a write, one per service object, so the thread's stack stays small.
		std::array<uint8, Board::StreamBufferBytes> buffer{};
		// The offset of the first character of the next line in the printable ring of RFC 864.
		uint32 nextCharacter = 0U;
	};
}
