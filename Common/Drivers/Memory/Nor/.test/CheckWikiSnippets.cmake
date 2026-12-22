# Compiles every ```cpp block of a flash wiki page, or of every page of a wiki folder, as its own translation unit, with the host compiler
# and the warnings of the device flags, syntax only. The last argument names the page or the folder under .wiki/, for example
# Common/Drivers/Memory/Nor (every page of the folder) or Common/Drivers/Memory/BlockDevice/RawFlash.md (one page). A block must be complete
# on its own: its includes, its names and its static_asserts. Blocks that are not C++ use a ```text fence and are not compiled. The
# script fails when a block does not compile, or when a page has no C++ block. The inputs are VHAL_CXX (the host compiler), VHAL_ROOT
# and VHAL_WORK_DIR (a folder for the blocks).
cmake_minimum_required(VERSION 3.25)

math(EXPR lastArgIndex "${CMAKE_ARGC} - 1")
set(target "${CMAKE_ARGV${lastArgIndex}}")

file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(wikiRoot "${VHAL_ROOT}/.wiki")
if(target MATCHES "\\.md$")
  set(pages "${wikiRoot}/${target}")
else()
  file(GLOB_RECURSE pages "${wikiRoot}/${target}/*.md")
  list(SORT pages)
endif()

# A block file is named by its page and its block number. The work folder belongs to this one call, so the name needs no part of the
# target. Two pages of one call must not share a name, or one would overwrite the other's blocks: the check stops when they do.
set(snippetCount 0)
set(failures 0)
set(pageNames "")

# The include roots of a module that needs its own shim, given by INCLUDES of vhal_check(). Empty for the other modules.
set(extraIncludeArgs "")
foreach(extraRoot IN LISTS VHAL_EXTRA_INCLUDES)
  list(APPEND extraIncludeArgs -I "${extraRoot}")
endforeach()

foreach(page IN LISTS pages)
  get_filename_component(pageName "${page}" NAME_WE)
  if(pageName IN_LIST pageNames)
    message(FATAL_ERROR "two pages of ${target} are named ${pageName}.md")
  endif()
  list(APPEND pageNames "${pageName}")

  # The text is cut one line at a time: a page's text is not split into a list, because the list would not keep its lines apart when
  # they hold quotes and brackets.
  file(READ "${page}" pageText)

  set(inBlock OFF)
  set(blockCount 0)
  set(blockText "")
  while(NOT pageText STREQUAL "")
    string(FIND "${pageText}" "\n" lineEnd)
    if(lineEnd EQUAL -1)
      set(pageLine "${pageText}")
      set(pageText "")
    else()
      string(SUBSTRING "${pageText}" 0 ${lineEnd} pageLine)
      math(EXPR restStart "${lineEnd} + 1")
      string(SUBSTRING "${pageText}" ${restStart} -1 pageText)
    endif()

    if(pageLine STREQUAL "```cpp")
      set(inBlock ON)
      math(EXPR blockCount "${blockCount} + 1")
      set(blockText "")
    elseif(pageLine STREQUAL "```")
      if(inBlock)
        file(WRITE "${VHAL_WORK_DIR}/${pageName}-${blockCount}.cpp" "${blockText}")
      endif()
      set(inBlock OFF)
    elseif(inBlock)
      set(blockText "${blockText}${pageLine}\n")
    endif()
  endwhile()

  if(blockCount EQUAL 0)
    message("NO C++ BLOCK: ${pageName}.md")
    math(EXPR failures "${failures} + 1")
    continue()
  endif()

  foreach(index RANGE 1 ${blockCount})
    math(EXPR snippetCount "${snippetCount} + 1")
    set(snippet "${VHAL_WORK_DIR}/${pageName}-${index}.cpp")

    execute_process(
      COMMAND "${VHAL_CXX}" -std=c++23 -fsyntax-only -Wall -Wextra -Werror -Wconversion -fno-exceptions -fno-rtti
        -I "${VHAL_ROOT}/.test/shim"
        -I "${VHAL_ROOT}/Periphery"
        -I "${VHAL_ROOT}/Common"
        ${extraIncludeArgs}
        "${snippet}"
      RESULT_VARIABLE compileResult
      ERROR_VARIABLE compileErr
      OUTPUT_QUIET)

    if(NOT compileResult EQUAL 0)
      message("${compileErr}")
      message("SNIPPET FAILED: ${pageName}.md, C++ block ${index}")
      math(EXPR failures "${failures} + 1")
    endif()
  endforeach()
endforeach()

if(failures GREATER 0)
  message(FATAL_ERROR "${failures} wiki snippet check(s) failed for ${target}")
endif()

message("all ${snippetCount} wiki snippets of ${target} compile")
