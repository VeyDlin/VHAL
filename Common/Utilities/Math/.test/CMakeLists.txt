# Host tests of the math helpers that are not part of a sub-module (interpolation, random numbers, the trigonometric functions, the
# setter checks of Setters.h, the sign of MathUtilities.h and the turn wrap of Turns.h). Each
# Test*.cpp file is one executable, built with the Common include root. The C++ blocks of Trig.md are compiled by the Filter folder's
# CheckWikiSnippets.cmake, which takes a page of this folder by its file name.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_check(../Filter/.test/CheckWikiSnippets.cmake ARGS ConstexprMath.md)

vhal_check(../Filter/.test/CheckWikiSnippets.cmake ARGS Trig.md)

vhal_check(../Filter/.test/CheckWikiSnippets.cmake ARGS Setters.md)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Setters.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_check(../Filter/.test/CheckWikiSnippets.cmake ARGS Turns.md)

vhal_check(../Filter/.test/CheckWikiSnippets.cmake ARGS TurnTrig.md)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Turns.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/TurnTrig.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Finite.h"
  INCLUDES
    "${VHAL_ROOT}/Common")
