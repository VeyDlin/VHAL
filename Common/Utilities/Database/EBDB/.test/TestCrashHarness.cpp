#include <Utilities/Database/EBDB/Storage/FileAccess.h>
#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include "EBDBTestRunner.h"
#include "FaultInjectingFileSystem.h"


// Crash sweep of the segment store: a workload of commits and checkpoints is cut at every I/O step of the first phase, and at a step of
// the second phase chosen from the seed, and the second phase is cut at every step too. After each cut the store is reopened and every
// acknowledged commit must be there, every recovered page must read back byte for byte, and the root must be the one committed last.
// Stale files of an earlier store are left behind first, so that the recovery sees the garbage a reused cluster shows.


namespace {


using EBDB::SegmentStore;
using EBDB::SegmentStoreConfig;
using EBDB::Test::FaultInjectingFileSystem;
namespace storage = EBDB::Storage;


// Seeds of the sweep. Each seed runs a baseline and then one run per cut point of both phases.
constexpr uint64 SeedCount = 12U;
constexpr std::size_t PhaseOneCommits = 14U;
constexpr std::size_t PhaseTwoCommits = 8U;
constexpr std::size_t MaximumPagesPerCommit = 5U;


// What a commit was meant to contain, and where its pages were predicted to land.
struct CommitExpectation {
	std::vector<std::vector<uint8>> payloads;
	std::vector<EBDB::PageAddress> addresses;
	std::vector<uint8> root;
};


// Every commit attempted so far, in sequence order (entry i is commit i + 1), and the highest sequence acknowledged.
// After each recovery the history is trimmed to the commits that recovery kept.
struct Scenario {
	SegmentStoreConfig config;
	uint64 identity = 0;
	std::vector<CommitExpectation> history;
	uint64 acknowledged = 0;
};


struct RunResult {
	uint64 phaseOneSteps = 0;
	uint64 phaseTwoSteps = 0;
	bool phaseOneCompleted = false;
};


// Page size 512, 1024 or 2048, and three to seven slots per segment, so that commits often cross segments.
SegmentStoreConfig ConfigFor(uint64 seed) {
	SegmentStoreConfig config;
	config.pageSize = 512U << static_cast<unsigned>(seed % 3);
	const uint32 slots = 3U + static_cast<uint32>((seed / 3) % 5);
	config.segmentSize = config.pageSize * (slots + 1U);
	return config;
}


uint64 IdentityFor(uint64 seed) {
	return 0x9E3779B97F4A7C15ULL * (seed + 1);
}


std::vector<uint8> RandomBytes(std::mt19937_64& rng, std::size_t length) {
	std::vector<uint8> bytes(length);
	for (uint8& value : bytes) {
		value = static_cast<uint8>(rng() & 0xFFU);
	}
	return bytes;
}


CommitExpectation MakeCommit(std::mt19937_64& rng, const SegmentStoreConfig& config) {
	const uint32 slots = config.segmentSize / config.pageSize - 1U;
	// A record of up to five pages and a 64-byte root always fits in one slot, so pages may use all but one slot.
	const std::size_t maximumPages = std::min<std::size_t>(slots - 1U, MaximumPagesPerCommit);
	const std::size_t pageCount = static_cast<std::size_t>(rng() % (maximumPages + 1));
	const std::size_t payloadCapacity = config.pageSize - storage::PageHeaderBytes;

	CommitExpectation commit;
	for (std::size_t page = 0; page < pageCount; page++) {
		// A quarter of the pages are full, so payloads of every size occur.
		const std::size_t length = rng() % 4 == 0
			? payloadCapacity
			: static_cast<std::size_t>(rng() % (payloadCapacity + 1));
		commit.payloads.push_back(RandomBytes(rng, length));
	}
	commit.root = RandomBytes(rng, static_cast<std::size_t>(rng() % (EBDB::maximumRootPayloadBytes + 1)));
	return commit;
}


// Issues commits and checkpoints until the count is used up or a call fails (a power cut). Returns true when every
// call succeeded.
bool RunWorkload(SegmentStore& store, Scenario& scenario, std::mt19937_64& rng, std::size_t count) {
	for (std::size_t attempt = 0; attempt < count; attempt++) {
		if (rng() % 5 == 0) {
			const ResultStatus checkpointed = store.Checkpoint();
			if (checkpointed != ResultStatus::ok) {
				return false;
			}
			continue;
		}

		CommitExpectation expected = MakeCommit(rng, scenario.config);
		Result<EBDB::PageAddress> predicted = store.PredictFirstPageAddress(expected.payloads.size(), expected.root.size());
		EBDB_CHECK(predicted.IsOk());
		if (!predicted.IsOk()) {
			return false;
		}
		for (std::size_t page = 0; page < expected.payloads.size(); page++) {
			expected.addresses.push_back(EBDB::PageAddress {
				predicted->segmentSequence,
				static_cast<uint32>(predicted->slot + page),
			});
		}

		std::vector<EBDB::PageInput> inputs;
		for (std::size_t page = 0; page < expected.payloads.size(); page++) {
			EBDB::PageInput input;
			input.level = static_cast<uint8>(page % 3);
			input.objectId = static_cast<uint32>(scenario.history.size() + 1);
			input.payload = expected.payloads[page];
			inputs.push_back(input);
		}
		scenario.history.push_back(expected);

		Result<EBDB::CommitReceipt> receipt = store.Commit(inputs, expected.root);
		if (!receipt.IsOk()) {
			return false;
		}
		EBDB_CHECK(receipt->sequence == scenario.history.size());
		EBDB_CHECK(receipt->segmentSequence == predicted->segmentSequence);
		EBDB_CHECK(receipt->firstSlot == predicted->slot);
		scenario.acknowledged = receipt->sequence;
	}
	return true;
}


bool Exists(IFileSystem& fileSystem, std::string_view name) {
	const Result<bool> found = storage::PathExists(fileSystem, name);
	return found.IsOk() && *found;
}


// Leaves an earlier store with another identity behind, then removes it. Its bytes become the garbage that a reused
// file or cluster shows after a power cut.
void PrepareStaleFiles(FaultInjectingFileSystem& fileSystem, const SegmentStoreConfig& config, uint64 seed) {
	std::vector<uint8> arena(SegmentStore::RequiredArenaBytes(config));
	Result<SegmentStore> earlier = SegmentStore::Create(fileSystem, "", config, IdentityFor(seed) ^ 0xABCDEFULL, arena);
	EBDB_CHECK(earlier.IsOk());
	if (!earlier.IsOk()) {
		return;
	}

	Scenario throwaway;
	throwaway.config = config;
	std::mt19937_64 rng(seed ^ 0x5F5FULL);
	EBDB_CHECK(RunWorkload(*earlier, throwaway, rng, 9));
	EBDB_CHECK(earlier->Close() == ResultStatus::ok);

	for (uint64 sequence = 0;; sequence++) {
		const std::optional<storage::FileName> name = storage::SegmentFileName(sequence);
		if (!name) {
			break;
		}
		if (!Exists(fileSystem, name->Text())) {
			break;
		}
		EBDB_CHECK(fileSystem.Remove(name->Text()) == ResultStatus::ok);
	}
	for (std::size_t index = 0; index < 2; index++) {
		const storage::FileName anchor = storage::AnchorFileName(index);
		if (Exists(fileSystem, anchor.Text())) {
			EBDB_CHECK(fileSystem.Remove(anchor.Text()) == ResultStatus::ok);
		}
	}
}


// Checks a reopened store against the history: every acknowledged commit is present, the recovered sequence is a
// prefix of the attempts, and every page of every recovered commit reads back byte for byte. Then trims the history to
// the recovered prefix.
void VerifyRecovered(SegmentStore& store, Scenario& scenario) {
	const uint64 recovered = store.LastCommitSequence();
	EBDB_CHECK(recovered >= scenario.acknowledged);
	EBDB_CHECK(recovered <= scenario.history.size());
	if (recovered > scenario.history.size()) {
		return;
	}

	for (std::size_t index = 0; index < recovered; index++) {
		const CommitExpectation& expected = scenario.history[index];
		for (std::size_t page = 0; page < expected.addresses.size(); page++) {
			std::vector<uint8> buffer(scenario.config.pageSize);
			Result<std::size_t> length = store.ReadPage(expected.addresses[page], buffer);
			const bool same = length.IsOk()
				&& *length == expected.payloads[page].size()
				&& std::ranges::equal(std::span<const uint8>(buffer).first(*length), expected.payloads[page]);
			EBDB_CHECK(same);
		}
	}

	const std::vector<uint8> expectedRoot = recovered == 0
		? std::vector<uint8>()
		: scenario.history[static_cast<std::size_t>(recovered - 1)].root;
	EBDB_CHECK(std::ranges::equal(store.RootPayload(), expectedRoot));

	scenario.history.resize(static_cast<std::size_t>(recovered));
}


// Opens the store after power is back, retrying once if the cut landed inside the open itself, and verifies it. The
// verification reads are not part of the workload, so a cut still armed for the workload waits until they are done.
Result<SegmentStore> RecoverAndVerify(FaultInjectingFileSystem& fileSystem, Scenario& scenario, std::span<uint8> arena) {
	Result<SegmentStore> opened = SegmentStore::Open(fileSystem, "", scenario.config, arena);
	if (!opened.IsOk() && fileSystem.PowerIsOff()) {
		fileSystem.RestorePower();
		opened = SegmentStore::Open(fileSystem, "", scenario.config, arena);
	}
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return opened;
	}

