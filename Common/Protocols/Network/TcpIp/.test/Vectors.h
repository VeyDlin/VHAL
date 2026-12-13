#pragma once
// The wire bytes of the codec tests. Every byte is written out by hand from the layouts of the RFCs, and every checksum is computed by
// hand: the 16-bit words are added in one's-complement arithmetic, the carries are folded back in, and the result is complemented. None
// of these arrays comes from an encoder, so an encode that disagrees with one of them is a failure of the encoder.
//
// Each comment gives the words that are summed, as decimal values, and their total. The checksum is 0xFFFF minus the folded total.
#include <Utilities/DataTypes.h>
#include <array>


namespace TcpIpVectors {


// An IPv4 echo request, 36 bytes: 192.168.1.10 to 192.168.1.1, identification 0x1C46, DF set, TTL 64, protocol 1 (ICMP), total length 36.
// The header words, with the checksum at zero, are 4500, 0024, 1C46, 4000, 4001, 0000, C0A8, 010A, C0A8, 0101, with decimal values 17664,
// 36, 7238, 16384, 16385, 0, 49320, 266, 49320, 257. They total 156870 = 2 * 65536 + 25798; folding the 2 back in gives 25800 = 0x64C8,
// and the checksum is 0xFFFF - 0x64C8 = 0x9B37.
//
// The ICMP message in it is an echo request, 16 bytes: identifier 0x1234, sequence 1, and the data "abcdefgh". Its words are 0800, 0000,
// 1234, 0001, 6162, 6364, 6566, 6768, with decimal values 2048, 0, 4660, 1, 24930, 25444, 25958, 26472. They total 109513 = 65536 + 43977;
// folding the 1 back in gives 43978 = 0xABCA, and the checksum is 0xFFFF - 0xABCA = 0x5435.
inline constexpr std::array<uint8, 36> ipv4EchoDatagram = {
	0x45, 0x00, 0x00, 0x24, 0x1C, 0x46, 0x40, 0x00, 0x40, 0x01, 0x9B, 0x37, 0xC0, 0xA8, 0x01, 0x0A, 0xC0, 0xA8, 0x01, 0x01,
	0x08, 0x00, 0x54, 0x35, 0x12, 0x34, 0x00, 0x01, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68
};


// The same echo request in an Ethernet II frame, 60 bytes: 14 bytes of header, the 36-byte datagram, and 10 bytes of zero padding to the
// 60-byte minimum. The destination is 02:00:00:00:00:02, the source 02:00:00:00:00:01, and the EtherType 0x0800.
inline constexpr std::array<uint8, 60> ethernetEchoFrame = {
	0x02, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x00,
	0x45, 0x00, 0x00, 0x24, 0x1C, 0x46, 0x40, 0x00, 0x40, 0x01, 0x9B, 0x37, 0xC0, 0xA8, 0x01, 0x0A, 0xC0, 0xA8, 0x01, 0x01,
	0x08, 0x00, 0x54, 0x35, 0x12, 0x34, 0x00, 0x01, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};


// The ICMP echo request on its own, 16 bytes: the same message as the last 16 bytes of the echo datagram above. Its checksum is 0x5435.
inline constexpr std::array<uint8, 16> icmpEchoRequest = {
	0x08, 0x00, 0x54, 0x35, 0x12, 0x34, 0x00, 0x01, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68
};


// An ICMP echo reply to the request above: type 0, identifier 0x1234, sequence 1, the same data, 16 bytes. Its words are 0000, 0000, 1234,
// 0001, 6162, 6364, 6566, 6768. They total 107465 = 65536 + 41929; folding the 1 back in gives 41930 = 0xA3CA, and the checksum is
// 0xFFFF - 0xA3CA = 0x5C35.
inline constexpr std::array<uint8, 16> icmpEchoReply = {
	0x00, 0x00, 0x5C, 0x35, 0x12, 0x34, 0x00, 0x01, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68
};


// Destination Unreachable, port unreachable (type 3, code 3), 36 bytes: four unused zero bytes, then the 20-byte header of the echo datagram
// above as the original IP header (its checksum 9B37 as given), then its first eight data bytes "abcdefgh". The words are 0303, 0000, 0000,
// 0000, the ten header words, and 6162, 6364, 6566, 6768. The decimal values of the first four words total 771; the ten header words total
// 196605; the data words total 102804. Together they are 300180 = 4 * 65536 + 38036; folding the 4 back in gives 38040 = 0x9498, and the
// checksum is 0xFFFF - 0x9498 = 0x6B67.
inline constexpr std::array<uint8, 36> icmpDestinationUnreachable = {
	0x03, 0x03, 0x6B, 0x67, 0x00, 0x00, 0x00, 0x00,
	0x45, 0x00, 0x00, 0x24, 0x1C, 0x46, 0x40, 0x00, 0x40, 0x01, 0x9B, 0x37, 0xC0, 0xA8, 0x01, 0x0A, 0xC0, 0xA8, 0x01, 0x01,
	0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68
};


// A message of a type that the codecs do not interpret: type 5, code 1, 12 bytes. The four bytes after the header are a gateway address,
// 192.168.1.1, and the data are "wxyz". The words are 0501, 0000, C0A8, 0101, 7778, 797A, with decimal values 1281, 0, 49320, 257, 30584,
// 31098. They total 112540 = 65536 + 47004; folding the 1 back in gives 47005 = 0xB79D, and the checksum is 0x4862.
inline constexpr std::array<uint8, 12> icmpUnknownType = {
	0x05, 0x01, 0x48, 0x62, 0xC0, 0xA8, 0x01, 0x01, 0x77, 0x78, 0x79, 0x7A
};


// An IPv4 header with options, 28 bytes: IHL 6 (a 24-byte header), total length 28, protocol 17 (UDP), TTL 64, 10.0.0.1 to 10.0.0.2. The
// options are NOP, NOP, NOP and End of Option List. The payload is DE AD BE EF. The header words, with the checksum at zero, are 4600, 001C,
// 0000, 0000, 4011, 0000, 0A00, 0001, 0A00, 0002, 0101, 0100, with decimal values 17920, 28, 0, 0, 16401, 0, 2560, 1, 2560, 2, 257, 256.
// They total 39985, and the checksum is 0xFFFF - 39985 = 25550 = 0x63CE.
inline constexpr std::array<uint8, 28> ipv4OptionsDatagram = {
	0x46, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00, 0x00, 0x40, 0x11, 0x63, 0xCE, 0x0A, 0x00, 0x00, 0x01,
	0x0A, 0x00, 0x00, 0x02, 0x01, 0x01, 0x01, 0x00, 0xDE, 0xAD, 0xBE, 0xEF
};


// The first fragment of a datagram: identification 7, MF set, fragment offset 0, protocol 17, 10.0.0.1 to 10.0.0.2, total length 24, and
// the payload 01 02 03 04. Its header words, with the checksum at zero, are 4500, 0018, 0007, 2000, 4011, 0000, 0A00, 0001, 0A00, 0002, with
// decimal values 17664, 24, 7, 8192, 16401, 0, 2560, 1, 2560, 2. They total 47411; the checksum is 0xFFFF - 47411 = 18124 = 0x46CC.
inline constexpr std::array<uint8, 24> ipv4FirstFragment = {
	0x45, 0x00, 0x00, 0x18, 0x00, 0x07, 0x20, 0x00, 0x40, 0x11, 0x46, 0xCC, 0x0A, 0x00, 0x00, 0x01,
	0x0A, 0x00, 0x00, 0x02, 0x01, 0x02, 0x03, 0x04
};


// A later fragment of the same datagram: MF clear, fragment offset 1 (eight bytes in), the same identification and addresses, and the
// payload 01 02 03 04. Its flags and offset word is 0001. The header words total 39220 with the checksum at zero, so the checksum is
// 0xFFFF - 39220 = 26315 = 0x66CB.
inline constexpr std::array<uint8, 24> ipv4LaterFragment = {
	0x45, 0x00, 0x00, 0x18, 0x00, 0x07, 0x00, 0x01, 0x40, 0x11, 0x66, 0xCB, 0x0A, 0x00, 0x00, 0x01,
	0x0A, 0x00, 0x00, 0x02, 0x01, 0x02, 0x03, 0x04
};


// A UDP datagram from 10.0.0.1 port 5000 to 10.0.0.2 port 53, with the data "hi": length 10, checksum 0x6FB1. The pseudo-header words for
// the sum are 0A00, 0001, 0A00, 0002, 0011, 000A, with decimal values 2560, 1, 2560, 2, 17, 10, which total 5150. The datagram words are
// 1388, 0035, 000A, 0000 (the checksum), 6869, with decimal values 5000, 53, 10, 0, 26729, which total 31792. Together they total 36942, and
// the checksum is 0xFFFF - 36942 = 28593 = 0x6FB1.
inline constexpr std::array<uint8, 10> udpDatagram = {
	0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0x6F, 0xB1, 0x68, 0x69
};


// The same datagram with a checksum of zero, which means that the sender computed none: the receiver accepts it (RFC 768).
inline constexpr std::array<uint8, 10> udpDatagramWithoutChecksum = {
	0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0x00, 0x00, 0x68, 0x69
};


// A UDP datagram whose data word is 0xD81A, so that its computed checksum is zero. The pseudo-header total is 5150, and the datagram words
// 5000, 53, 10, 0, 55322 total 60385 (55322 is 0xD81A). Together they are 65535 = 0xFFFF, so the complement is 0, and RFC 768 sends it as
// 0xFFFF.
inline constexpr std::array<uint8, 10> udpComputedZeroDatagram = {
	0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0x00, 0x00, 0xD8, 0x1A
};


// The same datagram with the checksum 0xFFFF, the form that a computed zero takes on transmit.
inline constexpr std::array<uint8, 10> udpComputedZeroAsSent = {
	0x13, 0x88, 0x00, 0x35, 0x00, 0x0A, 0xFF, 0xFF, 0xD8, 0x1A
};


// An ARP request for 192.168.1.1 from 192.168.1.10, 28 bytes (RFC 826): Ethernet, IPv4, lengths 6 and 4, operation 1. The sender is
// 02:00:00:00:00:0A, and the target hardware address is unknown, all zero.
inline constexpr std::array<uint8, 28> arpRequest = {
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xA8, 0x01, 0x01
};


// The reply from 192.168.1.1 to that request, operation 2: the sender is 02:00:00:00:00:01, and the target is 02:00:00:00:00:0A.
inline constexpr std::array<uint8, 28> arpReply = {
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0xC0, 0xA8, 0x01, 0x01,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0xC0, 0xA8, 0x01, 0x0A
};


// A gratuitous ARP: a request whose sender and target addresses are both 192.168.1.10.
inline constexpr std::array<uint8, 28> arpGratuitous = {
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xA8, 0x01, 0x0A
};


// The ARP request in its Ethernet frame, 60 bytes: broadcast destination, source 02:00:00:00:00:0A, EtherType 0x0806, the 28-byte request,
// and 18 bytes of zero padding.
inline constexpr std::array<uint8, 60> arpRequestFrame = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x08, 0x06,
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xA8, 0x01, 0x01,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};


}
