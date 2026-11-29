# Host tests of the motion blocks: the rate-limit kernel, the rate limiter, the profiles and the online trajectory, with their builder
# error snippets (which must fail to compile with the message of their first line), the wiki snippets and the size tables.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors
  INCLUDES "${VHAL_ROOT}/Common")

vhal_headers(
  ../RateKernel.h ../RateLimiter.h ../ProfileBuilder.h ../ProfileMath.h ../TrapezoidalProfile.h ../SCurveProfile.h
  ../OnlineTrajectory.h ../Profile.h
  INCLUDES "${VHAL_ROOT}/Common")

vhal_check(CheckWikiSnippets.cmake)

vhal_size(SizeProfiles.cmake)
