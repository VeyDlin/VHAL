# Host tests of MQTT. TestData checks the integers, the Variable Byte Integer table, the stream decoder, the UTF-8 string rules and
# the Writer and Reader at every buffer and packet length. TestTopic checks the Topic Name and Topic Filter rules and the matcher,
# with the examples of the spec. TestTransport checks the transport concepts at compile time and runs SocketTransport over the
# scripted socket shared in .test/include. All run everywhere.

vhal_declared(Test*.cpp TestData.cpp TestTopic.cpp TestTransport.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Data.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Topic.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Transport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SocketTransport.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestData.cpp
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
