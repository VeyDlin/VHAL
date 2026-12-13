# Measures what each MQTT module costs on a Cortex-M4 and a Cortex-M0+, at -Os, in bytes. The client rows are programs over the fake transport,
# and their baseline (BaselineClient.cpp) is the same fake with no MQTT. The broker rows are programs over the fake listener, and their baseline
# (BaselineBroker.cpp) is that fake with no MQTT. Each row is its program minus its baseline, so the cost of a row includes the core of its
# module kind, and the cost of one module is the difference of two rows (the module's row minus the core row).
# Every program is compiled with the ARM compiler at -Os with -std=c++23, -ffunction-sections, -fdata-sections, -fno-exceptions and
# -fno-rtti, and linked with --gc-sections and the nano and nosys specs. The size tool reads text, data and bss. RAM is data plus bss.
# The script prints a markdown table of the costs, then the toolchain and the baseline sizes. A row's text and RAM are checked against
# their limits: a cost above its limit fails the script, and so does a program that does not build. The limits are the measured costs of
# this build, which is deterministic. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(mqttSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeDir "${mqttSizeDir}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(mqttArmVersion)
if(mqttArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the MQTT size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${mqttSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(mqttSizeCpus cortex-m4 cortex-m0plus)

# The rows: the id (the key of the limits), the label, the baseline source and its flags, and the configuration source and its flags,
# separated by bars. The flags are the defines of the row. Every flag is off in the core row of its module kind.
set(mqttSizeRows
  "clientCore|Client core: connect, QoS 0 publish, keep-alive, Poll|BaselineClient.cpp||ConfigClient.cpp|"
  "clientSubscriptions|Core + subscriptions (4 entries, filter length 32)|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_SUBSCRIPTIONS=1"
  "clientQualityOne|Core + QoS 1|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_QUALITY=1"
  "clientQualityTwo|Core + QoS 2|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_QUALITY=2"
  "clientStore|Core + QoS 1 + MemorySessionStore|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_QUALITY=1 -DSIZE_STORE=1"
  "clientReconnect|Core + reconnect|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_RECONNECT=1"
  "clientEverything|Everything on (subscriptions, QoS 2, MemorySessionStore, reconnect)|BaselineClient.cpp||ConfigClient.cpp|-DSIZE_SUBSCRIPTIONS=1 -DSIZE_QUALITY=2 -DSIZE_STORE=1 -DSIZE_RECONNECT=1"
  "client5Core|MQTT 5.0 client core: connect, QoS 0 publish, keep-alive, Poll|BaselineClient5.cpp||ConfigClient5.cpp|"
  "client5Everything|MQTT 5.0 client everything on (subscriptions, QoS 2 with publish properties, MemorySessionStore, reconnect)|BaselineClient5.cpp||ConfigClient5.cpp|-DSIZE_SUBSCRIPTIONS=1 -DSIZE_QUALITY=2 -DSIZE_STORE=1 -DSIZE_RECONNECT=1 -DSIZE_PROPERTIES=1"
  "client5TopicAliases|MQTT 5.0 client core with TopicAliases(4, 4): the CONNECT carries Topic Alias Maximum, and the QoS 0 publish takes its aliases|BaselineClient5.cpp||ConfigClient5.cpp|-DSIZE_TOPIC_ALIAS=1"
  "brokerCore|Broker core: 4 clients, pool of 16, QoS 0|BaselineBroker.cpp||ConfigBroker.cpp|"
  "brokerRetained|Core + retained (MemoryRetainedStore)|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_RETAINED=1"
  "brokerWill|Core + will|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_WILL=1"
  "brokerQualityOne|Core + QoS 1|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_QUALITY=1"
  "brokerQualityTwo|Core + QoS 2|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_QUALITY=2"
  "brokerAuthorization|Core + StaticCredentials + TopicPrefixAuthorizer|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_AUTHORIZATION=1"
  "brokerSession|Core + MemoryBrokerSessionStore|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_SESSION=1"
  "brokerExpiry|Core + session store + SessionExpiry|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_EXPIRY=1"
  "brokerCap|Core + per-client cap with GuaranteeRestore()|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_CAP=1"
  "brokerEverything|Everything on (retained, will, QoS 2, authorization, session store with expiry, cap)|BaselineBroker.cpp||ConfigBroker.cpp|-DSIZE_RETAINED=1 -DSIZE_WILL=1 -DSIZE_QUALITY=2 -DSIZE_AUTHORIZATION=1 -DSIZE_EXPIRY=1 -DSIZE_CAP=1")

# The text and RAM limits in bytes of cost, for each row and CPU: the measured costs of this build, which is deterministic. A row over its
# limit fails the script.

# Client: the core, then each module's row.
set(mqttLimitText_clientCore_cortex-m4 3397)
set(mqttLimitRam_clientCore_cortex-m4 576)
set(mqttLimitText_clientCore_cortex-m0plus 3549)
set(mqttLimitRam_clientCore_cortex-m0plus 576)
set(mqttLimitText_clientSubscriptions_cortex-m4 5865)
set(mqttLimitRam_clientSubscriptions_cortex-m4 792)
set(mqttLimitText_clientSubscriptions_cortex-m0plus 6025)
set(mqttLimitRam_clientSubscriptions_cortex-m0plus 792)
set(mqttLimitText_clientQualityOne_cortex-m4 4389)
set(mqttLimitRam_clientQualityOne_cortex-m4 596)
set(mqttLimitText_clientQualityOne_cortex-m0plus 4577)
set(mqttLimitRam_clientQualityOne_cortex-m0plus 596)
set(mqttLimitText_clientQualityTwo_cortex-m4 5109)
set(mqttLimitRam_clientQualityTwo_cortex-m4 608)
set(mqttLimitText_clientQualityTwo_cortex-m0plus 5233)
set(mqttLimitRam_clientQualityTwo_cortex-m0plus 608)
set(mqttLimitText_clientStore_cortex-m4 5080)
set(mqttLimitRam_clientStore_cortex-m4 1180)
set(mqttLimitText_clientStore_cortex-m0plus 5376)
set(mqttLimitRam_clientStore_cortex-m0plus 1180)
set(mqttLimitText_clientReconnect_cortex-m4 3788)
set(mqttLimitRam_clientReconnect_cortex-m4 672)
set(mqttLimitText_clientReconnect_cortex-m0plus 3932)
set(mqttLimitRam_clientReconnect_cortex-m0plus 672)
set(mqttLimitText_clientEverything_cortex-m4 8972)
set(mqttLimitRam_clientEverything_cortex-m4 1492)
set(mqttLimitText_clientEverything_cortex-m0plus 9320)
set(mqttLimitRam_clientEverything_cortex-m0plus 1492)
set(mqttLimitText_client5Core_cortex-m4 10748)
set(mqttLimitRam_client5Core_cortex-m4 676)
set(mqttLimitText_client5Core_cortex-m0plus 11148)
set(mqttLimitRam_client5Core_cortex-m0plus 676)
set(mqttLimitText_client5Everything_cortex-m4 18804)
set(mqttLimitRam_client5Everything_cortex-m4 1768)
set(mqttLimitText_client5Everything_cortex-m0plus 19688)
set(mqttLimitRam_client5Everything_cortex-m0plus 1768)
set(mqttLimitText_client5TopicAliases_cortex-m4 11244)
set(mqttLimitRam_client5TopicAliases_cortex-m4 1256)
set(mqttLimitText_client5TopicAliases_cortex-m0plus 11688)
set(mqttLimitRam_client5TopicAliases_cortex-m0plus 1256)

# Broker: the core, then each module's row.
set(mqttLimitText_brokerCore_cortex-m4 6167)
set(mqttLimitRam_brokerCore_cortex-m4 2864)
set(mqttLimitText_brokerCore_cortex-m0plus 6679)
set(mqttLimitRam_brokerCore_cortex-m0plus 2864)
set(mqttLimitText_brokerRetained_cortex-m4 6995)
set(mqttLimitRam_brokerRetained_cortex-m4 3320)
set(mqttLimitText_brokerRetained_cortex-m0plus 7515)
set(mqttLimitRam_brokerRetained_cortex-m0plus 3320)
set(mqttLimitText_brokerWill_cortex-m4 6631)
set(mqttLimitRam_brokerWill_cortex-m4 3692)
set(mqttLimitText_brokerWill_cortex-m0plus 7199)
set(mqttLimitRam_brokerWill_cortex-m0plus 3692)
set(mqttLimitText_brokerQualityOne_cortex-m4 6615)
set(mqttLimitRam_brokerQualityOne_cortex-m4 2940)
set(mqttLimitText_brokerQualityOne_cortex-m0plus 7147)
set(mqttLimitRam_brokerQualityOne_cortex-m0plus 2940)
set(mqttLimitText_brokerQualityTwo_cortex-m4 7367)
set(mqttLimitRam_brokerQualityTwo_cortex-m4 3008)
set(mqttLimitText_brokerQualityTwo_cortex-m0plus 7939)
set(mqttLimitRam_brokerQualityTwo_cortex-m0plus 3008)
set(mqttLimitText_brokerAuthorization_cortex-m4 6772)
set(mqttLimitRam_brokerAuthorization_cortex-m4 2880)
set(mqttLimitText_brokerAuthorization_cortex-m0plus 7264)
set(mqttLimitRam_brokerAuthorization_cortex-m0plus 2880)
set(mqttLimitText_brokerSession_cortex-m4 7383)
set(mqttLimitRam_brokerSession_cortex-m4 6316)
set(mqttLimitText_brokerSession_cortex-m0plus 7971)
set(mqttLimitRam_brokerSession_cortex-m0plus 6316)
set(mqttLimitText_brokerExpiry_cortex-m4 7879)
set(mqttLimitRam_brokerExpiry_cortex-m4 6340)
set(mqttLimitText_brokerExpiry_cortex-m0plus 8471)
set(mqttLimitRam_brokerExpiry_cortex-m0plus 6340)
set(mqttLimitText_brokerCap_cortex-m4 6215)
set(mqttLimitRam_brokerCap_cortex-m4 2868)
set(mqttLimitText_brokerCap_cortex-m0plus 6735)
set(mqttLimitRam_brokerCap_cortex-m0plus 2868)
set(mqttLimitText_brokerEverything_cortex-m4 13680)
set(mqttLimitRam_brokerEverything_cortex-m4 7788)
set(mqttLimitText_brokerEverything_cortex-m0plus 14528)
set(mqttLimitRam_brokerEverything_cortex-m0plus 7788)


# Measures one program of a source with its defines, once per key. Sets mqttSizeMeasured to "text ram" of the linked image, or to "failed".
macro(mqttSizeMeasure cpu source flags)
  string(REGEX REPLACE "[^A-Za-z0-9]" "_" mqttSizeKey "${cpu}_${source}_${flags}")
  if(NOT DEFINED mqttSizeValue_${mqttSizeKey})
    separate_arguments(mqttSizeDefines UNIX_COMMAND "${flags}")
    vhalSizeProgram(mqttSizeResult Os "${cpu}" "${mqttSizeKey}" "${mqttSizeDir}/${source}" ${mqttSizeDefines})
    set(mqttSizeValue_${mqttSizeKey} "${mqttSizeResult}")
  endif()
  set(mqttSizeMeasured "${mqttSizeValue_${mqttSizeKey}}")
endmacro()


set(mqttSizeFailures 0)

message("")
message("| Row | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(mqttSizeRow IN LISTS mqttSizeRows)
  string(REPLACE "|" ";" mqttSizeParts "${mqttSizeRow}")
  list(GET mqttSizeParts 0 rowId)
  list(GET mqttSizeParts 1 rowLabel)
  list(GET mqttSizeParts 2 baseSource)
  list(GET mqttSizeParts 3 baseFlags)
  list(GET mqttSizeParts 4 configSource)
  list(GET mqttSizeParts 5 configFlags)

  set(rowLine "| ${rowLabel}")
  foreach(cpu IN LISTS mqttSizeCpus)
    mqttSizeMeasure("${cpu}" "${baseSource}" "${baseFlags}")
    set(baseMeasured "${mqttSizeMeasured}")
    mqttSizeMeasure("${cpu}" "${configSource}" "${configFlags}")
    set(configMeasured "${mqttSizeMeasured}")

    if(baseMeasured STREQUAL "failed" OR configMeasured STREQUAL "failed")
      math(EXPR mqttSizeFailures "${mqttSizeFailures} + 1")
      string(APPEND rowLine " | failed | failed")
      continue()
    endif()

    string(REPLACE " " ";" baseParts "${baseMeasured}")
    list(GET baseParts 0 baseText)
    list(GET baseParts 1 baseRam)
    string(REPLACE " " ";" configParts "${configMeasured}")
    list(GET configParts 0 configText)
    list(GET configParts 1 configRam)

    math(EXPR costText "${configText} - ${baseText}")
    math(EXPR costRam "${configRam} - ${baseRam}")
    string(APPEND rowLine " | ${costText} | ${costRam}")

    if(DEFINED mqttLimitText_${rowId}_${cpu})
      if(costText GREATER ${mqttLimitText_${rowId}_${cpu}})
        message("LIMIT EXCEEDED: ${rowId} on ${cpu}: ${costText} bytes of text, the limit is ${mqttLimitText_${rowId}_${cpu}}")
        math(EXPR mqttSizeFailures "${mqttSizeFailures} + 1")
      endif()
    endif()
    if(DEFINED mqttLimitRam_${rowId}_${cpu})
      if(costRam GREATER ${mqttLimitRam_${rowId}_${cpu}})
        message("LIMIT EXCEEDED: ${rowId} on ${cpu}: ${costRam} bytes of RAM, the limit is ${mqttLimitRam_${rowId}_${cpu}}")
        math(EXPR mqttSizeFailures "${mqttSizeFailures} + 1")
      endif()
    endif()
  endforeach()

  message("${rowLine} |")
endforeach()

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE toolchainOut
  ERROR_QUIET)
string(REPLACE "\r" "" toolchainOut "${toolchainOut}")
string(REGEX MATCH "^[^\n]*" toolchainLine "${toolchainOut}")
message("Toolchain: ${toolchainLine}")

foreach(baseSource IN ITEMS BaselineClient.cpp BaselineBroker.cpp)
  foreach(cpu IN LISTS mqttSizeCpus)
    mqttSizeMeasure("${cpu}" "${baseSource}" "")
    if(mqttSizeMeasured STREQUAL "failed")
      continue()
    endif()
    string(REPLACE " " ";" baselineParts "${mqttSizeMeasured}")
    list(GET baselineParts 0 baselineText)
    list(GET baselineParts 1 baselineRam)
    message("Baseline ${baseSource} on ${cpu}: text ${baselineText}, RAM ${baselineRam}")
  endforeach()
endforeach()

if(mqttSizeFailures GREATER 0)
  message(FATAL_ERROR "${mqttSizeFailures} row(s) did not build or exceeded a limit")
endif()
