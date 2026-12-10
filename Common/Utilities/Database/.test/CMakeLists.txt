# Host tests of the embedded database: the CRC of the format, the file names, the segment store (with its crash sweep), the B-tree
# (unit, model, corruption and crash sweep). Each Test*.cpp is one executable; the label is Database.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  ../Config.h
  ../Database.h
  ../DatabaseCleaning.h
  ../DatabaseCommit.h
  ../DatabaseCore.h
  ../DatabaseOperations.h
  ../BTree/Node.h
  ../BTree/Overflow.h
  ../BTree/PageCache.h
  ../BTree/ReleaseLedger.h
  ../BTree/Tree.h
  ../Storage/FileAccess.h
  ../Storage/FileNames.h
  ../Storage/Format.h
  ../Storage/SegmentScan.h
  ../Storage/SegmentStore.h
  ../Storage/SegmentTypes.h
  ../Storage/SegmentUsage.h
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
