// The server side of an open connection, over a scripted socket: masked client frames in, unmasked server frames out. Covers
// fragmentation, UTF-8 across fragments, pings, the close handshake with its timeout, every refusal (1002, 1007, 1009), the
// sends, and the busy and failed writes. The frames are written out by hand from RFC 6455 5.2 and 5.7.
#include "ScriptedSocket.h"
#include <VhalCheck.h>
#include <Protocols/Network/WebSocket/WebSocketConnection.h>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>


namespace {


using Bytes = std::vector<uint8>;


// The mask of every client frame here: the key of RFC 6455 5.7.
static const std::array<uint8, 4> kMask = { 0x37, 0xFA, 0x21, 0x3D };


// A frame with the given header and payload. A masked frame (a client frame) carries kMask and masks the payload with it.
static Bytes Frame(bool fin, uint8 opcode, const Bytes& payload, bool masked) {
	Bytes out;
	out.push_back(static_cast<uint8>((fin ? 0x80 : 0x00) | opcode));
	uint8 maskBit = masked ? 0x80 : 0x00;
	size_t length = payload.size();
	if (length < 126) {
		out.push_back(static_cast<uint8>(maskBit | length));
	} else if (length <= 0xFFFF) {
		out.push_back(static_cast<uint8>(maskBit | 126));
		out.push_back(static_cast<uint8>(length >> 8));
		out.push_back(static_cast<uint8>(length));
	} else {
		out.push_back(static_cast<uint8>(maskBit | 127));
		for (int shift = 56; shift >= 0; shift -= 8) {
			out.push_back(static_cast<uint8>(static_cast<uint64>(length) >> shift));
		}
	}

	if (masked) {
		out.insert(out.end(), kMask.begin(), kMask.end());
	}

	for (size_t i = 0; i < payload.size(); i++) {
		out.push_back(masked ? static_cast<uint8>(payload[i] ^ kMask[i & 3]) : payload[i]);
	}

	return out;
}


static Bytes ClientFrame(bool fin, uint8 opcode, const Bytes& payload) {
	return Frame(fin, opcode, payload, true);
}


static Bytes ServerFrame(bool fin, uint8 opcode, const Bytes& payload) {
	return Frame(fin, opcode, payload, false);
}


static Bytes Text(std::string_view text) {
	return Bytes(text.begin(), text.end());
}


// The close payload of a status code (RFC 6455 5.5.1), written out with its own shifts.
static Bytes CodeBytes(uint16 code) {
	return { static_cast<uint8>(code >> 8), static_cast<uint8>(code) };
}


struct Piece {
	Bytes bytes;
	bool text = false;
	bool first = false;
	bool last = false;
};


// The connection under test, its socket, and what it reported.
template <typename SocketType>
struct Harness {
	SocketType socket;
	std::vector<Piece> pieces;
	std::vector<uint16> closes;
	WebSocketConnection<64> connection;


	Harness() : connection(socket, Clock(), 5000, 1000) {
		// The socket stands for an accepted connection, which is open.
		socket.Open("peer.test", 50000);
		connection.onMessage = [this](std::span<const uint8> piece, bool text, bool first, bool last) {
			Piece record;
			record.bytes.assign(piece.begin(), piece.end());
			record.text = text;
			record.first = first;
			record.last = last;
			pieces.push_back(record);
		};
		connection.onClose = [this](uint16 code) {
			closes.push_back(code);
		};
	}


	Harness(const Harness&) = delete;
	Harness& operator=(const Harness&) = delete;


	// The clock of the connection is the simulated clock of the socket.
	Callback::Function<uint32()> Clock() {
		return [this]() {
			return socket.nowMs;
		};
	}


	// Calls Process until it has nothing more to read, or the connection ends.
	ResultStatus Drain() {
		ResultStatus status = ResultStatus::ok;
		for (int call = 0; call < 200; call++) {
			status = connection.Process();
			if (status == ResultStatus::timeout || status == ResultStatus::connectionClosed || status == ResultStatus::noConnection) {
				break;
			}
		}

		return status;
	}


