# A demo's source is added only when its option is on. The requirements are unconditional: a requirement that depends on a Kconfig option
# is not seen by the early expansion of the component graph, which runs before sdkconfig is loaded.
set(demoSources "")
if(CONFIG_VHAL_DEMO_WEBSOCKET_SERVER)
    list(APPEND demoSources "../Application/DemoWebSocketServer/DemoWebSocketServer.cpp")
endif()
if(CONFIG_VHAL_DEMO_PARTITION_STORE)
    list(APPEND demoSources "../Application/DemoPartitionStore/DemoPartitionStore.cpp")
endif()
if(CONFIG_VHAL_DEMO_LED_STRIP)
    list(APPEND demoSources "../Application/DemoLedStrip/DemoLedStrip.cpp")
endif()
if(CONFIG_VHAL_DEMO_BLE_LOOP)
    list(APPEND demoSources
        "../Application/DemoBleLoop/DemoBleLoop.cpp"
        "../../Shared/BleLoop/BleLoopCentral.cpp"
        "../../Shared/BleLoop/BleLoopCentralCases.cpp"
        "../../Shared/BleLoop/BleLoopPeripheral.cpp"
        "../../Shared/BleLoop/BleLoopSequence.cpp")
endif()
if(CONFIG_VHAL_DEMO_NETWORK_LOOP)
    list(APPEND demoSources
        "../Application/DemoNetworkLoop/DemoNetworkLoop.cpp"
        "../../Shared/NetworkLoop/NetworkLoop.cpp"
        "../../Shared/NetworkLoop/NetworkLoopClose.cpp"
        "../../Shared/NetworkLoop/NetworkLoopGate.cpp"
        "../../Shared/NetworkLoop/NetworkLoopHttp.cpp"
        "../../Shared/NetworkLoop/NetworkLoopJobs.cpp"
        "../../Shared/NetworkLoop/NetworkLoopTransfer.cpp")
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
        "../Bsp" "../Application" "../Application/DemoNetworkLoop" "../../Shared/NetworkLoop" "../Application/DemoBleLoop" "../../Shared/BleLoop"
        "${VHAL_DIR}/Periphery" "${VHAL_DIR}/Common"
    # The Wi-Fi access point and the lwIP sockets of the WebSocket server demo (see the wiki of WiFiAdapter and SocketAdapter). The partition
    # table and the SPI flash of the partition store demo, which the class PartitionFlashESP includes directly.
    REQUIRES driver esp_timer esp_system esp_hw_support freertos esp_wifi esp_netif esp_event nvs_flash lwip esp-tls mbedtls esp_partition spi_flash bt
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
