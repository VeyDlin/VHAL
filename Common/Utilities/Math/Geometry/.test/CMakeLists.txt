# Host tests of the quaternion, the rotation matrix and the SO(3) functions, the ZYX Euler angles, and the compile-fail snippet of the scalar types.

vhal_test(GLOB Test*.cpp INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(Fail INCLUDES "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)

vhal_headers(
  ../Quaternion.h
  ../Rotation.h
  ../Euler.h
  INCLUDES "${VHAL_ROOT}/Common")
