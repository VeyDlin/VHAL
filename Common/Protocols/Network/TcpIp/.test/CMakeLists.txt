# Host tests of the TCP/IP codecs: the Internet checksum, the Ethernet frame, ARP, IPv4, ICMP and UDP. Each test is described above its
# vhal_test. The expected bytes are written out by hand in Vectors.h, and the checksums are computed by hand there, so no test takes its
# expected value from an encoder. All run everywhere; none needs a socket.

vhal_declared(Test*.cpp
  TestInternetChecksum.cpp
  TestEthernetFrame.cpp
  TestArpPacket.cpp
  TestIpv4Packet.cpp
  TestIcmpPacket.cpp
  TestUdpPacket.cpp
  TestInterfacePing.cpp
  TestInterfaceArp.cpp
  TestInterfaceReceive.cpp
  TestInterfaceService.cpp
  TestInterfaceAddress.cpp
  TestInterfaceCapture.cpp
  TestInterfaceStatistics.cpp
  TestHeaderEncoders.cpp
  TestInterfaceSource.cpp
  TestInterfaceReplies.cpp
  TestInterfaceArpSender.cpp
  TestInterfaceDhcpServer.cpp
  TestUdpSocket.cpp
  TestDatagramPort.cpp
  TestCooperativeRunner.cpp
  TestRtosRunnerWait.cpp
  TestRtosRunnerSchedule.cpp
  TestRtosRunnerTransfer.cpp
  TestRtosRunnerHttp.cpp
  TestRtosRunnerTickRate.cpp
  TestRtosRunnerBatch.cpp
  TestRtosRunnerGate.cpp
  TestRtosRunnerWake.cpp
  TestRtosRunnerStack.cpp
  TestSocketPort.cpp
  TestSocketPortCalls.cpp
  TestSocketPortRunners.cpp
  TestSocketPortHttp.cpp
  TestSocketListenerPort.cpp
  TestSocketListenerPortOrders.cpp
  TestHttpOverStack.cpp
  TestHttpOverStackLoss.cpp
  TestWebSocketOverStack.cpp
  TestWebSocketOverStackLoss.cpp
  TestMqttOverStack.cpp
  TestMqttOverStackLoss.cpp
  TestDnsMessage.cpp
  TestDnsClient.cpp
  TestDhcpMessage.cpp
  TestDhcpClient.cpp
  TestDhcpLease.cpp
  TestDhcpServer.cpp
  TestDhcpServerLeases.cpp
  TestDhcpClientWithServer.cpp
  TestFaultLink.cpp
  TestTapInterop.cpp
  TestTapTcpInterop.cpp
  TestTapHttpInterop.cpp
  TestTcpSequence.cpp
  TestTcpRetransmitTimer.cpp
  TestTcpCongestion.cpp
  TestTcpSegment.cpp
  TestTcpConnectionHandshake.cpp
  TestTcpConnectionClose.cpp
  TestTcpConnectionTransfer.cpp
  TestTcpConnectionOutOfOrder.cpp
  TestTcpConnectionTimers.cpp
  TestTcpConnectionProtection.cpp
  TestTcpConnectionPair.cpp
  TestTcpConnectionTable.cpp
  TestInterfaceTcpClient.cpp
  TestInterfaceTcpRefusals.cpp
  TestInterfaceTcpSlots.cpp
  TestInterfaceTcpWire.cpp
  TestInterfaceTcpPair.cpp
  TestInterfaceTcpIcmp.cpp
  TestInterfaceTcpClock.cpp
  TestInterfaceTcpStatistics.cpp
  TestInterfaceTcpRandom.cpp
  TestInterfaceTcpFrames.cpp
  TestInterfaceTcpFaults.cpp
  TestInterfaceTcpListeners.cpp
  TestInterfaceTcpTimeWait.cpp
  TestInterfaceTcpTimeWaitExpiry.cpp
  TestInterfaceTcpAllocator.cpp
  TestInterfaceDeadline.cpp
  TestTcpAllocators.cpp
  TestTcpTimeWaitMatrix.cpp
  TestTcpFastRetransmit.cpp
  TestTcpPassiveOutOfOrderClose.cpp
  TestTcpPassiveSynInSynReceived.cpp
  TestTcpAddressChangeStates.cpp
  TestSocketListenerUsers.cpp
  TestSocketPortRobustness.cpp
  TestTcpServerLiveness.cpp
  TestTcpServerLimits.cpp
  TestTcpListenerCalls.cpp
  TestSocketPortHandOver.cpp
  TestSocketPortDnsSharing.cpp
  TestSocketPortThreads.cpp
  TestSocketPortPaths.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/AddressCodec.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/InternetChecksum.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/EthernetFrame.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/ArpPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/Ipv4Packet.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/IcmpPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/UdpPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/ArpCacheTable.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/InterfaceBuilder.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/Interface.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/DnsMessage.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/DnsClient.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/DhcpMessage.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/DhcpClient.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/DhcpServer.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpSequence.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/SlotGeneration.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpTimeWaitTable.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpRetransmitTimer.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpCongestion.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpSegment.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpSocket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpConnection.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpConnectionTable.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/TcpListenerTable.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/StackRunner.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/CooperativeRunner.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/SocketPort.h"
  "${VHAL_ROOT}/Common/Protocols/Network/TcpIp/SocketListenerPort.h"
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

# The interface's ping exchange on a simulated wire: the first echo waits for ARP, the second uses the cache, off-link traffic goes to the
# gateway, a missing gateway is refused, and the broadcast destinations need no ARP. Every frame is checked byte for byte.
vhal_test(TestInterfacePing.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The ARP cache and its retries: an entry lives 300 seconds from its last use, a full cache replaces its least recently used entry, a
# resolution retries once a second and drops its packet after three requests, a full pending table refuses with busy, and a gratuitous
# announcement updates an entry and adds none.
vhal_test(TestInterfaceArp.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The receive filter: frames for another MAC and multicast are dropped, Echo Requests to broadcast are not answered, fragments, bad header
# checksums, UDP and ignored ICMP types are taken and not answered.
vhal_test(TestInterfaceReceive.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The service handler through the interface: the handler reaches the link and runs when a frame arrives, a link without one answers
# notSupported, and HasFrame() sees a waiting frame without taking it.
vhal_test(TestInterfaceService.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The addressing: no address sends nothing and learns nothing, ClearAddress drops the address, the cache and the waiting packets, and
# SetAddress refuses the values it cannot use.
vhal_test(TestInterfaceAddress.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# A desktop's ARP request and echo request as captured on the wire, answered byte for byte. The echo reply is sent from the cache.
vhal_test(TestInterfaceCapture.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The counters of Statistics(): one frame of each kind, each counter checked, and the sizes of the interface with and without them.
vhal_test(TestInterfaceStatistics.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The source check of the IPv4 receive path: a datagram from a broadcast, 0.0.0.0, multicast, class E or loopback source is dropped and
# counted, and a unicast source is still answered.
vhal_test(TestInterfaceSource.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP server's hooks: a datagram from 0.0.0.0 to the limited broadcast is taken only on the marked socket of its port, a socket that is not
# marked or a port with no socket counts it in framesBadSource, SendToMac sends the frame byte for byte with no ARP and no cache entry, and an
# interface without DhcpServer() refuses such a datagram.
vhal_test(TestInterfaceDhcpServer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The replies of the interface: an echo reply goes at once to the request's source MAC, with no ARP and no pending slot, and the replies do not
# displace the sends that wait in the pending table.
vhal_test(TestInterfaceReplies.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The ARP senders the interface refuses before it learns or answers: a broadcast or group sender MAC, the bad source classes, an address
# conflict and a probe are dropped and counted, and a valid request is still answered and learned.
vhal_test(TestInterfaceArpSender.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The UDP module on a simulated wire: a hand-built datagram byte-exact with its checksum worked in the comment, the ephemeral and refused ports,
# the stale handles, truncation, a full queue, the checksum rules, the Port Unreachable with its rate limit, broadcast, multicast with the join
# and the leave, and the interface without Udp() counting the datagrams as unsupported.
vhal_test(TestUdpSocket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DatagramAdapter port over the UDP sockets: the contract between two interfaces, the non-blocking receive, the timeout on the interface's
# clock, the statuses around SetParameters() and Close(), and the join on an interface without MulticastGroups().
vhal_test(TestDatagramPort.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")
# The cooperative runner: Call gives the function the stack and returns its result, a zero-timeout Wait polls once and asks once, the
# wait polls before it asks, it returns the last answer at the timeout, and its deadline holds across the wrap of the clock.
vhal_test(TestCooperativeRunner.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")
# The socket port over the stack, with a scripted peer on the link: the statuses of Open before any packet, a connection to an address and to a
# name through the DNS client, the refusal, the silent peer and the deadlines (across the wrap of the clock too), Write with a ring smaller than
# its data, a peer that does not read, a reset, Read's bytes before the FIN and before a reset, and Close with the ring still full.
vhal_test(TestSocketPort.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")
# The calls of the socket port through a counting runner: a write with room is one call, and a read that times out is one call and one wait.
vhal_test(TestSocketPortCalls.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")
# HttpClient over the socket port, against the scripted peer: one GET with the request line and the Host header on the wire, the response
# in three pieces, and the body read by ReadBody.
vhal_test(TestSocketPortHttp.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# SocketListenerPort over our stack: a server stack with listeners and a client stack with a socket port, on one simulated wire. The accept
# timeouts, the busy pool, the reuse of a closed slot, the close of the listener with its connections, the backlog of 0, two listeners, and the
# deinitialization. Each side's wait polls the other stack (PairRunner.h).
vhal_test(TestSocketListenerPort.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The socket port over runners that poll at random moments, sometimes not at all, and let the peer or the network act between two calls: reset,
# FIN, data, silence and an address change. Each run opens, reads, writes, closes and opens again, and every call ends at its timeout plus one step
# of the runner. Benign events never change the bytes. A port that is destroyed in each state gives its slot back, and a destroyed port leaves its
# resolver free.
vhal_test(TestSocketPortRunners.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The listener port in every order of three calls of Accept, Close and two bindings, with pools of one, two and three. A pooled connection that is
# closed and handed out again keeps its old bytes on the old connection, and the new one starts with the default I/O timeout. The listener's
# closed and destroyed states leave its accepted connections usable or ended, and its port free.
vhal_test(TestSocketListenerPortOrders.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The HTTP client and server over two of our stacks on a clean wire: a GET, a POST of 20 KB, a chunked answer, keep-alive, two clients at once,
# and a client that closes in the middle of its body. Each exchange prints its simulated time.
vhal_test(TestHttpOverStack.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The same suite with 1 % of the frames lost in each direction.
vhal_test(TestHttpOverStackLoss.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The WebSocket client against the WebSocket route of HttpServer over two of our stacks: the upgrade, text and a 10 KB binary message both ways,
# a ping, and the close from each side. Each exchange prints its simulated time.
vhal_test(TestWebSocketOverStack.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The same suite with 1 % of the frames lost in each direction.
vhal_test(TestWebSocketOverStackLoss.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The MQTT broker and two clients over two of our stacks: a publish both ways at QoS 0, 1 and 2, a keep-alive window, and a disconnect. Each
# exchange prints its simulated time.
vhal_test(TestMqttOverStack.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The same suite with 1 % of the frames lost in each direction.
vhal_test(TestMqttOverStackLoss.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")


# The DNS codec: the query for example.com byte for byte, the name rules, a response with an A record, a CNAME chain with compression inside its
# data, and the refusals of malicious compression (forward and self pointers, loops, the jump limit, pointers past the end, reserved labels and
# names over 255 bytes), with the case-insensitive compare. The bytes are written out by hand in the test.
vhal_test(TestDnsMessage.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DNS client on a simulated wire: the query frame byte for byte, the responses that are ignored and counted by each RFC 5452 rule, NXDOMAIN,
# SERVFAIL and a truncated answer, the CNAME chain and its limit of eight, the retransmissions and the timeout on the fake clock, the failover to
# the secondary, the IPv4 literal, the cache with its TTL and its one-hour cap, and the blocking Resolve.
vhal_test(TestDnsClient.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The header-only encoders of the codecs: each one writes a header in front of a payload that is already in place, and the result is compared
# byte for byte with the hand-written vectors. A refused call writes nothing.
vhal_test(TestHeaderEncoders.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The DHCP message codec: the decode of a server's OFFER, the encode of a DISCOVER byte for byte against the frame of DhcpVectors.h, the refusals
# of a short message, a wrong cookie and an option that overruns, the skipping of pad bytes and the accepted missing End, and the writer's
# outOfRange and bufferOverflow.
vhal_test(TestDhcpMessage.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP client's exchange on a simulated wire: DISCOVER, OFFER, REQUEST and ACK are checked frame by frame, the gratuitous ARP follows the
# ACK, the replies for another transaction, another client or another server are ignored and counted, a NAK restarts with a new DISCOVER, and
# an ordinary socket cannot send while the interface has no address.
vhal_test(TestDhcpClient.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP client's lease timers: the renewal at T1 is unicast and retried no sooner than 60 seconds, the rebinding at T2 is broadcast, the
# expiry drops the address and restarts, a 30-second lease is raised to 60, an infinite lease never times out, Release sends DHCPRELEASE, and
# the first exchange backs off with its jitter.
vhal_test(TestDhcpLease.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP server's message rules on a simulated wire: the pool's host-address checks and the start refusals, the OFFER padded to 300 bytes with its
# options, the destination of each answer (broadcast, ciaddr, or the client's MAC address), the NAK with its own options, the echo of the client
# identifier, the keys of the bindings, and the relayed, BOOTREPLY and truncated messages that are ignored.
vhal_test(TestDhcpServer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP server's leases: the choice of an address, the 30-second offer hold, the renewal and its expiry, the infinite lease, a lease across the
# wrap of the clock, sixty days of renewals, a restart with and without authority, the counters, and the server without Statistics().
vhal_test(TestDhcpServerLeases.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The DHCP client and server on the two ends of a simulated wire: the lease, the renewal at T1 and the release; a restart without authority that
# loses the lease at expiry; and a restart with authority that renews it.
vhal_test(TestDhcpClientWithServer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The fault link around another EthernetLink: each fault fires alone at the rate of 1000 per thousand and is counted, the held frames follow the
# next one or the next poll, and the same seed gives the same faults.
vhal_test(TestFaultLink.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The kernel interop test: over the TAP device that VHAL_TAP names, the kernel's ping is answered, a UDP datagram goes each way up to 1472 bytes
# and comes back byte for byte, and a closed UDP port gives ECONNREFUSED to the kernel. Without VHAL_TAP it prints VHAL_SKIP: and is skipped.
# It and the other TAP test share one device, so they hold the same resource.
vhal_test(TestTapInterop.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  RESOURCE_LOCK tap-device)

# The TCP connections of the interface with the Linux kernel, over the same TAP device: our client and the kernel's servers move 1 MB each way,
# close from each side, half-close, reset, refuse and hold a zero window, with four connections at once, keep-alive and Nagle on and off, each
# clean and the first three again through a FaultLink. Without VHAL_TAP it prints VHAL_SKIP: and is skipped.
vhal_test(TestTapTcpInterop.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  RESOURCE_LOCK tap-device)

# Our HttpServer against curl of the container over the same TAP device: a GET, a POST of 1 MB, ten requests over one connection and eight
# curl processes at once. Our HttpClient reads 1 MB from python3 -m http.server. A program that is missing is skipped with VHAL_SKIP:. Without
# VHAL_TAP the whole test is skipped.
vhal_test(TestTapHttpInterop.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  RESOURCE_LOCK tap-device)

# The comparisons of TCP sequence numbers modulo 2^32: Before, AtOrBefore and Later hold across the wrap from 0xFFFFFFFF to 0, and equal
# numbers are not before each other.
vhal_test(TestTcpSequence.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The retransmission timeout of RFC 6298: the first sample, a second one worked by hand, the floor and the ceiling, the doubling of the back-off,
# a sample that ends the back-off, a sample of zero, the three-second rule after a handshake, and Reset.
vhal_test(TestTcpRetransmitTimer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The congestion window of RFC 5681 and the recovery of RFC 6582: the initial windows, slow start and avoidance by counted bytes, the time-out
# and its ssthresh, the three duplicates that do not cover recover, a recovery with two partial acknowledgments and a full one, a time-out
# inside a recovery, and the idle restart. The recovery scenarios run with an initial sequence number that makes the numbers wrap.
vhal_test(TestTcpCongestion.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The TCP segment of RFC 9293 section 3.1: a SYN with the MSS option and a data segment with an odd length decode and encode byte-exact with
# their checksums worked in the test. The refusals are the size, the data offset and the checksum, and the options are read by their kind and
# length, with the End of the list and the unknown kinds. ResetFor gives the reset of RFC 9293 section 3.10.7.1.
vhal_test(TestTcpSegment.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The builder's compile-time checks: the clock is required, the cache and the pending table need one entry, and the transmit buffer lies
# between the 60-byte minimum frame and the largest Ethernet frame.
vhal_fail(BuilderErrors INCLUDES
  "${VHAL_ROOT}/Common"
  "${VHAL_TEST_DIR}/shim"
  "${VHAL_ROOT}/Periphery")

# The interface's size on a Cortex-M4 and a Cortex-M0+: its cost over a baseline with the same fake link, without and with Statistics().
vhal_size(size/Size.cmake FORBID abort "__throw_*")

# The handshake of a connection: the SYN with its MSS option, the SYN,ACK and its ACK, the refused and dropped resets, the simultaneous open, the
# SYN sent again at 1, 2 and 4 s, the three seconds of the first data after a lost SYN, the connect timeout, and data queued before the handshake.
vhal_test(TestTcpConnectionHandshake.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The close of a connection along each path of the state diagram, the half-closed connection both ways, the RST of a released socket with unread
# or late data, the FIN-WAIT-2 limit of a released socket, and a whole transfer and close with the sequence numbers wrapping past 2^32.
vhal_test(TestTcpConnectionClose.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The transfer of a connection: the sequence numbers past 2^31 and 2^32 on both sides.
vhal_test(TestTcpConnectionTransfer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The out-of-order text of a connection with TcpOutOfOrder: every order of the segments of four families, the list full, the window's edge, the reads
# between the segments, the FIN beyond RCV.NXT, a released connection and the wraps.
vhal_test(TestTcpConnectionOutOfOrder.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The timers of a connection: TIME-WAIT, the give-up time, the probe, keep-alive and the FIN-WAIT-2 limit of a released socket.
vhal_test(TestTcpConnectionTimers.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The protection of a connection against blind resets, SYNs and ACKs (RFC 5961 sections 3.2, 4.2, 5.2 and 7): a RST outside the window, inside it
# but not exact, and exact; a SYN in a synchronized state; the ACK range; the limit of ten challenge ACKs in five seconds, shared by all of them,
# with an ACK for a segment that has text never limited; and the floor of 64 for the peer's MSS option.
vhal_test(TestTcpConnectionProtection.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# Two connections against each other: a simultaneous open, and 200 KB each way through rings of 2048 bytes, with loss, delay and duplicates of
# the frames in four mixes, over eight seeds. The data is identical, both sides end closed or in TIME-WAIT, each fault fires, the simulated time is
# below its bound, and no step of NextSegment and Sent runs on.
vhal_test(TestTcpConnectionPair.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The connection table: the claim and the release of the slots and the generation that wraps past 65535 without 0, the lookup by remote end and
# local port, the free rule with a reset waiting, the local port of RFC 6056 algorithm 3 and every port of the range in use but one, the initial
# sequence number of RFC 6528 section 3, the quoted sequence number of ICMP, and the builder's settings of Tcp().
vhal_test(TestTcpConnectionTable.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The wiki snippet checks of the TCP/IP pages: every C++ block of each page compiles as its own translation unit.
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/Readme.md)
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/Codecs.md)
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/Tcp.md)
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/SocketPorts.md
  INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/config")
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/Dns.md)
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/TcpIp/Dhcp.md)

# The TCP connection of the interface over a simulated wire: the life of an active connection with its frames compared byte for byte, the
# gratuitous ARP and the ARP request, the RST for a closed port, no reset to a broadcast or a group, UDP that sends while TCP waits for the same
# next hop, and a table without Tcp() that counts the segment as unsupported.
vhal_test(TestInterfaceTcpClient.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The refusals of ConnectTcp in their order: the parameters, the address of ours, the route, the given port that is in use, and a full table.
vhal_test(TestInterfaceTcpRefusals.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The slots of the connections: four at once to one remote end with consecutive ports and busy for the fifth, a slot used again with its stale
# handle, a failed connection that keeps its error until CloseTcp, CloseTcp in each state, AbortTcp, ARP that answers late or never, and an
# address change.
vhal_test(TestInterfaceTcpSlots.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The link refuses a frame in the middle of a burst, the FIN and the RST: a refused segment is sent again by the next poll, and a refused reset is
# not sent again.
vhal_test(TestInterfaceTcpWire.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# A simultaneous open between two interfaces with given local ports, 20 KB each way through 2048-byte rings, and the close from each side.
vhal_test(TestInterfaceTcpPair.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The ICMP errors that quote TCP: each code 0 to 5 of Destination Unreachable, the soft errors, the refusal of an opening connection by codes 2 and 3,
# the next-hop MTU of code 4 at 0, 67, 68, 575, 576, 1400 and 9000, the quotes with a sequence number below SND.UNA or from sendMaximum on, a quote
# of UDP, a quote cut short at every length, a quote of another remote end, port or source, and the interface without Tcp().
vhal_test(TestInterfaceTcpIcmp.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The clock moves by 1 ms at every reading of the interface. Over it: the opening and a transfer both ways, a window of zero and its opening, the
# keep-alive and the answered probes, the close from each side, TIME-WAIT of 2 MSL, and FIN-WAIT-2 of a released connection.
vhal_test(TestInterfaceTcpClock.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The deadline of the stack (MillisecondsToDeadline) is exact. Two pairs of stacks run the same scripts: one polled every millisecond, one only when a
# frame waits, after a call of the application, and at its deadline. Their logs of sent frames and their states must be equal, over the scripts of
# the liveness tests, six fault mixes (loss, corruption, reordering, duplication) and three random runs, with and without TcpOutOfOrder and
# TcpTimeWait, and near the wrap of the clock. Each timer alone is checked at its own time, the deadline alone is followed for 200 s, and an idle
# connection costs no poll.
vhal_test(TestInterfaceDeadline.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The counters of the TCP segments: a reset of a closed port, of AbortTcp() and of a connection output is counted in segmentsSent and in resetsSent, and a
# segment that waits for ARP counts as sent.
vhal_test(TestInterfaceTcpStatistics.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The frames of the TCP module: a frame cut at every length, a SYN with IPv4 options and Ethernet padding, and the size of our segments for each
# MSS option of the peer.
vhal_test(TestInterfaceTcpFrames.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# A deterministic random run of two interfaces with Tcp(4) and small rings on two wires with faults, refusals, address changes, random
# segments and ICMP errors, and the clock moving across the wrap of 2^32: the invariants of the prefix, the handles, the slots and the counters.
vhal_test(TestInterfaceTcpRandom.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The TCP connections of two interfaces on a simulated wire with faults: 300 KB each way at once, under eight seeds and four mixes (loss,
# reorder and duplicates at 5 %, and the three with 1 % bit errors). The data is identical, each fault of the mix fires, both sides close, and
# the slots are free after 2 MSL. It runs on every platform.
vhal_test(TestInterfaceTcpFaults.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The listeners of the TCP module over the simulated wire: the frames of a passive open, the refusals of ListenTcp, the backlog that drops a SYN
# in silence, a RST or the handshake time-out that frees a pending slot, the ICMP quotes of a SYN,ACK, a listener closed and opened again, the
# order of AcceptTcp, a pending connection that the peer ends, the SYNs that are not taken, an address change, a listener and an active connection
# on one port, and a server and a client of two interfaces with 100 KB each way and a simultaneous close.
vhal_test(TestInterfaceTcpListeners.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The TIME-WAIT table of the TCP module (TcpTimeWait()): a slot whose handle was let go moves into the table once its last ACK is out, the table
# answers the segments of its peer (a RST with the exact RCV.NXT, the FIN again, the bare ACK that is never answered, the SYN that reopens the
# four-tuple with a sequence number after the old SND.NXT), its full table replaces the oldest entry, its entries expire across the wrap of the
# clock, the ephemeral search and the ports skip them, and 50 clients from one port take turns at one listener.
vhal_test(TestInterfaceTcpTimeWait.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# A frame for a TIME-WAIT entry whose time has passed, before any poll removed the entry: it finds no entry and draws a RST.
vhal_test(TestInterfaceTcpTimeWaitExpiry.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The TIME-WAIT table against RFC 9293 section 3.10.7.4, one segment at a time: fourteen kinds of segment to an entry in TIME-WAIT and to a
# released connection in FIN-WAIT-2, and the SYN that reopens the four-tuple with and without a listener and with and without a free slot.
vhal_test(TestTcpTimeWaitMatrix.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# One segment of ten is lost: the third duplicate ACK sends it again with no timer, against a scripted receiver and between two of our stacks,
# with and without TcpOutOfOrder at the receiver.
vhal_test(TestTcpFastRetransmit.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# An accepted connection with TcpOutOfOrder that the application closes while a gap is open and the peer's FIN waits behind it.
vhal_test(TestTcpPassiveOutOfOrderClose.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# Another SYN inside the window of a half-open connection of a listener: the connection returns to LISTEN and nothing is sent.
vhal_test(TestTcpPassiveSynInSynReceived.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# Another address, no address and another gateway in six states of a server's connection, and the listener after the change.
vhal_test(TestTcpAddressChangeStates.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# What the servers over the listener port rely on: a full pool, a connection that its peer resets before Accept, the peer of an open and of a
# closed connection, and the bytes that came before the peer's FIN.
vhal_test(TestSocketListenerUsers.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# A server for a long simulated time against ten kinds of peer (one that vanishes at each point, never acknowledges, holds its window at zero,
# sends a byte per second, opens and resets in one batch) and four kinds of application, with and without keep-alive, with the rings in the table
# and from an allocator: every slot, backlog place, TIME-WAIT entry and block is free at the time that the settings give.
vhal_test(TestTcpServerLiveness.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The largest settings, each across the wrap of the clock: 16 listeners, a backlog of 255 with one connection, 255 TIME-WAIT entries filled and
# overfilled, 16 out-of-order ranges with 17 gaps, and 200 KB each way through rings of 536 and of 65535 bytes from an allocator.
vhal_test(TestTcpServerLimits.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The calls of a listener and of its connections in every order of three, with a client that connects between any two of them, stale and foreign
# handles, and a port that is opened again at once.
vhal_test(TestTcpListenerCalls.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The socket port at its limits: both sides write more than both rings hold, a port destroyed with bytes in its ring, the timeouts 0, 1 and the
# largest one, and a read deadline across the wrap of the clock.
vhal_test(TestSocketPortRobustness.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The runner with a thread of its own (RtosRunner) on the host port, with real threads: a wait ends by its event (the latency over 200 events), the
# time-outs of 0, 1 and 200 ms, more waiters than bits, WaitForActivity, the lost wake-up of two waiters over 300 rounds, and Start and Call. The
# threads run in parallel, so the thread sanitizer checks the runner (sanitize-thread.sh with this folder).
vhal_test(TestRtosRunnerWait.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# The runner's thread with nothing to do sleeps: two seconds of idle connections make at most a handful of passes, and a flood of frames makes
# one pass for each event, not a spin. The work function runs once in each pass. A link without a service handler is polled, and a
# retransmission that a call arms wakes the thread at its time, not at the longest sleep.
vhal_test(TestRtosRunnerSchedule.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# Four socket ports in four threads, and one listener in its own thread that echoes each of four connections. Both ends of the wire have a
# runner of their own, and every byte of every connection comes back right.
vhal_test(TestRtosRunnerTransfer.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# HttpServer in one thread, with its loop Process() and WaitForActivity(), and three HttpClients in three threads: each one makes its requests
# over its own connection, and every response is read whole.
vhal_test(TestRtosRunnerHttp.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# The runner's waits at 100 ticks per second: a wait of 2 ms ends at its rounded tick count and does not spin, and a wait for an event still ends
# by the event.
vhal_test(TestRtosRunnerTickRate.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  DEFINES VHAL_RTOS_HOST_TICK_HZ=100
  THREADS)

# Blocks of frames, as USB CDC-NCM delivers them: 2000 frames at random distances, each seen by a server that waits for activity, a megabyte over a
# link whose work function moves each block, checked against the rate of one frame per poll interval, and a caller that gets its turn in a flood of
# blocks. The program asks Windows for a 1 ms timer resolution (timeBeginPeriod), which is in winmm.
vhal_test(TestRtosRunnerBatch.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  LIBS $<$<PLATFORM_ID:Windows>:winmm>
  THREADS)

# The runner header alone: it includes what it needs, and its OS layer finds VHALConfig.h in the config folder of this folder.
vhal_headers("${VHAL_ROOT}/Common/Protocols/Network/TcpIp/RtosRunner.h"
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The rings of the TCP connections from an allocator (TcpBuffersFromAllocator and SetTcpAllocator): the sizes come from the socket and are checked,
# a connection takes two pinned blocks and gives them back once its slot is free, whatever ends the slot (an abort, a reset, a time-out, the TIME-WAIT
# table, the last ACK, a closed listener, an address change), a SYN without memory is dropped and counted, and the destructor gives back what is
# held. The allocators are a Memory::Heap, a PoolAllocator, a ManagedHeap over cells and a counting allocator that uses malloc. 50 clients take turns.
vhal_test(TestInterfaceTcpAllocator.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The rings from allocators built for the test: a Memory::Heap with movable blocks beside the rings and Defragment before each call of a transfer,
# an allocator whose blocks lie at odd addresses between guard bytes, a ManagedHeap over a budget manager (the first and the second block refused
# for a client and for a listener, and the recovery when a connection goes), SetTcpAllocator again with and without blocks held, and the interface
# destroyed before its allocator with its connections open.
vhal_test(TestTcpAllocators.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The hand-over of a pooled connection on one thread, with the lock checked by HoldCheckRunner: a slot that its user closes is taken by the next
# connection, and the port object is the same; a read that waits ends with connectionClosed when the other thread closes and re-adopts the slot,
# and it takes none of the new bytes; a write that waits ends with writeError when the other thread closes.
vhal_test(TestSocketPortHandOver.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# Two names resolved through one resolver on one thread: a runner with a thread of its own waits for the other resolution and then runs its own,
# and it gives timeout at its deadline without cancelling the other one; a runner without one answers busy at once; a port cancels its own
# resolution at its deadline.
vhal_test(TestSocketPortDnsSharing.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}")

# The gate of the runner against a slow wake-up of the waiters (50 microseconds, VHAL_RTOS_HOST_MUTEX_WAKE_US): a flood, and a caller in a tight
# loop of Call that holds the lock for 100 microseconds. The counts of the calls between two rounds and of the rounds in one call are checked.
vhal_test(TestRtosRunnerGate.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  DEFINES VHAL_RTOS_HOST_MUTEX_WAKE_US=50
  THREADS)

# The wake-up of a waiter by the thread's pass: the answer of a wait is true exactly when its question moved bytes around its time-out, no bit is left
# for the next owner, no question runs after its wait, a waiter whose question stays false is not woken by other traffic, a wake ends every wait at
# once, and eight waiters and a ninth are all answered.
vhal_test(TestRtosRunnerWake.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# The unused stack of the runner's thread: the host port answers notSupported before the start and after it.
vhal_test(TestRtosRunnerStack.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# The socket ports with real threads, each stack with a mutex and a thread that polls it: a listener thread and three workers serve 360 pooled
# connections for three client threads, two names resolve through one DnsClient in two threads, one port is read and written by two threads
# with 200 KB each way, and a Close from another thread ends a waiting read and a waiting write.
vhal_test(TestSocketPortThreads.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)

# The paths of the socket ports under threads: an Open that is refused, has no route, waits for a silent neighbour, or is closed from another
# thread; a DatagramPort with two threads and a Close from a third; three ports on one DnsClient in three threads; a refused resolver start that
# is not spun on; a resolution that another port's time-out does not cancel; HttpServer with its time-outs, a deferred answer from another thread,
# its wait limit and a client that leaves; a pooled connection that the peer closes until its owner closes it.
vhal_test(TestSocketPortPaths.cpp
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  THREADS)
