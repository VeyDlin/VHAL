# Measures what the interface costs on a Cortex-M4 and a Cortex-M0+, at -Os, in bytes. Each row is its program minus the baseline program
# (BaselineInterface.cpp), which drives the same fake link with no interface. So a row is the interface's own code and data, and the
# difference of the two rows is what Statistics() adds. Every program is compiled with the ARM compiler at -Os, with -std=c++23,
# -ffunction-sections, -fdata-sections, -fno-exceptions and -fno-rtti, and linked with --gc-sections and the nano and nosys specs. The
# size tool reads text, data and bss. RAM is data plus bss. The script prints a markdown table, then the toolchain and the baseline sizes.
# A row's text and RAM are checked against their limits: a cost above its limit fails the script, and so does a program that does not
# build. The limits are the measured costs of this build, which is deterministic. It prints the VHAL_SKIP marker and passes when the ARM
# compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(tcpipSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeDir "${tcpipSizeDir}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(tcpipArmVersion)
if(tcpipArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the TcpIp size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${tcpipSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(tcpipSizeCpus cortex-m4 cortex-m0plus)

# The rows: the config program's file name in this folder, and its label. Each row is measured against BaselineInterface.cpp.
set(tcpipSizeRows
  "ConfigInterfaceCore|Interface core: SetAddress, Poll with ARP and an echo request, SendIpv4"
  "ConfigInterfaceStatistics|Interface with Statistics(): the core and the 16 counters"
  "ConfigInterfaceUdp|Interface with Udp(4): the core, and the socket calls of open, send, receive and close"
  "ConfigInterfaceUdpStatistics|Interface with Udp(4) and Statistics(): the Udp row, the 16 counters and the 6 UDP counters"
  "ConfigInterfaceTcp|Interface with Tcp(1): the core, and the calls of connect, send, receive and close, with the peer's SYN,ACK and FIN"
  "ConfigInterfaceTcpNoTimeWait|Interface with Tcp(1) and TcpTimeWait(0): the Tcp row without the TIME-WAIT table, which keeps the numbers of the Tcp row before the table"
  "ConfigSocketPort|SocketPort over Tcp(1): open, write, read, close"
  "ConfigSocketListenerPort|SocketListenerPort and SocketPort over Tcp(1) and TcpListeners(1): listen, accept, read, write, close"
  "ConfigInterfaceTcpStatistics|Interface with Tcp(1) and Statistics(): the Tcp row, the 16 counters and the 8 TCP counters, three of them read back"
  "ConfigInterfaceTcpListener|Interface with Tcp(1) and TcpListeners(1): listen, accept, receive, send and close, with a peer that connects and sends a FIN"
  "ConfigInterfaceTcpOutOfOrder|Interface with Tcp(1) and TcpOutOfOrder(4): the Tcp row, with four ranges of out-of-order text for the connection"
  "ConfigInterfaceTcpFourStatic|Interface with Tcp(4) and the rings inside the table: the Tcp row with four slots, each with its two rings of 2048 bytes"
  "ConfigInterfaceTcpFourAllocator|Interface with Tcp(4) and TcpBuffersFromAllocator(): the Tcp row with four slots, the rings from a Memory::Heap of 8192 bytes, and no ring in a free slot"
  "ConfigDnsCore|Interface with Udp(2) and a DnsClient without a cache: the client's start, poll, literal and answer"
  "ConfigDnsCache|Interface with Udp(2) and a DnsClient with a 4-entry cache: the DnsCore row with the cache"
  "ConfigInterfaceDhcp|Interface with Udp(2) and the DHCP client: Start, a Poll, the state and Release"
  "ConfigInterfaceDhcpServer|Interface with Udp(1) and the DHCP server: Start, a Poll, the lease count and Stop")

# The text and RAM limits in bytes of cost, for each row and CPU. A row over its limit fails the script.
set(tcpipLimitText_ConfigInterfaceCore_cortex-m4 3738)
set(tcpipLimitRam_ConfigInterfaceCore_cortex-m4 3160)
set(tcpipLimitText_ConfigInterfaceCore_cortex-m0plus 4106)
set(tcpipLimitRam_ConfigInterfaceCore_cortex-m0plus 3160)
set(tcpipLimitText_ConfigInterfaceStatistics_cortex-m4 3942)
set(tcpipLimitRam_ConfigInterfaceStatistics_cortex-m4 3224)
set(tcpipLimitText_ConfigInterfaceStatistics_cortex-m0plus 4350)
set(tcpipLimitRam_ConfigInterfaceStatistics_cortex-m0plus 3224)
set(tcpipLimitText_ConfigInterfaceUdp_cortex-m4 4914)
set(tcpipLimitRam_ConfigInterfaceUdp_cortex-m4 9364)
set(tcpipLimitText_ConfigInterfaceUdp_cortex-m0plus 5362)
set(tcpipLimitRam_ConfigInterfaceUdp_cortex-m0plus 9364)
set(tcpipLimitText_ConfigInterfaceTcp_cortex-m4 14652)
set(tcpipLimitRam_ConfigInterfaceTcp_cortex-m4 9200)
set(tcpipLimitText_ConfigInterfaceTcp_cortex-m0plus 16432)
set(tcpipLimitRam_ConfigInterfaceTcp_cortex-m0plus 9200)
set(tcpipLimitText_ConfigInterfaceTcpNoTimeWait_cortex-m4 13392)
set(tcpipLimitRam_ConfigInterfaceTcpNoTimeWait_cortex-m4 9088)
set(tcpipLimitText_ConfigInterfaceTcpNoTimeWait_cortex-m0plus 15068)
set(tcpipLimitRam_ConfigInterfaceTcpNoTimeWait_cortex-m0plus 9088)
set(tcpipLimitText_ConfigInterfaceTcpStatistics_cortex-m4 15196)
set(tcpipLimitRam_ConfigInterfaceTcpStatistics_cortex-m4 9304)
set(tcpipLimitText_ConfigInterfaceTcpStatistics_cortex-m0plus 17044)
set(tcpipLimitRam_ConfigInterfaceTcpStatistics_cortex-m0plus 9304)
set(tcpipLimitText_ConfigInterfaceTcpListener_cortex-m4 15732)
set(tcpipLimitRam_ConfigInterfaceTcpListener_cortex-m4 9252)
set(tcpipLimitText_ConfigInterfaceTcpListener_cortex-m0plus 17528)
set(tcpipLimitRam_ConfigInterfaceTcpListener_cortex-m0plus 9252)
set(tcpipLimitText_ConfigInterfaceTcpFourStatic_cortex-m4 14868)
set(tcpipLimitRam_ConfigInterfaceTcpFourStatic_cortex-m4 22364)
set(tcpipLimitText_ConfigInterfaceTcpFourStatic_cortex-m0plus 16680)
set(tcpipLimitRam_ConfigInterfaceTcpFourStatic_cortex-m0plus 22364)
set(tcpipLimitText_ConfigInterfaceTcpFourAllocator_cortex-m4 16544)
set(tcpipLimitRam_ConfigInterfaceTcpFourAllocator_cortex-m4 14644)
set(tcpipLimitText_ConfigInterfaceTcpFourAllocator_cortex-m0plus 18324)
set(tcpipLimitRam_ConfigInterfaceTcpFourAllocator_cortex-m0plus 14644)
set(tcpipLimitText_ConfigInterfaceTcpOutOfOrder_cortex-m4 15424)
set(tcpipLimitRam_ConfigInterfaceTcpOutOfOrder_cortex-m4 9244)
set(tcpipLimitText_ConfigInterfaceTcpOutOfOrder_cortex-m0plus 17368)
set(tcpipLimitRam_ConfigInterfaceTcpOutOfOrder_cortex-m0plus 9244)
set(tcpipLimitText_ConfigDnsCore_cortex-m4 7490)
set(tcpipLimitRam_ConfigDnsCore_cortex-m4 7360)
set(tcpipLimitText_ConfigDnsCore_cortex-m0plus 8234)
set(tcpipLimitRam_ConfigDnsCore_cortex-m0plus 7360)
set(tcpipLimitText_ConfigDnsCache_cortex-m4 7794)
set(tcpipLimitRam_ConfigDnsCache_cortex-m4 7680)
set(tcpipLimitText_ConfigDnsCache_cortex-m0plus 8618)
set(tcpipLimitRam_ConfigDnsCache_cortex-m0plus 7680)
set(tcpipLimitText_ConfigInterfaceUdpStatistics_cortex-m4 5270)
set(tcpipLimitRam_ConfigInterfaceUdpStatistics_cortex-m4 9452)
set(tcpipLimitText_ConfigInterfaceUdpStatistics_cortex-m0plus 5670)
set(tcpipLimitRam_ConfigInterfaceUdpStatistics_cortex-m0plus 9452)
set(tcpipLimitText_ConfigInterfaceDhcp_cortex-m4 9904)
set(tcpipLimitRam_ConfigInterfaceDhcp_cortex-m4 7272)
set(tcpipLimitText_ConfigInterfaceDhcp_cortex-m0plus 10672)
set(tcpipLimitRam_ConfigInterfaceDhcp_cortex-m0plus 7272)
set(tcpipLimitText_ConfigInterfaceDhcpServer_cortex-m4 9596)
set(tcpipLimitRam_ConfigInterfaceDhcpServer_cortex-m4 6148)
set(tcpipLimitText_ConfigInterfaceDhcpServer_cortex-m0plus 10732)
set(tcpipLimitRam_ConfigInterfaceDhcpServer_cortex-m0plus 6148)
set(tcpipLimitText_ConfigSocketPort_cortex-m4 17026)
set(tcpipLimitRam_ConfigSocketPort_cortex-m4 9308)
set(tcpipLimitText_ConfigSocketPort_cortex-m0plus 18826)
set(tcpipLimitRam_ConfigSocketPort_cortex-m0plus 9308)
set(tcpipLimitText_ConfigSocketListenerPort_cortex-m4 19860)
set(tcpipLimitRam_ConfigSocketListenerPort_cortex-m4 9424)
set(tcpipLimitText_ConfigSocketListenerPort_cortex-m0plus 21920)
set(tcpipLimitRam_ConfigSocketListenerPort_cortex-m0plus 9424)

set(tcpipSizeFailures 0)

foreach(cpu IN LISTS tcpipSizeCpus)
  vhalSizeProgram(baselineMeasured Os "${cpu}" "BaselineInterface-${cpu}" "${tcpipSizeDir}/BaselineInterface.cpp")
  if(baselineMeasured STREQUAL "failed")
    math(EXPR tcpipSizeFailures "${tcpipSizeFailures} + 1")
    continue()
  endif()
  string(REPLACE " " ";" baselineParts "${baselineMeasured}")
  list(GET baselineParts 0 baselineText)
  list(GET baselineParts 1 baselineRam)
  message("Baseline BaselineInterface.cpp on ${cpu}: text ${baselineText}, RAM ${baselineRam}")

  foreach(row IN LISTS tcpipSizeRows)
    string(REPLACE "|" ";" rowParts "${row}")
    list(GET rowParts 0 rowId)
    list(GET rowParts 1 rowLabel)

    vhalSizeProgram(configMeasured Os "${cpu}" "${rowId}-${cpu}" "${tcpipSizeDir}/${rowId}.cpp")
    if(configMeasured STREQUAL "failed")
      math(EXPR tcpipSizeFailures "${tcpipSizeFailures} + 1")
      set(tcpipCost_${rowId}_${cpu} "failed")
      continue()
    endif()

    string(REPLACE " " ";" configParts "${configMeasured}")
    list(GET configParts 0 configText)
    list(GET configParts 1 configRam)
    math(EXPR costText "${configText} - ${baselineText}")
    math(EXPR costRam "${configRam} - ${baselineRam}")
    set(tcpipCost_${rowId}_${cpu} "${costText} ${costRam}")

    if(DEFINED tcpipLimitText_${rowId}_${cpu} AND costText GREATER ${tcpipLimitText_${rowId}_${cpu}})
      message("LIMIT EXCEEDED: ${rowId} on ${cpu}: ${costText} bytes of text, the limit is ${tcpipLimitText_${rowId}_${cpu}}")
      math(EXPR tcpipSizeFailures "${tcpipSizeFailures} + 1")
    endif()
    if(DEFINED tcpipLimitRam_${rowId}_${cpu} AND costRam GREATER ${tcpipLimitRam_${rowId}_${cpu}})
      message("LIMIT EXCEEDED: ${rowId} on ${cpu}: ${costRam} bytes of RAM, the limit is ${tcpipLimitRam_${rowId}_${cpu}}")
      math(EXPR tcpipSizeFailures "${tcpipSizeFailures} + 1")
    endif()
  endforeach()
endforeach()

message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")
foreach(row IN LISTS tcpipSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 rowId)
  list(GET rowParts 1 rowLabel)
  set(line "| ${rowLabel}")
  foreach(cpu IN LISTS tcpipSizeCpus)
    if(tcpipCost_${rowId}_${cpu} STREQUAL "failed")
      string(APPEND line " | failed | failed")
    else()
      string(REPLACE " " ";" costParts "${tcpipCost_${rowId}_${cpu}}")
      list(GET costParts 0 costText)
      list(GET costParts 1 costRam)
      string(APPEND line " | ${costText} | ${costRam}")
    endif()
  endforeach()
  string(APPEND line " |")
  message("${line}")
endforeach()

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE toolchainOut
  ERROR_QUIET)
string(REPLACE "\r" "" toolchainOut "${toolchainOut}")
string(REGEX MATCH "^[^\n]*" toolchainLine "${toolchainOut}")
message("Toolchain: ${toolchainLine}")

if(tcpipSizeFailures GREATER 0)
  message(FATAL_ERROR "${tcpipSizeFailures} row(s) did not build or exceeded a limit")
endif()
