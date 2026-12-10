# Host tests of the SocketListenerAdapter contract over the host port (Adapter/Port/Host), on 127.0.0.1. The host port is the
# PC's socket, so it needs ws2_32 on Windows. The ESP32 port is tested in Adapter/Port/ESP32/.test.

vhal_test(GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  LIBS "$<$<PLATFORM_ID:Windows>:ws2_32>")
