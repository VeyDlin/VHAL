# Host tests of the record log: the on-flash format and its CRC, the write and read paths on a W25Q16JV model, recovery from a power cut
# before every write and inside each program, and the statistics on the simulated clock with the erase-ahead overlap. Each Test*.cpp is one
# executable; the label is RecordLog. The model is the SPI NOR chip model of the NOR folder, and the driver is the SPI NOR driver.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/Nor/.test"
    "${VHAL_ROOT}/Common/Utilities/Database/RecordLog/.tool/common"
    "${VHAL_ROOT}/Common/Utilities/Database/RecordLog/.tool/logdump/src"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -Wconversion)

vhal_headers(
  ../Format.h
  ../Log.h
  ../.tool/common/LogDownloadProtocol.h
  ../.tool/common/SensorRecord.h
  ../.tool/logdump/src/LogImage.h
  ../.tool/logdump/src/Progress.h
  ../.tool/logdump/src/StreamSync.h
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/Nor/.test"
    "${VHAL_ROOT}/Common/Utilities/Database/RecordLog/.tool/common"
    "${VHAL_ROOT}/Common/Utilities/Database/RecordLog/.tool/logdump/src"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -Wconversion)

# The size of the log on a Cortex-M4 and a Cortex-M0+: each probe's cost over the baseline, without and with the statistics.
vhal_size(size/Size.cmake)

# The wiki snippet check of the record log page: every C++ block compiles as its own translation unit.
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Utilities/Database/RecordLog/Readme.md)