	const uint64 pendingCut = fileSystem.StepsUntilArmedCut();
	fileSystem.DisarmPowerCut();
	VerifyRecovered(*opened, scenario);
	if (pendingCut > 0) {
		fileSystem.ArmPowerCutAfter(pendingCut);
	}
	return opened;
}


// One full run: a workload cut at cutInPhaseOne steps (0 means no cut), recovery, a second workload cut at cutInPhaseTwo
// steps counted from the start of that recovery (0 means no cut), recovery again. Power is cut at the end of each phase,
// so the final recovery must keep everything acknowledged in the second phase.
RunResult RunScenario(uint64 seed, uint64 cutInPhaseOne, uint64 cutInPhaseTwo) {
	RunResult result;
	FaultInjectingFileSystem fileSystem(seed * 7919U + 13U);
	Scenario scenario;
	scenario.config = ConfigFor(seed);
	scenario.identity = IdentityFor(seed);
	std::vector<uint8> arena(SegmentStore::RequiredArenaBytes(scenario.config));
	std::mt19937_64 rng(seed);

	PrepareStaleFiles(fileSystem, scenario.config, seed);
	Result<SegmentStore> created = SegmentStore::Create(fileSystem, "", scenario.config, scenario.identity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return result;
	}

	const uint64 phaseOneStart = fileSystem.StepCount();
	if (cutInPhaseOne > 0) {
		fileSystem.ArmPowerCutAfter(cutInPhaseOne);
	}
	result.phaseOneCompleted = RunWorkload(*created, scenario, rng, PhaseOneCommits);
	result.phaseOneSteps = fileSystem.StepCount() - phaseOneStart;
	if (cutInPhaseOne == 0) {
		EBDB_CHECK(result.phaseOneCompleted);
	}
	fileSystem.CutPowerNow();
	fileSystem.DisarmPowerCut();

	fileSystem.RestorePower();
	const uint64 phaseTwoStart = fileSystem.StepCount();
	if (cutInPhaseTwo > 0) {
		fileSystem.ArmPowerCutAfter(cutInPhaseTwo);
	}
	Result<SegmentStore> reopened = RecoverAndVerify(fileSystem, scenario, arena);
	bool phaseTwoCompleted = false;
	if (reopened.IsOk()) {
		phaseTwoCompleted = RunWorkload(*reopened, scenario, rng, PhaseTwoCommits);
	}
	result.phaseTwoSteps = fileSystem.StepCount() - phaseTwoStart;
	if (cutInPhaseTwo == 0) {
		EBDB_CHECK(reopened.IsOk() && phaseTwoCompleted);
	}
	fileSystem.CutPowerNow();
	fileSystem.DisarmPowerCut();

	fileSystem.RestorePower();
	Result<SegmentStore> finalStore = RecoverAndVerify(fileSystem, scenario, arena);
	EBDB_CHECK(finalStore.IsOk());
	if (finalStore.IsOk() && cutInPhaseTwo == 0) {
		// Nothing was cut in the second phase, so the recovered history is exactly what was attempted.
		EBDB_CHECK(finalStore->LastCommitSequence() == scenario.history.size());
	}
	return result;
}


}  // namespace


