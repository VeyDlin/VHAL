# Host tests of the VUB core, the builder error snippets, the header check and the size table. The include roots of every test are the
# ones of the core's test script, in its order: Common, this folder, the adapter shim, Periphery. The two tests that run the real USB
# functions take the USB folder's shim and folder first, then the USB common folder and the demo application folder.
#
# The PC links differ per system. Windows links the WinUSB, HID and socket libraries; Linux links libusb-1.0 for the bulk and wiki
# tests and pthread for the concurrency tests. Other systems link no extra library.

set(vubIncludes
  "${VHAL_ROOT}/Common"
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
  "${VHAL_ROOT}/Periphery")

set(vubUsbFolder "${VHAL_ROOT}/Common/Protocols/Usb")
set(vubUsbIncludes
  "${vubUsbFolder}/.test/shim"
  "${vubUsbFolder}/.test"
  "${vubUsbFolder}/.tool/common"
  "${VHAL_ROOT}/.demo/STM32G4/Application"
  ${vubIncludes})

# The tests that define the System functions themselves take the declaration shim of this folder instead of the adapter shim: the ring
# headers include the umbrella header, and the adapter shim would define the same functions a second time.
set(vubOwnSystemIncludes
  "${CMAKE_CURRENT_SOURCE_DIR}/declare"
  ${vubIncludes})

set(vubOwnSystemTests
  TestVubMemory.cpp
  TestVubStackMinimal.cpp
  TestVubStackStarvation.cpp
  TestVubStorage.cpp)

set(vubUsbFound TRUE)

if(WIN32)
  set(vubBulkLibs winusb setupapi cfgmgr32)
  set(vubHidLibs hid setupapi)
  set(vubTcpLibs ws2_32)
  set(vubWikiLibs ws2_32 setupapi cfgmgr32 winusb hid)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_library(vubUsbLibrary NAMES usb-1.0)
  find_path(vubUsbInclude NAMES libusb-1.0/libusb.h)
  if(NOT vubUsbLibrary OR NOT vubUsbInclude)
    set(vubUsbFound FALSE)
  endif()

  set(vubBulkLibs usb-1.0)
  set(vubWikiLibs usb-1.0)
  set(vubThreadLibs pthread)
endif()

# A test that needs a library the system lacks is reported as skipped, with the marker the other skips use.
function(vubSkipHostTest source)
  get_filename_component(stem "${source}" NAME_WE)
  set(testName "${VHAL_MODULE_LABEL}.${stem}")

  add_test(
    NAME "${testName}"
    COMMAND "${CMAKE_COMMAND}" -E echo "VHAL_SKIP: libusb-1.0 (the library and libusb-1.0/libusb.h) is not installed")
  set_tests_properties("${testName}" PROPERTIES LABELS "${VHAL_MODULE_LABEL};host" SKIP_REGULAR_EXPRESSION "VHAL_SKIP:")
endfunction()

