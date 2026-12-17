# One demo is built: the WebSocket client test when its option is on, the VUB demo otherwise. The VUB demo's static buffers take about
# 200 KB of internal RAM, which the Wi-Fi coprocessor stack needs. The requirements are unconditional: a requirement that depends on a
# Kconfig option is not seen by the early expansion of the component graph, which runs before sdkconfig is loaded.
if(CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT)
    set(demoSources "../Application/DemoWebSocketClient/DemoWebSocketClient.cpp")
else()
    set(demoSources "../Application/DemoVubSd/DemoVubSd.cpp" "../Application/DemoVubSd/Storage/SdStorage.cpp")
endif()

idf_component_register(
    SRCS
        "../main.cpp"
        "../Bsp/Bsp.cpp"
        "../Application/Application.cpp"
        "${VHAL_DIR}/Periphery/System/System.cpp"
        "${VHAL_DIR}/Periphery/Adapter/Port/ESP32/System.cpp"
        ${demoSources}
    INCLUDE_DIRS
        "../Bsp" "../Application"
        "${VHAL_DIR}/Periphery" "${VHAL_DIR}/Common"
        "${VHAL_DIR}/Common/Protocols/Usb/.tool/common"
    # The Wi-Fi station and the lwIP sockets of the WebSocket client test (see the wiki of WiFiAdapter and SocketAdapter).
    REQUIRES driver esp_timer esp_system esp_hw_support esp_mm freertos usb esp_driver_sdmmc sdmmc esp_wifi esp_netif esp_event nvs_flash lwip esp-tls mbedtls
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_23)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-register -Wno-unused-parameter)

# VHAL's FreeRTOS wrapper uses the upstream, unprefixed header names.
idf_component_get_property(FREERTOS_DIR freertos COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE
    "${FREERTOS_DIR}/FreeRTOS-Kernel/include/freertos"
    "${FREERTOS_DIR}/FreeRTOS-Kernel-SMP/include/freertos"
    "${FREERTOS_DIR}/esp_additions/include/freertos"
)
