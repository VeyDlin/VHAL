# Host tests of HttpClient and ServerSentEvents. TestHttpUnit and TestSse run against scripted sockets and run everywhere.
# TestHttpIntegration runs the client over TCP against http_server.py, which the test starts itself; it prints VHAL_SKIP: when
# Python 3 is missing. Its socket is the host port, which needs ws2_32 on Windows.

vhal_declared(Test*.cpp TestHttpUnit.cpp TestSse.cpp TestHttpIntegration.cpp TestHttpParser.cpp TestHttpRoutes.cpp TestHttpExchange.cpp TestHttpServer.cpp TestHttpWikiExamples.cpp TestWebSocketRoute.cpp)

vhal_test(TestHttpUnit.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestSse.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestHttpIntegration.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>")

vhal_test(TestHttpParser.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestHttpRoutes.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestHttpExchange.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestHttpServer.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>"
  THREADS)

vhal_test(TestHttpWikiExamples.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

set_tests_properties("${VHAL_MODULE_LABEL}.TestHttpIntegration" PROPERTIES SKIP_REGULAR_EXPRESSION "VHAL_SKIP:")

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors2
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

vhal_size(size/Size.cmake FORBID abort "__throw_*")

vhal_test(TestWebSocketRoute.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>")