	void Feed(const Bytes& bytes) {
		socket.Queue(bytes);
	}


	// The peer ends its side of the stream. After a failure the connection waits for this, then closes.
	void EndStream() {
		socket.script.push_back(ScriptedSocket::Step{ Bytes(), ResultStatus::connectionClosed });
		connection.Process();
	}
};


// ---------------------------------------------------------------------------------------------------------------------
// Messages in

static void DeliversATextMessageInOneFrame() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x1, Text("Hello")));
	VHAL_CHECK(h.Drain() == ResultStatus::timeout);
	VHAL_CHECK_EQ(h.pieces.size(), 1);
	if (h.pieces.size() == 1) {
		VHAL_CHECK(h.pieces[0].bytes == Text("Hello"));
		VHAL_CHECK(h.pieces[0].text);
		VHAL_CHECK(h.pieces[0].first);
		VHAL_CHECK(h.pieces[0].last);
	}
}


// A message in three fragments: the pieces come in order with first and last set on the right ones.
static void DeliversAFragmentedBinaryMessageInPieces() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(false, 0x2, Text("ab")));
	h.Feed(ClientFrame(false, 0x0, Text("cd")));
	h.Feed(ClientFrame(true, 0x0, Text("ef")));
	h.Drain();
	VHAL_CHECK_EQ(h.pieces.size(), 3);
	if (h.pieces.size() == 3) {
		VHAL_CHECK(h.pieces[0].bytes == Text("ab") && !h.pieces[0].text && h.pieces[0].first && !h.pieces[0].last);
		VHAL_CHECK(h.pieces[1].bytes == Text("cd") && !h.pieces[1].text && !h.pieces[1].first && !h.pieces[1].last);
		VHAL_CHECK(h.pieces[2].bytes == Text("ef") && !h.pieces[2].text && !h.pieces[2].first && h.pieces[2].last);
	}
	VHAL_CHECK(h.closes.empty());
}


// An empty message is one empty piece that is both first and last.
static void DeliversAnEmptyMessageAsOneEmptyPiece() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x2, Bytes()));
	h.Drain();
	VHAL_CHECK_EQ(h.pieces.size(), 1);
	if (h.pieces.size() == 1) {
		VHAL_CHECK(h.pieces[0].bytes.empty());
		VHAL_CHECK(h.pieces[0].first && h.pieces[0].last);
	}
}


// The frame arrives one byte per read: the header and the mask are assembled across reads, and the payload is unmasked in order.
static void ReassemblesAFrameSplitAcrossReads() {
	Harness<ScriptedSocket> h;
	Bytes frame = ClientFrame(true, 0x1, Text("Hi"));
	for (uint8 byte : frame) {
		h.Feed(Bytes{ byte });
	}

	h.Drain();

	// A piece is handed on with each read, so the bytes arrive in pieces; their concatenation is the message.
	Bytes joined;
	for (const Piece& piece : h.pieces) {
		joined.insert(joined.end(), piece.bytes.begin(), piece.bytes.end());
	}

	VHAL_CHECK(joined == Text("Hi"));
	VHAL_CHECK(!h.pieces.empty() && h.pieces.back().last);
	VHAL_CHECK(!h.pieces.empty() && h.pieces.front().first);
}


// RFC 6455 5.7: the masked "Hello" frame of the RFC's example.
static void UnmasksThePayloadOfTheRfcExample() {
	Harness<ScriptedSocket> h;
	h.Feed(Bytes{ 0x81, 0x85, 0x37, 0xFA, 0x21, 0x3D, 0x7F, 0x9F, 0x4D, 0x51, 0x58 });
	h.Drain();
	VHAL_CHECK_EQ(h.pieces.size(), 1);
	if (h.pieces.size() == 1) {
		VHAL_CHECK(h.pieces[0].bytes == Text("Hello"));
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Control frames

static void AnswersAPingWithItsPayloadInAPong() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x9, Text("xy")));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0xA, Text("xy")));
	VHAL_CHECK(h.pieces.empty());
	VHAL_CHECK(h.connection.IsOpen());
}


