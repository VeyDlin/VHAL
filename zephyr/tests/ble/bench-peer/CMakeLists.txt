cmake_minimum_required(VERSION 3.20.0)

# The bench peer is plain Zephyr C, with no VHAL code.
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(BleBenchPeerSuite)

add_subdirectory(${ZEPHYR_BASE}/tests/bsim/babblekit babblekit)
target_link_libraries(app PRIVATE babblekit)

zephyr_include_directories(
  ${BSIM_COMPONENTS_PATH}/libUtilv1/src/
  ${BSIM_COMPONENTS_PATH}/libPhyComv1/src/
  )

target_sources(app PRIVATE src/main.c)