set(vubPlainTests
  TestVubAddressContract.cpp
  TestVubAddressBlocks.cpp
  TestVubAddressFuzz.cpp
  TestVubAddressStack.cpp
  TestVubAddressWire.cpp
  TestVubBusEcho.cpp
  TestVubBusLine.cpp
  TestVubRing.cpp
  TestVubTreeFour.cpp
  TestVubTtlPing.cpp
  TestVubPeerRef.cpp
  TestVubPeerTable.cpp
  TestVubRouteTable.cpp
  TestVubPortBuilder.cpp
  TestVubPortChain.cpp
  TestVubStackPorts.cpp
  TestVubStagedPeer.cpp
  TestVubBuilder.cpp
  TestVubBuiltInsPeers.cpp
  TestVubBleLink.cpp
  TestVubConnectionIsPeer.cpp
  TestVubBulkLink.cpp
  TestVubCdcLink.cpp
  TestVubCobs.cpp
  TestVubConcepts.cpp
  TestVubConfigured.cpp
  TestVubCrcChain.cpp
  TestVubCrcWiki.cpp
  TestVubCrcWire.cpp
  TestVubDeliverUp.cpp
  TestVubFraming.cpp
  TestVubFramingSize.cpp
  TestVubFramingStacks.cpp
  TestVubFramingWiki.cpp
  TestVubGap.cpp
  TestVubGathered.cpp
  TestVubHidLink.cpp
  TestVubHidReport.cpp
  TestVubI2cDoubles.cpp
  TestVubI2cMasterBus.cpp
  TestVubI2cMasterLink.cpp
  TestVubI2cSlaveLink.cpp
  TestVubI2cLinkChain.cpp
  TestVubKeepAlive.cpp
  TestVubLengthPrefix.cpp
  TestVubLengthPrefixSpans.cpp
  TestVubLinkLoss.cpp
  TestVubLinkState.cpp
  TestVubLoopback.cpp
  TestVubMemory.cpp
  TestVubMetaPeer.cpp
  TestVubMetaSend.cpp
  TestVubNoPeerReply.cpp
  TestVubOutage.cpp
  TestVubPcRelease.cpp
  TestVubPcSerial.cpp
  TestVubPeerDown.cpp
  TestVubReceiver.cpp
  TestVubReceiveSpans.cpp
  TestVubReliableAddressed.cpp
  TestVubReliableBoot.cpp
  TestVubReliableClock.cpp
  TestVubReliableDelivery.cpp
  TestVubReliableFaults.cpp
  TestVubReliableInOrder.cpp
  TestVubReliableLink.cpp
  TestVubReliablePeers.cpp
  TestVubReliableRejoin.cpp
  TestVubReliableReplay.cpp
  TestVubReliableRestart.cpp
  TestVubReliableSession.cpp
  TestVubReliableSessionless.cpp
  TestVubReliableSyncReset.cpp
  TestVubReliableWiki.cpp
  TestVubReliableWire.cpp
  TestVubReliableWindowOne.cpp
  TestVubRequestsBody.cpp
  TestVubBodyWidths.cpp
  TestVubRequestsCancel.cpp
  TestVubRequestsCommands.cpp
  TestVubRequestsEvents.cpp
  TestVubRequestsHandlers.cpp
  TestVubRequestsHealth.cpp
  TestVubRequestsLayerWiki.cpp
  TestVubRequestsMix.cpp
  TestVubRequestsModel.cpp
  TestVubRequestsNoBodyCall.cpp
  TestVubRequestsPath.cpp
  TestVubRequestsPeers.cpp
  TestVubRequestsPing.cpp
  TestVubRequestsRequester.cpp
  TestVubRequestsResponder.cpp
  TestVubRequestsWiki.cpp
  TestVubRequestsWire.cpp
  TestVubTransferWire.cpp
  TestVubTransfer.cpp
  TestVubTransferDirection.cpp
  TestVubTransferCrc.cpp
  TestVubFileTransfer.cpp
  TestVubDirectorySource.cpp
  TestVubFileDownload.cpp
  TestVubFileSystemSource.cpp
  TestVubFileService.cpp
  TestVubReadAheadSource.cpp
  TestVubWriteBehindSink.cpp
  TestVubTransferCommit.cpp
  TestVubDownload.cpp
  TestVubDownloadChain.cpp
  TestVubDownloadReceive.cpp
  TestVubDownloadModel.cpp
  TestVubDownloadStall.cpp
  TestVubDownloadResume.cpp
  TestVubDownloadRestart.cpp
  TestVubDownloadBinding.cpp
  TestVubDownloadTicket.cpp
  TestVubUploadSend.cpp
  TestVubUploadReceive.cpp
  TestVubUploadModelInOrder.cpp
  TestVubUploadModelReordering.cpp
  TestVubUploadModelMixedInOrder.cpp
  TestVubUploadModelMixedReordering.cpp
  TestVubUploadModelSingle.cpp
  TestVubUploadModelCrc.cpp
  TestVubUploadShape.cpp
  TestVubStack.cpp
  TestVubStackBulk.cpp
  TestVubStackCounters.cpp
  TestVubStackLayers.cpp
  TestVubStackMinimal.cpp
  TestVubStackOwned.cpp
  TestVubStackStarvation.cpp
  TestVubSteps.cpp
  TestVubStorage.cpp
  TestVubTestKitWiki.cpp
  TestVubTransform.cpp
  TestVubUartLink.cpp
  TestVubWikiExamples.cpp)

