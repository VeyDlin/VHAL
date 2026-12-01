# Host tests of the robotics blocks: the differential drive odometry, with its wiki snippets and its size table.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  ../Arm/Arm.h
  ../Mobile/DifferentialDrive.h
  ../Spline/Quintic.h
  ../Spline/Thomas.h
  ../Spline/Cubic.h
  ../Path/Path.h
  ../Path/PurePursuit.h
  ../Path/Stanley.h
  ../Control/Impedance.h
  ../Point.h
  ../Pose.h
  INCLUDES "${VHAL_ROOT}/Common")

vhal_check(../../Filter/.test/CheckWikiSnippets.cmake ARGS Robotics)

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_size(Size.cmake)