EBDB_TEST(CrashRecoveryHoldsAtEveryPowerCutPoint) {
	// Every I/O step of the first workload is a cut point; the second cut lands at a step chosen from the seed. Every
	// step of the second workload (its recovery included) is also cut once for each seed.
	const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	uint64 runs = 0;
	for (uint64 seed = 1; seed <= SeedCount; seed++) {
		const RunResult baseline = RunScenario(seed, 0, 0);
		EBDB_CHECK(baseline.phaseOneCompleted);
		EBDB_CHECK(baseline.phaseOneSteps > 0);
		EBDB_CHECK(baseline.phaseTwoSteps > 0);

		for (uint64 cut = 1; cut <= baseline.phaseOneSteps; cut++) {
			const uint64 cutInPhaseTwo = 1 + (cut * 7 + seed) % (baseline.phaseTwoSteps + 1);
			RunScenario(seed, cut, cutInPhaseTwo);
			runs += 1;
		}
		for (uint64 cut = 1; cut <= baseline.phaseTwoSteps; cut++) {
			RunScenario(seed, 0, cut);
			runs += 1;
		}
	}
	const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
	std::printf("crash sweep: %llu seeds, %llu runs, %.2f s\n",
		static_cast<unsigned long long>(SeedCount),
		static_cast<unsigned long long>(runs),
		elapsed.count());
	EBDB_CHECK(runs > 0);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