static void AnswersAnEmptyPingWithAnEmptyPong() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x9, Bytes()));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0xA, Bytes()));
}


// The peer's close with a code is echoed with the same code, then the socket closes.
static void EchoesThePeersCloseCodeAndCloses() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x8, CodeBytes(1000)));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1000)));
	VHAL_CHECK_EQ(h.closes.size(), 1);
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1000);
	VHAL_CHECK(!h.connection.IsOpen());
	VHAL_CHECK_EQ(h.socket.closeCount, 1);
}


// A close without a code is answered without one, and the connection reports 1005.
static void AnswersACloseWithoutACodeWithoutOne() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x8, Bytes()));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, Bytes()));
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1005);
}


// This side starts the close: the code is sent, the connection waits for the peer's close, and then it closes.
static void ServerCloseWaitsForThePeersClose() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.Close(1001) == ResultStatus::ok);
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1001)));
	VHAL_CHECK(!h.connection.IsOpen());
	VHAL_CHECK(h.Drain() == ResultStatus::timeout);
	VHAL_CHECK(h.closes.empty());

	h.Feed(ClientFrame(true, 0x8, CodeBytes(1000)));
	h.Drain();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1000);
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1001)));
}


// The peer never answers: after closeTimeoutMs the socket closes and the connection reports 1006.
static void ServerCloseTimesOut() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.Close(1001) == ResultStatus::ok);
	h.socket.nowMs += 5000;
	VHAL_CHECK(h.connection.Process() == ResultStatus::timeout);
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1006);
	VHAL_CHECK_EQ(h.socket.closeCount, 1);
	VHAL_CHECK(h.connection.Process() == ResultStatus::noConnection);
}


// A close with an invalid code (1005 is never sent, RFC 6455 7.4.1) is refused as a protocol error.
static void RefusesACloseWithAnUnsendableCode() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.Close(1005) == ResultStatus::invalidParameter);
	VHAL_CHECK(h.socket.written.empty());
}


static void RefusesAOneByteClosePayload() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x8, Bytes{ 0x03 }));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1002)));
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1002);
}


// ---------------------------------------------------------------------------------------------------------------------
// Refusals

// RFC 6455 5.1: a server must close a connection whose client frames are not masked, with 1002.
static void RefusesAnUnmaskedClientFrame() {
	Harness<ScriptedSocket> h;
	h.Feed(Frame(true, 0x1, Text("hi"), false));
	h.Drain();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1002)));
	VHAL_CHECK(h.closes.empty());
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1002);
	VHAL_CHECK(h.pieces.empty());
	VHAL_CHECK_EQ(h.socket.closeCount, 1);
}


// RFC 6455 5.5: a control frame carries at most 125 bytes and is never fragmented.
static void RefusesAControlFrameOver125BytesAndAFragmentedOne() {
	Harness<ScriptedSocket> over;
	over.Feed(ClientFrame(true, 0x9, Bytes(126, 0x41)));
	over.Drain();
	over.EndStream();
	VHAL_CHECK(over.closes.size() == 1 && over.closes[0] == 1002);

	Harness<ScriptedSocket> fragmented;
	fragmented.Feed(ClientFrame(false, 0x9, Text("ab")));
	fragmented.Drain();
	fragmented.EndStream();
	VHAL_CHECK(fragmented.closes.size() == 1 && fragmented.closes[0] == 1002);
}


// RFC 6455 8.1: text is UTF-8. An invalid byte is refused with 1007 before it is delivered.
static void RefusesInvalidUtf8WithoutDeliveringIt() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x1, Bytes{ 'a', 0xFF }));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x8, CodeBytes(1007)));
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1007);
	VHAL_CHECK(h.pieces.empty());
}


