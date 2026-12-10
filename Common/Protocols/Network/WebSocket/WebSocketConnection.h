#pragma once
#include <VHAL.h>
#include <Adapter/SocketAdapter.h>
#include <Protocols/Network/WebSocket/WebSocketFrame.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>


// The server side of an open WebSocket connection (RFC 6455 5) over an accepted SocketAdapter. Process() reads what is
// already available and handles it; its read never waits. The writes of a reply or a send wait up to writeTimeoutMs, the
// time the socket takes to accept the bytes. No heap is used: a message is handed to onMessage in pieces as they arrive, and
// a message over MaxMessageSize closes the connection with 1009 before its payload is read.
// Not thread-safe: one task drives Process() and the Send calls.
template <size_t MaxMessageSize>
class WebSocketConnection {
public:
	// One piece of a data message, in order. first is set on the first piece of the message, last on its final piece. text
	// tells whether the message is UTF-8 text (RFC 6455 5.6). The piece is valid only while the callback runs.
	Callback::Function<void(std::span<const uint8> piece, bool text, bool first, bool last)> onMessage;
	// Runs once when the connection ends, with the close code (RFC 6455 7.4): the peer's code, the code this side chose on
	// a protocol error, 1005 when the peer sent no code, or 1006 when the socket ended or the close handshake timed out.
	Callback::Function<void(uint16 code)> onClose;


private:
	enum class State : uint8 {
		open,
		closing,
		closed
	};


	// discard: after a protocol failure, the bytes are read and dropped until the peer's end of the stream or the close timeout.
	// The unread bytes must not be left in the socket when it closes, or the kernel resets the connection and the peer loses
	// the close frame (RFC 6455 7.1.1).
	enum class Stage : uint8 {
		header,
		payload,
		discard
	};


	static constexpr size_t kRxBufferSize = 256;
	static constexpr size_t kMaxControlPayload = WebSocketFrame::kMaxControlPayload;

	SocketAdapter& socket;
	Callback::Function<uint32()> clockMs;
	uint32 closeTimeoutMs;
	uint32 writeTimeoutMs;

	State state = State::open;
	Stage stage = Stage::header;
	uint16 closeCode = 0;
	uint32 closeStartMs = 0;
	// The code of a protocol failure, reported when the close ends without the peer's code. 0 when there is none.
	uint16 pendingCode = 0;
	WebSocketFrame::Reader reader{ true };
	uint64 frameRemaining = 0;
	std::array<uint8, kMaxControlPayload> controlPayload{};
	size_t controlLength = 0;

	WebSocketFrame::Opcode messageOpcode = WebSocketFrame::Opcode::continuation;
	uint64 messageLength = 0;
	bool messageStarted = false;
	WebSocketFrame::Utf8Checker utf8;

	std::array<uint8, kRxBufferSize> rxBuffer{};
	size_t rxPos = 0;
	size_t rxLength = 0;


public:
	// The socket must be open. clockMs is read for the close timeout only. closeTimeoutMsValue is how long a close started
	// here waits for the peer's close frame; writeTimeoutMsValue bounds each write.
	WebSocketConnection(
		SocketAdapter& socketRef,
		Callback::Function<uint32()> clockSource,
		uint32 closeTimeoutMsValue,
		uint32 writeTimeoutMsValue)
		: socket(socketRef)
		, clockMs(clockSource)
		, closeTimeoutMs(closeTimeoutMsValue)
		, writeTimeoutMs(writeTimeoutMsValue) {
	}


	WebSocketConnection(const WebSocketConnection&) = delete;
	WebSocketConnection& operator=(const WebSocketConnection&) = delete;


	~WebSocketConnection() {
		if (state != State::closed) {
			socket.Close();
		}
	}


	// Reads what is available, without waiting, and handles every complete frame in it. Returns ok when bytes were read,
	// timeout when none were available, and connectionClosed when the connection has ended (see GetCloseCode()). A close
	// that this side started ends with timeout once closeTimeoutMs passed without the peer's close frame.
	ResultStatus Process() {
		if (state == State::closed) {
			return ResultStatus::noConnection;
		}

		if (state == State::closing && Ticks::Elapsed(clockMs(), closeStartMs, closeTimeoutMs)) {
			Finish(AbandonCode());
			return ResultStatus::timeout;
		}

		socket.SetIoTimeout(0);
		Result<uint32> result = socket.ReadByteArray(rxBuffer.data(), static_cast<uint32>(rxBuffer.size()));
		if (result.IsErr()) {
			if (result.Error() == ResultStatus::timeout) {
				return ResultStatus::timeout;
			}

			Finish(AbandonCode());
			return ResultStatus::connectionClosed;
		}

		rxPos = 0;
		rxLength = result.Value();
		Consume();
		return (state == State::closed) ? ResultStatus::connectionClosed : ResultStatus::ok;
	}


