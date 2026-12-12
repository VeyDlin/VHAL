# Host tests of the MQTT transport concepts and SocketTransport. TestTransport checks the concepts at compile time and runs
# SocketTransport over the scripted socket of the WebSocket tests. It runs everywhere.

vhal_declared(Test*.cpp TestTransport.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/Transport.h"
  "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/SocketTransport.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestTransport.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/.test")
