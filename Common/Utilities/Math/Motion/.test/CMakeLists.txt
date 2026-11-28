# Host tests of the motion blocks: the rate-limit kernel that the rate limiter and the field oriented ramp share.

vhal_test(
  GLOB Test*.cpp
  INCLUDES "${VHAL_ROOT}/Common")