// A multi-byte character split between two fragments is accepted when it is valid.
static void AcceptsUtf8SplitAcrossFragments() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(false, 0x1, Bytes{ 0xC3 }));
	h.Feed(ClientFrame(true, 0x0, Bytes{ 0xA9 }));
	h.Drain();
	VHAL_CHECK_EQ(h.pieces.size(), 2);
	VHAL_CHECK(h.closes.empty());
}


static void RefusesUtf8ThatBreaksAcrossFragments() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(false, 0x1, Bytes{ 0xE2, 0x82 }));
	h.Feed(ClientFrame(true, 0x0, Bytes{ 0x41 }));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1007);
}


// A text message that ends inside a character is invalid when its last frame is final.
static void RefusesATextMessageThatEndsInsideACharacter() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x1, Bytes{ 0xE2, 0x82 }));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1007);
}


// A single frame that declares more than MaxMessageSize (64 here) closes with 1009 before its payload is read.
static void RefusesASingleFrameOverTheBoundWith1009() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x2, Bytes(65, 0x00)));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1009);
	VHAL_CHECK(h.pieces.empty());
}


// Fragments add up: 40 bytes are delivered, then the next frame would take the message to 70 bytes, over the bound.
static void RefusesFragmentsThatAddUpOverTheBoundWith1009() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(false, 0x2, Bytes(40, 0x00)));
	h.Feed(ClientFrame(true, 0x0, Bytes(30, 0x00)));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1009);
	VHAL_CHECK_EQ(h.pieces.size(), 1);
}


// A continuation with no message open is a protocol error (RFC 6455 5.4).
static void RefusesAContinuationWithNoMessageOpen() {
	Harness<ScriptedSocket> h;
	h.Feed(ClientFrame(true, 0x0, Text("x")));
	h.Drain();
	h.EndStream();
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1002);
}


// ---------------------------------------------------------------------------------------------------------------------
// Sends

static void SendsTextAndBinaryUnmasked() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.SendText("h\xC3\xA9llo") == ResultStatus::ok);
	VHAL_CHECK(h.connection.SendBinary(std::span<const uint8>(Bytes{ 1, 2, 3 })) == ResultStatus::ok);
	Bytes expected = ServerFrame(true, 0x1, Bytes{ 'h', 0xC3, 0xA9, 'l', 'l', 'o' });
	Bytes binary = ServerFrame(true, 0x2, Bytes{ 1, 2, 3 });
	expected.insert(expected.end(), binary.begin(), binary.end());
	VHAL_CHECK(h.socket.written == expected);
}


// A longer payload uses the 16-bit length, which is the server's frame as RFC 6455 5.2 gives it.
static void SendsALongerPayloadWithASixteenBitLength() {
	Harness<ScriptedSocket> h;
	Bytes payload(300, 0x5A);
	VHAL_CHECK(h.connection.SendBinary(std::span<const uint8>(payload)) == ResultStatus::ok);
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x2, payload));
}


static void RefusesSendsThatAreNotValid() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.SendText("\xFF") == ResultStatus::invalidParameter);
	Bytes tooLong(126, 0x00);
	VHAL_CHECK(h.connection.SendPing(std::span<const uint8>(tooLong)) == ResultStatus::invalidParameter);
	VHAL_CHECK(h.socket.written.empty());
}


static void SendsPingsWithTheirPayload() {
	Harness<ScriptedSocket> h;
	Bytes payload = Text("ping");
	VHAL_CHECK(h.connection.SendPing(std::span<const uint8>(payload)) == ResultStatus::ok);
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x9, payload));
}


// A socket that takes none of the bytes now answers busy; the frame is not sent and the connection stays open.
class BusySocket : public ScriptedSocket {
public:
	bool busy = false;


	ResultStatus WriteByteArray(const uint8* buffer, uint32 size) override {
		if (busy) {
			return ResultStatus::busy;
		}

		return ScriptedSocket::WriteByteArray(buffer, size);
	}
};


