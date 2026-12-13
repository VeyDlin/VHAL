cmake_minimum_required(VERSION 3.21)

project(ringstore LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The USB backends and the device selection are usbbench's. They are built from its sources by path, not copied.
get_filename_component(USBBENCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../Protocols/Usb/.tool/usbbench" ABSOLUTE)
get_filename_component(RING_STORE_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/../common" ABSOLUTE)
get_filename_component(COMMON_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
get_filename_component(PERIPHERY_ROOT "${COMMON_ROOT}/../Periphery" ABSOLUTE)

# Libusb.cmake keeps its download in the third_party folder of the directory that includes it. The directory is set to
# usbbench's for the include, so the libusb archive is downloaded and unpacked once, in usbbench's third_party.
set(ringstoreSourceDir "${CMAKE_CURRENT_SOURCE_DIR}")
set(CMAKE_CURRENT_SOURCE_DIR "${USBBENCH_DIR}")
include("${USBBENCH_DIR}/cmake/Libusb.cmake")
set(CMAKE_CURRENT_SOURCE_DIR "${ringstoreSourceDir}")

find_package(Threads REQUIRED)

add_executable(ringstore
	src/CommandLine.cpp
	src/Commands.cpp
	src/Device.cpp
	src/Download.cpp
	src/main.cpp
	"${USBBENCH_DIR}/src/BackendFactory.cpp"
	"${USBBENCH_DIR}/src/BulkLane.cpp"
	"${USBBENCH_DIR}/src/DeviceSelection.cpp"
	"${USBBENCH_DIR}/src/LibUsbBackend.cpp"
)

target_include_directories(ringstore PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
	"${USBBENCH_DIR}/src"
	"${USBBENCH_DIR}/../common"
	"${RING_STORE_COMMON}"
	"${COMMON_ROOT}"
	"${PERIPHERY_ROOT}"
)

target_compile_options(ringstore PRIVATE
	-Wall
	-Wextra
	-Wpedantic
)

target_link_libraries(ringstore PRIVATE ${USBBENCH_LIBUSB_TARGET} Threads::Threads)

if(WIN32)
	target_sources(ringstore PRIVATE "${USBBENCH_DIR}/src/WinUsbBackend.cpp")
	target_link_libraries(ringstore PRIVATE setupapi ole32 winusb)
endif()