foreach(vubTest IN LISTS vubPlainTests)
  if(vubTest IN_LIST vubOwnSystemTests)
    vhal_test(${vubTest} INCLUDES ${vubOwnSystemIncludes})
  else()
    vhal_test(${vubTest} INCLUDES ${vubIncludes})
  endif()
endforeach()

vhal_test(TestVubLinkUsb.cpp INCLUDES ${vubUsbIncludes})
vhal_test(TestVubLinkWiki.cpp INCLUDES ${vubUsbIncludes})
if(vubUsbFound)
  vhal_test(TestVubPcBulk.cpp INCLUDES ${vubIncludes} LIBS ${vubBulkLibs})
  vhal_test(TestVubPcWiki.cpp INCLUDES ${vubIncludes} LIBS ${vubWikiLibs})
else()
  vubSkipHostTest(TestVubPcBulk.cpp)
  vubSkipHostTest(TestVubPcWiki.cpp)
endif()

vhal_test(TestVubPcHid.cpp INCLUDES ${vubIncludes} LIBS ${vubHidLibs})
vhal_test(TestVubPcHidRelease.cpp INCLUDES ${vubIncludes} LIBS ${vubHidLibs})
vhal_test(TestVubPcTcp.cpp INCLUDES ${vubIncludes} LIBS ${vubTcpLibs})
vhal_test(TestVubPcTcpReliable.cpp INCLUDES ${vubIncludes} LIBS ${vubTcpLibs})
vhal_test(TestVubRequestsConcurrent.cpp INCLUDES ${vubOwnSystemIncludes} LIBS ${vubThreadLibs} THREADS)
vhal_test(TestVubRequestsQueue.cpp INCLUDES ${vubOwnSystemIncludes} LIBS ${vubThreadLibs} THREADS)
vhal_test(TestVubStackConcurrent.cpp INCLUDES ${vubOwnSystemIncludes} LIBS ${vubThreadLibs} THREADS)

vhal_declared(Test*.cpp
  ${vubPlainTests}
  TestVubLinkUsb.cpp
  TestVubLinkWiki.cpp
  TestVubPcBulk.cpp
  TestVubPcHid.cpp
  TestVubPcHidRelease.cpp
  TestVubPcTcp.cpp
  TestVubPcTcpReliable.cpp
  TestVubPcWiki.cpp
  TestVubRequestsConcurrent.cpp
  TestVubRequestsQueue.cpp
  TestVubStackConcurrent.cpp)

# The shim comes first: the ring headers include VHAL.h, which the umbrella of Periphery cannot resolve without a port configuration.
vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

set(vubHeaderDir "${VHAL_ROOT}/Common/Protocols/Vub")
file(GLOB vubHeaders "${vubHeaderDir}/*.h")
foreach(vubFolder IN ITEMS Address TestKit Link Framing Transform Engine Layer PC Requests Files)
  file(GLOB vubFolderHeaders "${vubHeaderDir}/${vubFolder}/*.h")
  list(APPEND vubHeaders ${vubFolderHeaders})
endforeach()
list(SORT vubHeaders)

vhal_headers(
  ${vubHeaders}
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery")

vhal_size(size/Size.cmake FORBID abort "__throw_*")

vhal_tool_test(../.tool/board)
