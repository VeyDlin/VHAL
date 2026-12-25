# Root of the VHAL test project. It adds the .test folder of every module under Common and Periphery, so that each module declares
# its own tests and the whole set is built and run as one CTest project. The vendor folders of the ports and the FreeRTOS kernel
# are not searched: they are large and hold no tests.

cmake_minimum_required(VERSION 3.25)

project(VhalTest LANGUAGES CXX)

enable_testing()

get_filename_component(VHAL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(VHAL_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

set(VHAL_ARM_CXX "arm-none-eabi-g++" CACHE String "The ARM compiler of the size tests; GCC 14 or newer")
set(VHAL_ARM_SIZE "arm-none-eabi-size" CACHE String "The size tool that reads the ARM images")
set(VHAL_ARM_NM "" CACHE String "The nm tool that reads the ARM objects; empty derives it from VHAL_ARM_CXX")
option(VHAL_SANITIZE "Builds the host tests with the address and undefined-behaviour sanitizers" OFF)
option(VHAL_SANITIZE_THREAD "Builds the host tests that are marked THREADS with the thread sanitizer" OFF)

find_package(Threads REQUIRED)

# The nm tool is the compiler's neighbour: arm-none-eabi-g++ gives arm-none-eabi-nm, and the .exe suffix is kept.
if(VHAL_ARM_NM STREQUAL "")
  string(REGEX REPLACE "g\\+\\+(-[0-9.]+)?(\\.exe)?$" "nm" derivedArmNm "${VHAL_ARM_CXX}")
  if(VHAL_ARM_CXX MATCHES "\\.exe$")
    string(APPEND derivedArmNm ".exe")
  endif()
  set(VHAL_ARM_NM "${derivedArmNm}")
endif()

# The sanitizer flags of the host tests. The compiler must build and run a sanitized program; a compiler without the runtime stops
# the configure here, so an explicit request for sanitizers never runs without them. A sanitizer report exits with 1 (the address
# and undefined-behaviour runs) or with 66 (the thread sanitizer), and it fails the test, which is what the environment of each test asks for.
if(VHAL_SANITIZE AND VHAL_SANITIZE_THREAD)
  message(FATAL_ERROR "VHAL_SANITIZE and VHAL_SANITIZE_THREAD cannot be set together: the two sanitizers do not run in one program.")
endif()

set(VHAL_SANITIZE_FLAGS "")
set(VHAL_SANITIZER_ENVIRONMENT "")
if(VHAL_SANITIZE)
  # GCC's null, nonnull-attribute and returns-nonnull-attribute checks turn off the folding of null-pointer comparisons, so a
  # compile-time check that a function given as a template argument is not null stops being a constant expression. They are left
  # out; a null dereference still stops the test through the address sanitizer.
  set(VHAL_SANITIZE_FLAGS
    -fsanitize=address,undefined
    -fno-sanitize=null,nonnull-attribute,returns-nonnull-attribute
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer)
  set(VHAL_SANITIZER_ENVIRONMENT
    "ASAN_OPTIONS=exitcode=1:detect_leaks=1"
    "UBSAN_OPTIONS=exitcode=1:halt_on_error=1:print_stacktrace=1")
  set(vhalSanitizerKind "address,undefined")
  set(vhalSanitizerOption "VHAL_SANITIZE")
elseif(VHAL_SANITIZE_THREAD)
  # The thread sanitizer runs with halt_on_error, so the first report stops the test, and exits with 66, which fails it.
  # GCC warns that the thread sanitizer does not model atomic_thread_fence (-Wtsan, as an error with -Werror). The frame collector of Fft
  # (Common/Utilities/Math/Fft/FrameCollector.h) uses fences, so the warning is turned off here. An access that only a fence orders is
  # reported as a race, so such code must also order its accesses with release and acquire, as the frame collector does.
  set(VHAL_SANITIZE_FLAGS
    -fsanitize=thread
    -fno-omit-frame-pointer
    -Wno-tsan)
  set(VHAL_SANITIZER_ENVIRONMENT
    "TSAN_OPTIONS=halt_on_error=1:exitcode=66:suppressions=${VHAL_TEST_DIR}/ThreadSanitizerSuppressions.txt")
  set(vhalSanitizerKind "thread")
  set(vhalSanitizerOption "VHAL_SANITIZE_THREAD")
endif()

if(VHAL_SANITIZE OR VHAL_SANITIZE_THREAD)
  try_run(
    vhalProbeRun
    vhalProbeBuild
    "${CMAKE_BINARY_DIR}/sanitizer-probe"
    "${CMAKE_CURRENT_SOURCE_DIR}/SanitizerProbe.cpp"
    CMAKE_FLAGS "-DCMAKE_CXX_FLAGS=-fsanitize=${vhalSanitizerKind}"
    LINK_OPTIONS -fsanitize=${vhalSanitizerKind}
    COMPILE_OUTPUT_VARIABLE vhalProbeCompileOutput
    RUN_OUTPUT_VARIABLE vhalProbeRunOutput)

  if(NOT vhalProbeBuild OR NOT vhalProbeRun EQUAL 0)
    message(FATAL_ERROR
      "${vhalSanitizerOption}: the compiler \"${CMAKE_CXX_COMPILER}\" cannot build and run a program with -fsanitize=${vhalSanitizerKind}. "
      "The cause is either a missing sanitizer runtime (the MinGW toolchain has none) or a run that the kernel stops, such as "
      "\"unexpected memory mapping\" with a high vm.mmap_rnd_bits (the thread sanitizer; see the wiki's Sanitizers section). "
      "Run ./test.cmd without the sanitizer option, set CXX to a GCC 14 or newer compiler with the runtime, or lower the entropy. "
      "The probe output follows.\n${vhalProbeCompileOutput}${vhalProbeRunOutput}")
  endif()
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(VhalTest.cmake)


# Finds the module folders under startDir: a folder that holds a .test folder with a CMakeLists.txt. The walk does not enter the
# .tool folders, the hidden folders or the vendor folders.
function(vhalFindModules startDir resultVar)
  set(queue "${startDir}")
  set(found "")

  list(LENGTH queue queueCount)
  while(queueCount GREATER 0)
    list(POP_FRONT queue dir)

    if(EXISTS "${dir}/.test/CMakeLists.txt")
      file(RELATIVE_PATH relativeDir "${VHAL_ROOT}" "${dir}")
      list(APPEND found "${relativeDir}")
    endif()

    file(GLOB children LIST_DIRECTORIES true "${dir}/*")
    foreach(child IN LISTS children)
      if(NOT IS_DIRECTORY "${child}")
        continue()
      endif()

      get_filename_component(childName "${child}" NAME)
      string(SUBSTRING "${childName}" 0 1 firstChar)
      if(firstChar STREQUAL ".")
        continue()
      endif()

      file(RELATIVE_PATH relativeChild "${VHAL_ROOT}" "${child}")
      if(relativeChild MATCHES "^Periphery/Adapter/Port/[^/]+/[^/]+/Drivers$")
        continue()
      endif()
      if(relativeChild STREQUAL "Periphery/OS/Port/FreeRTOS/Kernel")
        continue()
      endif()

      list(APPEND queue "${child}")
    endforeach()

    list(LENGTH queue queueCount)
  endwhile()

  set(${resultVar} "${found}" PARENT_SCOPE)
endfunction()


# The label of one module: its folder name, or the shortest path tail that no other module has the same tail of. The modules are
# relative paths from the repository root, all of them given in allModules.
function(vhalModuleLabel modulePath allModules resultVar)
  string(REPLACE "/" ";" moduleParts "${modulePath}")
  list(LENGTH moduleParts partCount)

  foreach(depth RANGE 1 ${partCount})
    math(EXPR tailStart "${partCount} - ${depth}")
    list(SUBLIST moduleParts ${tailStart} ${depth} tailParts)
    list(JOIN tailParts "/" tail)

    set(clash OFF)
    foreach(other IN LISTS allModules)
      if(other STREQUAL modulePath)
        continue()
      endif()

      string(REPLACE "/" ";" otherParts "${other}")
      list(LENGTH otherParts otherCount)
      if(otherCount LESS depth)
        continue()
      endif()

      math(EXPR otherStart "${otherCount} - ${depth}")
      list(SUBLIST otherParts ${otherStart} ${depth} otherTailParts)
      list(JOIN otherTailParts "/" otherTail)
      if(otherTail STREQUAL tail)
        set(clash ON)
      endif()
    endforeach()

    if(NOT clash)
      set(${resultVar} "${tail}" PARENT_SCOPE)
      return()
    endif()
  endforeach()

  set(${resultVar} "${modulePath}" PARENT_SCOPE)
endfunction()


vhalFindModules("${VHAL_ROOT}/Common" commonModules)
vhalFindModules("${VHAL_ROOT}/Periphery" peripheryModules)
vhalFindModules("${VHAL_ROOT}/zephyr" zephyrModules)
set(moduleList ${commonModules} ${peripheryModules} ${zephyrModules})
list(SORT moduleList)

foreach(relativeModule IN LISTS moduleList)
  vhalModuleLabel("${relativeModule}" "${moduleList}" VHAL_MODULE_LABEL)
  add_subdirectory("${VHAL_ROOT}/${relativeModule}/.test" "${CMAKE_BINARY_DIR}/modules/${relativeModule}")
endforeach()

# The frame's own self-test, under the label Frame. The .test folder is hidden, so the walk above does not find it.
set(VHAL_MODULE_LABEL "Frame")
add_subdirectory("${VHAL_TEST_DIR}/self" "${CMAKE_BINARY_DIR}/frame/self")

# The executable of each host test, one <test name>=<target> line. Run.cmake reads it to build the selected tests.
get_property(vhalHostTargets GLOBAL PROPERTY VHAL_HOST_TARGETS)
list(JOIN vhalHostTargets "\n" vhalHostTargetText)
file(WRITE "${CMAKE_BINARY_DIR}/HostTargets.txt" "${vhalHostTargetText}\n")

# The executable of each host test, one <test name>=<executable path> line. Run.cmake reads it after a failed build, to remove the
# executable of a target that did not build. The path is generated at generate time, when the target's file name is known.
get_property(vhalHostExecutables GLOBAL PROPERTY VHAL_HOST_EXECUTABLES)
list(JOIN vhalHostExecutables "\n" vhalHostExecutableText)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/HostTargetFiles.txt" CONTENT "${vhalHostExecutableText}\n")
