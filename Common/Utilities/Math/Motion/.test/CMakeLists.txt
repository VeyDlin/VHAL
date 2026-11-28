# Host tests of the motion blocks: the rate-limit kernel that the rate limiter and the field oriented ramp share, and the rate limiter.
# The builder error snippets must fail to compile with the message of their first line.

vhal_test(
  GLOB Test*.cpp
  INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors
  INCLUDES "${VHAL_ROOT}/Common")

vhal_check(CheckWikiSnippets.cmake)
