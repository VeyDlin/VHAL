# Host tests of the TCP/IP codecs: the Internet checksum, the Ethernet frame, ARP, IPv4, ICMP and UDP. Each test is described above its
# vhal_test. The expected bytes are written out by hand in Vectors.h, and the checksums are computed by hand there, so no test takes its
# expected value from an encoder. All run everywhere; none needs a socket.

vhal_declared(Test*.cpp
  TestInternetChecksum.cpp
  TestEthernetFrame.cpp
  TestArpPacket.cpp
  TestIpv4Packet.cpp
  TestIcmpPacket.cpp
  TestUdpPacket.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/AddressCodec.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/InternetChecksum.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/EthernetFrame.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/ArpPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/Ipv4Packet.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/IcmpPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/UdpPacket.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The RFC 1071 example, the odd lengths fed in pieces across calls, the single odd byte, the zero bytes, the header that verifies, and the
# RFC 1624 update of the TTL against a full recompute.
vhal_test(TestInternetChecksum.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The Ethernet II header: a captured 60-byte frame decodes and encodes byte-exact, the padding to 60 bytes, the 14-byte lower bound, the
# refusal of a short frame and of an IEEE 802.3 length field, and a buffer too short for the padded frame.
vhal_test(TestEthernetFrame.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The ARP packet for Ethernet and IPv4: a request, a reply and a gratuitous ARP decode and encode byte-exact, the bytes after the packet are
# ignored, and any other hardware type, protocol type, length or operation is refused.
vhal_test(TestArpPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The IPv4 datagram: a captured echo request, the Ethernet padding past its total length, a header with options, a first and a later
# fragment, the encode byte-exact, and every refusal of the header rules, with the checksum refused last.
vhal_test(TestIpv4Packet.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The ICMP message: an echo request and reply, a Destination Unreachable with the RFC 792 and RFC 1122 codes, an unknown type passed
# through, the checksum that must verify, and the short messages and buffers that are refused.
vhal_test(TestIcmpPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The UDP datagram with the IPv4 pseudo-header: a captured datagram, the trailing bytes past the length, a zero checksum accepted as none, a
# computed zero sent as 0xFFFF, the length and checksum refusals, and the pseudo-header in the check.
vhal_test(TestUdpPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The wiki snippet check of the TCP/IP page: every C++ block compiles as its own translation unit.
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/README.md)