static void ReportsBusyWhenTheSocketCannotTakeTheFrame() {
	Harness<BusySocket> h;
	h.socket.busy = true;
	VHAL_CHECK(h.connection.SendText("later") == ResultStatus::busy);
	VHAL_CHECK(h.socket.written.empty());
	VHAL_CHECK(h.connection.IsOpen());

	h.socket.busy = false;
	VHAL_CHECK(h.connection.SendText("later") == ResultStatus::ok);
	VHAL_CHECK(h.socket.written == ServerFrame(true, 0x1, Text("later")));
}


// A write that fails may have sent part of a frame, so the connection ends with 1006.
static void AFailedWriteEndsTheConnectionWith1006() {
	Harness<ScriptedSocket> h;
	h.socket.failWriteCall = 1;
	VHAL_CHECK(h.connection.SendText("x") == ResultStatus::writeError);
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1006);
	VHAL_CHECK(!h.connection.IsOpen());
}


// The peer's socket ends without a close frame: the connection reports 1006.
static void AnEndedSocketIsReportedAs1006() {
	Harness<ScriptedSocket> h;
	h.socket.script.push_back(ScriptedSocket::Step{ Bytes(), ResultStatus::connectionClosed });
	VHAL_CHECK(h.connection.Process() == ResultStatus::connectionClosed);
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1006);
}


// After a failure the peer may never end the stream: the close times out and ends with the failure's code.
static void FailureTimesOutWithItsCode() {
	Harness<ScriptedSocket> h;
	h.Feed(Frame(true, 0x1, Text("hi"), false));
	h.Drain();
	VHAL_CHECK(h.closes.empty());
	h.socket.nowMs += 5000;
	VHAL_CHECK(h.connection.Process() == ResultStatus::timeout);
	VHAL_CHECK(h.closes.size() == 1 && h.closes[0] == 1002);
	VHAL_CHECK_EQ(h.socket.closeCount, 1);
}


static void ProcessWithNothingToReadReturnsTimeout() {
	Harness<ScriptedSocket> h;
	VHAL_CHECK(h.connection.Process() == ResultStatus::timeout);
	VHAL_CHECK(h.connection.IsOpen());
	VHAL_CHECK(h.socket.readTimeouts.size() == 1 && h.socket.readTimeouts[0] == 0);
}


}  // namespace


int main() {
	DeliversATextMessageInOneFrame();
	DeliversAFragmentedBinaryMessageInPieces();
	DeliversAnEmptyMessageAsOneEmptyPiece();
	ReassemblesAFrameSplitAcrossReads();
	UnmasksThePayloadOfTheRfcExample();
	AnswersAPingWithItsPayloadInAPong();
	AnswersAnEmptyPingWithAnEmptyPong();
	EchoesThePeersCloseCodeAndCloses();
	AnswersACloseWithoutACodeWithoutOne();
	ServerCloseWaitsForThePeersClose();
	ServerCloseTimesOut();
	RefusesACloseWithAnUnsendableCode();
	RefusesAOneByteClosePayload();
	RefusesAnUnmaskedClientFrame();
	RefusesAControlFrameOver125BytesAndAFragmentedOne();
	RefusesInvalidUtf8WithoutDeliveringIt();
	AcceptsUtf8SplitAcrossFragments();
	RefusesUtf8ThatBreaksAcrossFragments();
	RefusesATextMessageThatEndsInsideACharacter();
	RefusesASingleFrameOverTheBoundWith1009();
	RefusesFragmentsThatAddUpOverTheBoundWith1009();
	RefusesAContinuationWithNoMessageOpen();
	SendsTextAndBinaryUnmasked();
	SendsALongerPayloadWithASixteenBitLength();
	RefusesSendsThatAreNotValid();
	SendsPingsWithTheirPayload();
	ReportsBusyWhenTheSocketCannotTakeTheFrame();
	AFailedWriteEndsTheConnectionWith1006();
	AnEndedSocketIsReportedAs1006();
	FailureTimesOutWithItsCode();
	ProcessWithNothingToReadReturnsTimeout();
	return VhalCheck::Finish("TestConnection");
}
