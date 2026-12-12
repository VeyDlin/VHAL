# Host tests of MQTT. TestData checks the integers, the Variable Byte Integer table, the stream decoder, the UTF-8 string rules and
# the Writer and Reader at every buffer and packet length. TestTopic checks the Topic Name and Topic Filter rules and the matcher,
# with the examples of the spec. TestTransport checks the transport concepts at compile time and runs SocketTransport over the
# scripted socket shared in .test/include. TestPacket checks the fixed header: the first byte of every type, the flags table, the
# Remaining Length boundaries and the Encode refusals. TestConnectPacket checks CONNECT, CONNACK, PINGREQ, PINGRESP and DISCONNECT: the
# byte-exact encodings, the round trips, the MUST rules of the connect flags and payload, the short and trailing bodies, and the
# refusals. TestPublishPacket checks PUBLISH and its four acknowledgements: the byte-exact encodings at each QoS, EncodeHead against
# Encode, the round trips, the MUST rules in Decode and Encode, the body cut at every length, and the refusals. TestSubscribePacket
# checks SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK: the byte-exact examples of the spec, the decoded lists, the round trips, the
# MUST rules in Decode and Encode, the body cut at every length, and the refusals. TestPacketReceiver checks the receiving side over the
# fake transport: the split at every byte, the release of several packets, the size limit, the Remaining Length and fixed header
# refusals, the timeouts, the peer close, Reset, and the usage error of a Receive while a packet is held. All run everywhere.

vhal_declared(Test*.cpp TestData.cpp TestPacket.cpp TestConnectPacket.cpp TestPublishPacket.cpp TestSubscribePacket.cpp TestTopic.cpp TestTransport.cpp TestPacketReceiver.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Data.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Packet.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/ConnectPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/PublishPacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SubscribePacket.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Topic.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Transport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SocketTransport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/PacketReceiver.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestData.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestConnectPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestPublishPacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestSubscribePacket.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestTopic.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestTransport.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestPacketReceiver.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")
