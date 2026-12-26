#!/bin/bash
# The simulated-radio suite of the BLE adapter: builds the programs of this folder for nrf52_bsim, and runs each case as one BabbleSim
# simulation of two or three devices. Every device decides for itself and ends with its result as its exit status. The script only reads
# those statuses.
#
# Usage: bash run.sh OUTPUT [--list | CASE...]
#   OUTPUT   the folder of the logs of this run; it is created when missing.
#   CASE     the cases to run (see --list); all of them when none is given.
#
# Environment:
#   VHAL_ENV_SCRIPT  the activation script of the Zephyr workspace, sourced when ZEPHYR_BASE is not set (default /ws/vhal-env.sh).
#   BUILD_ROOT       the folder of the builds and of the flash files, which should be a tmpfs (default /w).
#   RUN              the name of this run. Two runs at once need two names (default: the process number of this script).
#   CASE_JOBS        the number of builds and of cases at once (default 4).
#
# Exit status: 0 when every case passed, 1 when one failed, 2 for a usage error.
set -u

SUITE=$(cd "$(dirname "$0")" && pwd)
VHAL_ENV_SCRIPT=${VHAL_ENV_SCRIPT:-/ws/vhal-env.sh}
BUILD_ROOT=${BUILD_ROOT:-/w}
RUN=${RUN:-suite-$$}
CASE_JOBS=${CASE_JOBS:-4}
START=$SECONDS

# The cases in the order they are listed. A case is one or more phases, separated by "|". A phase lists its devices in device number
# order, as program:test id. SIM_SECONDS is the simulated time of each phase.
CASE_ORDER=(encrypted wrong-passkey event-order bonded not-bonded subscribe two-centrals stop-in-callback stop-from-thread client
	client-asan loop loop-open both-roles bond-restart)
declare -A PHASES=(
	[encrypted]="vhal-peer:pass plain-central:pass"
	[wrong-passkey]="vhal-peer:fail plain-central:fail"
	[event-order]="vhal-peer:order plain-central:order"
	[bonded]="vhal-peer:bond plain-central:bond"
	[not-bonded]="vhal-peer:nobond plain-central:nobond"
	[subscribe]="vhal-peer:subscribe plain-central:subscribe"
	[two-centrals]="vhal-peer:twocentrals plain-central:twocentrals plain-central:twocentrals-late"
	[stop-in-callback]="vhal-peer:restart plain-central:restart"
	[stop-from-thread]="vhal-peer:stop plain-central:stop"
	[client]="bench-peer:peer bench-central:central"
	[client-asan]="bench-peer:peer bench-central-asan:central"
	[loop]="loop:peripheral loop:central"
	[loop-open]="loop-open:peripheral loop-open:central"
	[both-roles]="both-roles:both bench-peer:peer-once plain-central:both-central"
	[bond-restart]="vhal-peer:bond-store plain-central:bond-store|vhal-peer:bond-reuse plain-central:bond-reuse"
)
declare -A SIM_SECONDS=(
	[encrypted]=30 [wrong-passkey]=15 [event-order]=15 [bonded]=20 [not-bonded]=15 [subscribe]=35 [two-centrals]=30
	[stop-in-callback]=20 [stop-from-thread]=15 [client]=130 [client-asan]=130 [loop]=60 [loop-open]=60 [both-roles]=20
	[bond-restart]=30
)

# The folder of each program, and the Kconfig fragment of a build that differs from its program.
declare -A BUILD_DIR=(
	[vhal-peer]=vhal-peer [plain-central]=plain-central [loop]=loop [loop-open]=loop [bench-peer]=bench-peer
	[bench-central]=bench-central [bench-central-asan]=bench-central [both-roles]=both-roles
)
declare -A BUILD_CONF=([loop-open]=no-smp.conf [bench-central-asan]=asan.conf)

# The cases with flash files: each device keeps its own flash file over the phases of the case.
declare -A FLASH_CASE=([bond-restart]=1)

usage() {
	echo "usage: bash run.sh OUTPUT [--list | CASE...]" >&2
	exit 2
}

if [ "${1:-}" = "--list" ]; then
	printf '%s\n' "${CASE_ORDER[@]}"
	exit 0
fi