	// Sends a text message. The text must be valid UTF-8 (invalidParameter otherwise). busy means the socket did not take the
	// frame now; nothing was sent and the connection stays open.
	ResultStatus SendText(std::string_view text) {
		if (state != State::open) {
			return ResultStatus::noConnection;
		}

		if (!WebSocketFrame::IsValidUtf8(text)) {
			return ResultStatus::invalidParameter;
		}

		return SendFrame(WebSocketFrame::Opcode::text, true, reinterpret_cast<const uint8*>(text.data()), text.size());
	}


	ResultStatus SendBinary(std::span<const uint8> data) {
		if (state != State::open) {
			return ResultStatus::noConnection;
		}

		return SendFrame(WebSocketFrame::Opcode::binary, true, data.data(), data.size());
	}


	// Sends a ping with at most 125 bytes. The peer answers with a pong, which Process() ignores.
	ResultStatus SendPing(std::span<const uint8> payload) {
		if (state != State::open) {
			return ResultStatus::noConnection;
		}

		if (payload.size() > kMaxControlPayload) {
			return ResultStatus::invalidParameter;
		}

		return SendFrame(WebSocketFrame::Opcode::ping, true, payload.data(), payload.size());
	}


	// Starts the close handshake with code (RFC 6455 7.4). The reply to the peer's close frame comes from Process(), which
	// then closes the socket. A close already under way returns ok.
	ResultStatus Close(uint16 code = 1000) {
		if (state == State::closed || state == State::closing) {
			return ResultStatus::ok;
		}

		if (!WebSocketFrame::IsSendableCloseCode(code)) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 2> payload{};
		ByteConverter::Put<uint16, ByteOrder::big>(payload, 0, code);
		ResultStatus status = SendFrame(WebSocketFrame::Opcode::close, true, payload.data(), payload.size());
		if (status == ResultStatus::ok) {
			state = State::closing;
			closeStartMs = clockMs();
		}

		return status;
	}


	bool IsOpen() const {
		return state == State::open;
	}


	// 0 until the connection ends. Afterwards the close code, see onClose.
	uint16 GetCloseCode() const {
		return closeCode;
	}


private:
	// Handles the bytes Process() read. Stops when the bytes run out or the connection ends.
	void Consume() {
		while (rxPos < rxLength && state != State::closed) {
			if (stage == Stage::discard) {
				rxPos = rxLength;
			} else if (stage == Stage::header) {
				WebSocketFrame::Reader::Status status = WebSocketFrame::Reader::Status::incomplete;
				rxPos += reader.Feed(std::span<const uint8>(rxBuffer.data() + rxPos, rxLength - rxPos), status);
				if (status == WebSocketFrame::Reader::Status::protocolError) {
					Fail(1002);
				} else if (status == WebSocketFrame::Reader::Status::complete) {
					BeginFrame();
				}
			} else {
				ParsePayload();
			}
		}
	}


	void BeginFrame() {
		const WebSocketFrame::Header& frame = reader.GetHeader();
		frameRemaining = frame.payloadLength;
		controlLength = 0;
		bool control = WebSocketFrame::IsControl(frame.opcode);

		if (!control) {
			if (frame.opcode != WebSocketFrame::Opcode::continuation) {
				messageOpcode = frame.opcode;
				messageLength = 0;
				messageStarted = false;
				utf8 = WebSocketFrame::Utf8Checker();
			}

			if (messageLength + frame.payloadLength > MaxMessageSize) {
				Fail(1009);
				return;
			}
		}

		stage = Stage::payload;
		if (frameRemaining == 0) {
			if (!control) {
				DeliverPiece(std::span<const uint8>(), true);
			}

			FinishFrame();
		}
	}


	void ParsePayload() {
		const WebSocketFrame::Header& frame = reader.GetHeader();
		size_t available = rxLength - rxPos;
		size_t count = (frameRemaining < available) ? static_cast<size_t>(frameRemaining) : available;
		uint8* data = rxBuffer.data() + rxPos;

		// Client frames are masked (RFC 6455 5.3). The offset is the position of data in the payload, so a frame split across
		// reads is unmasked in order.
		uint64 offset = frame.payloadLength - frameRemaining;
		WebSocketFrame::ApplyMask(std::span<uint8>(data, count), frame.mask, offset);
		rxPos += count;
		frameRemaining -= count;
		bool lastOfFrame = frameRemaining == 0;

		if (WebSocketFrame::IsControl(frame.opcode)) {
			std::memcpy(controlPayload.data() + controlLength, data, count);
			controlLength += count;
		} else {
			DeliverPiece(std::span<const uint8>(data, count), lastOfFrame);
			if (stage != Stage::payload) {
				return;
			}
		}

		if (lastOfFrame) {
			FinishFrame();
		}
	}


	// Hands one piece of a data message to onMessage. Text is checked first, so invalid bytes are never delivered (1007).
	void DeliverPiece(std::span<const uint8> piece, bool lastOfFrame) {
		// Once the close has started, a message is not handed on.
		if (state != State::open) {
			return;
		}

		bool text = messageOpcode == WebSocketFrame::Opcode::text;
		bool lastOfMessage = lastOfFrame && reader.GetHeader().fin;
		if (text) {
			for (uint8 byte : piece) {
				if (!utf8.Feed(byte)) {
					Fail(1007);
					return;
				}
			}

			if (lastOfMessage && !utf8.Complete()) {
				Fail(1007);
				return;
			}
		}

		messageLength += piece.size();
		if (onMessage) {
			onMessage(piece, text, !messageStarted, lastOfMessage);
		}

		messageStarted = true;
	}


