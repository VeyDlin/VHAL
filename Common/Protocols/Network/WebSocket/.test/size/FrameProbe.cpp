#include <Protocols/Network/WebSocket/WebSocketFrame.h>


// The shared frame codec alone: the header reader and the header encoder that the client and the server connection both call.
size_t ProbeFrame(std::span<const uint8> input, std::span<uint8> output) {
	WebSocketFrame::Reader reader(true);
	WebSocketFrame::Reader::Status status = WebSocketFrame::Reader::Status::incomplete;
	size_t used = reader.Feed(input, status);

	WebSocketFrame::Header header;
	header.fin = true;
	header.opcode = WebSocketFrame::Opcode::text;
	header.masked = true;
	header.payloadLength = reader.GetHeader().payloadLength;
	return used + WebSocketFrame::EncodeHeader(output, header);
}