[ $# -ge 1 ] || usage
OUT=$1
shift
mkdir -p "$OUT" || exit 2

if [ $# -eq 0 ]; then
	CASES=("${CASE_ORDER[@]}")
else
	CASES=("$@")
fi

# The folder may hold an earlier run, whose results must not be taken for the ones of this run.
for name in "${CASES[@]}"; do
	[ -n "${PHASES[$name]:-}" ] || { echo "unknown case: $name (see --list)" >&2; exit 2; }
	rm -f "$OUT/$name.result"
done

if [ -z "${ZEPHYR_BASE:-}" ]; then
	. "$VHAL_ENV_SCRIPT" > /dev/null || exit 2
fi
unset ZEPHYR_SDK_INSTALL_DIR
export ZEPHYR_TOOLCHAIN_VARIANT=host
export BSIM_OUT_PATH=${BSIM_OUT_PATH:-/ws/tools/bsim}
export BSIM_COMPONENTS_PATH=${BSIM_COMPONENTS_PATH:-/ws/tools/bsim/components}
PHY=$BSIM_OUT_PATH/bin/bs_2G4_phy_v1
FLASH_DIR=$BUILD_ROOT/$RUN-flash
mkdir -p "$FLASH_DIR" || exit 2

# The build of one program, with the Kconfig fragment it needs. The status goes to a file, since the builds run in the background.
buildProgram() {
	local build=$1
	local dir=$SUITE/${BUILD_DIR[$build]}
	local args=()
	if [ -n "${BUILD_CONF[$build]:-}" ]; then
		args=("-DEXTRA_CONF_FILE=$dir/${BUILD_CONF[$build]}")
	fi

	west build -b nrf52_bsim -d "$BUILD_ROOT/$RUN-$build" "$dir" -- "${args[@]}" > "$OUT/build-$build.log" 2>&1
	local status=$?
	echo "$status" > "$OUT/build-$build.status"
}

# The programs that the cases use, each built once.
declare -A NEEDED=()
for name in "${CASES[@]}"; do
	IFS='|' read -ra phases <<< "${PHASES[$name]}"
	for phase in "${phases[@]}"; do
		for device in $phase; do
			NEEDED[${device%%:*}]=1
		done
	done
done

for build in "${!NEEDED[@]}"; do
	while [ "$(jobs -rp | wc -l)" -ge "$CASE_JOBS" ]; do
		sleep 0.5
	done
	buildProgram "$build" &
done
wait

buildFailed=0
for build in "${!NEEDED[@]}"; do
	if [ "$(cat "$OUT/build-$build.status" 2> /dev/null)" != 0 ]; then
		echo "BUILD FAILED $build"
		grep -E " error|Error" "$OUT/build-$build.log" | sort -u | head -12
		buildFailed=1
	fi
done
echo "built in $((SECONDS - START)) s"
if [ $buildFailed != 0 ]; then
	exit 1
fi

# One device: its own shell starts it, and writes its exit status when it has ended. The status file is the only result the script reads.
launchDevice() {
	local prefix=$1 sim=$2 index=$3 exe=$4 test=$5
	shift 5
	(
		cd "$BSIM_OUT_PATH/bin" || exit 1
		"$exe" -s="$sim" -d="$index" -testid="$test" -disconnect_on_exit=1 "$@" > "$prefix.d$index.log" 2>&1 &
		echo $! > "$prefix.d$index.pid"
		wait $!
		echo $? > "$prefix.d$index.status"
	) &
}

# One phase of a case: the devices start, the simulation runs for the case's time, and each device must end with 0. A device that has
# not ended by the time limit is stopped by its own process number, and counts as failed.
runPhase() {
	local name=$1 phase=$2
	shift 2
	local count=$#
	local prefix=$OUT/$name.p$phase
	local sim=$RUN-$name-$phase
	local index=0
	local device program test flash=""
	for device in "$@"; do
		program=${device%%:*}
		test=${device#*:}
		flash=""
		if [ -n "${FLASH_CASE[$name]:-}" ]; then
			flash="-flash_file=$FLASH_DIR/$name.d$index.bin"
		fi

		rm -f "$prefix.d$index.status" "$prefix.d$index.pid"
		launchDevice "$prefix" "$sim" "$index" "$BUILD_ROOT/$RUN-$program/zephyr/zephyr.exe" "$test" $flash
		index=$((index + 1))
	done

	local seconds=${SIM_SECONDS[$name]}
	(
		cd "$BSIM_OUT_PATH/bin" || exit 1
		timeout -k 5 $((seconds + 300)) "$PHY" -s="$sim" -D="$count" -sim_length=$((seconds * 1000000)) > "$prefix.phy.log" 2>&1
	)
	local phyStatus=$?
	local failed=0
	[ $phyStatus = 0 ] || { echo "phy of $name phase $phase ended with $phyStatus" >> "$prefix.phy.log"; failed=1; }

	for ((index = 0; index < count; index++)); do
		local tick=0
		while [ ! -f "$prefix.d$index.status" ] && [ $tick -lt 30 ]; do
			sleep 1
			tick=$((tick + 1))
		done

		if [ ! -f "$prefix.d$index.status" ]; then
			kill -9 "$(cat "$prefix.d$index.pid" 2> /dev/null)" 2> /dev/null
			echo "device $index did not end" > "$prefix.d$index.status"
			failed=1
		elif [ "$(cat "$prefix.d$index.status")" != 0 ]; then
			failed=1
		fi
	done

	return $failed
}

# One case: its phases in order. The result goes to a file, and the main script prints it in the order of the cases.
runCase() {
	local name=$1
	local start=$SECONDS
	local failed=0
	local phases phase index
	IFS='|' read -ra phases <<< "${PHASES[$name]}"
	for ((index = 0; index < ${#phases[@]}; index++)); do
		runPhase "$name" "$index" ${phases[$index]} || failed=1
	done

	local result=passed
	[ $failed = 0 ] || result=failed
	echo "$result $((SECONDS - start))" > "$OUT/$name.result"
}

for name in "${CASES[@]}"; do
	while [ "$(jobs -rp | wc -l)" -ge "$CASE_JOBS" ]; do
		sleep 0.5
	done
	runCase "$name" &
done

# The results are read after each case has written its file, with a limit of the longest case plus its checks.
for ((tick = 0; tick < 900; tick++)); do
	missing=0
	for name in "${CASES[@]}"; do
		[ -f "$OUT/$name.result" ] || missing=1
	done
	[ $missing = 0 ] && break
	sleep 1
done

allPassed=0
for name in "${CASES[@]}"; do
	result=$(cat "$OUT/$name.result" 2> /dev/null)
	if [ -z "$result" ]; then
		echo "$name failed (no result) 0"
		allPassed=1
		continue
	fi

	set -- $result
	echo "$name $1 $2 s"
	if [ "$1" != passed ]; then
		allPassed=1
		for log in "$OUT/$name".p*.d*.log; do
			[ -f "$log" ] || continue
			echo "--- $(basename "$log") (last 40 lines)"
			tail -n 40 "$log"
		done
	fi
done

echo "run in $((SECONDS - START)) s"
exit $allPassed