	void FinishFrame() {
		stage = Stage::header;
		if (WebSocketFrame::IsControl(reader.GetHeader().opcode)) {
			HandleControl();
		}
	}


	void HandleControl() {
		WebSocketFrame::Opcode opcode = reader.GetHeader().opcode;
		if (opcode == WebSocketFrame::Opcode::ping) {
			// The pong carries the ping's payload unchanged (RFC 6455 5.5.3). No pong is sent once the close has started.
			if (state == State::open) {
				SendFrame(WebSocketFrame::Opcode::pong, true, controlPayload.data(), controlLength);
			}
		} else if (opcode == WebSocketFrame::Opcode::close) {
			HandleClose();
		}
	}


	// RFC 6455 5.5.1 and 7.1: a close payload is either empty or a status code and a UTF-8 reason. The code is echoed, then the
	// socket closes. A close this side started is already answered, so the peer's code is only recorded.
	void HandleClose() {
		uint16 code = 1005;
		if (controlLength == 1) {
			FailClose(1002);
			return;
		}

		if (controlLength >= 2) {
			code = ByteConverter::Get<uint16, ByteOrder::big>(controlPayload, 0);
			if (!WebSocketFrame::IsSendableCloseCode(code)) {
				FailClose(1002);
				return;
			}

			std::string_view reason(reinterpret_cast<const char*>(controlPayload.data() + 2), controlLength - 2);
			if (!WebSocketFrame::IsValidUtf8(reason)) {
				FailClose(1007);
				return;
			}
		}

		if (state == State::open) {
			std::array<uint8, 2> echo{};
			ByteConverter::Put<uint16, ByteOrder::big>(echo, 0, code);
			size_t echoLength = (code == 1005) ? 0 : 2;
			SendFrame(WebSocketFrame::Opcode::close, true, echo.data(), echoLength);
		}

		Finish(code);
	}


	// The code that ends a close which the peer does not complete: the failure's code, or 1006 (RFC 6455 7.1.5).
	uint16 AbandonCode() const {
		return (pendingCode != 0) ? pendingCode : 1006;
	}


	// A protocol failure (RFC 6455 7.1.7): the close frame with code is sent, then the bytes are discarded until the peer ends
	// the stream or the close times out. The connection ends with code.
	void Fail(uint16 code) {
		if (state == State::closed) {
			return;
		}

		if (state == State::open) {
			std::array<uint8, 2> payload{};
			ByteConverter::Put<uint16, ByteOrder::big>(payload, 0, code);
			ResultStatus status = SendFrame(WebSocketFrame::Opcode::close, true, payload.data(), payload.size());
			if (status != ResultStatus::ok) {
				Finish(code);
				return;
			}

			state = State::closing;
			closeStartMs = clockMs();
		}

		if (pendingCode == 0) {
			pendingCode = code;
		}

		stage = Stage::discard;
	}


	// A failure found in the peer's close frame: the close is answered with code, and the connection ends at once, because the
	// peer has already closed its side of the handshake.
	void FailClose(uint16 code) {
		if (state == State::open) {
			std::array<uint8, 2> payload{};
			ByteConverter::Put<uint16, ByteOrder::big>(payload, 0, code);
			SendFrame(WebSocketFrame::Opcode::close, true, payload.data(), payload.size());
		}

		Finish(code);
	}


	// Server frames are never masked (RFC 6455 5.1). A write that did not complete ends the connection, because part of a frame
	// may have left. busy means the socket took none of the frame, so the connection stays open.
	ResultStatus SendFrame(WebSocketFrame::Opcode opcode, bool fin, const uint8* payload, size_t length) {
		WebSocketFrame::Header header;
		header.fin = fin;
		header.opcode = opcode;
		header.payloadLength = length;

		std::array<uint8, WebSocketFrame::kMaxHeaderSize> headerBytes{};
		size_t headerLength = WebSocketFrame::EncodeHeader(std::span<uint8>(headerBytes), header);

		socket.SetIoTimeout(writeTimeoutMs);
		ResultStatus status = socket.WriteByteArray(headerBytes.data(), static_cast<uint32>(headerLength));
		if (status != ResultStatus::ok) {
			if (status != ResultStatus::busy) {
				Finish(1006);
			}

			return status;
		}

		if (length > 0) {
			status = socket.WriteByteArray(payload, static_cast<uint32>(length));
			if (status != ResultStatus::ok) {
				Finish(1006);
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Ends the connection once: closes the socket and reports onClose.
	void Finish(uint16 code) {
		if (state == State::closed) {
			return;
		}

		state = State::closed;
		closeCode = code;
		socket.Close();
		if (onClose) {
			onClose(code);
		}
	}
};
