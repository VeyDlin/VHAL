# Host tests of the WebSocket client and the shared frame codec. TestFrame runs the client against a scripted socket and runs
# everywhere. TestFrameCodec checks the codec alone: encodings, the header reader split at every byte, masking, UTF-8 and close codes.
# TestLive runs the client over TCP against ws_server.py, which the test starts itself; it prints VHAL_SKIP: when Python 3 or the
# websockets package is missing. Its socket is the host port, which needs ws2_32 on Windows.

vhal_declared(Test*.cpp TestFrame.cpp TestFrameCodec.cpp TestHandshake.cpp TestConnection.cpp TestLoopback.cpp TestLive.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketFrame.h"
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketClient.h"
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketHandshake.h"
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketConnection.h"
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketServer.h"
  "${VHAL_ROOT}/Common/Protocols/Network/WebSocket/WebSocketRoute.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestFrame.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestFrameCodec.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestHandshake.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestConnection.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestLoopback.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>")

vhal_test(TestLive.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>")

set_tests_properties("${VHAL_MODULE_LABEL}.TestLive" PROPERTIES SKIP_REGULAR_EXPRESSION "VHAL_SKIP:")

vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/WebSocket/WebSocketFrame.md)
vhal_check(../../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/WebSocket/WebSocketServer.md)

vhal_size(size/size.cmake)
