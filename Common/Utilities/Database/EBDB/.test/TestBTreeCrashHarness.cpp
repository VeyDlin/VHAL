#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "DatabaseSupport.h"
#include "DatabaseTest.h"
#include "FaultInjectingFileSystem.h"


// Crash sweep of the database: batches of inserts, updates, deletes, commits and aborts are cut at every I/O step of the first phase,
// and at a step of the second phase chosen from the seed, and the second phase is cut at every step too. After each cut the database is
// reopened: both trees must still be there under their names, and their rows must equal the model after some prefix of the batches that
// keeps every acknowledged batch.


namespace {


using EBDB::Config;
using EBDB::Database;
using EBDB::TreeId;
using EBDB::TreeKind;
using EBDB::Test::Bytes;
using EBDB::Test::ExistingKey;
using EBDB::Test::FaultInjectingFileSystem;
using EBDB::Test::Random;
using EBDB::Test::RandomKey;
using EBDB::Test::RandomValue;
using EBDB::Test::ReadAllRows;
using EBDB::Test::RowMap;
using EBDB::Test::SmallDatabaseConfig;


// Seeds of the sweep. Each seed runs a baseline and then one run per cut point of both phases.
constexpr uint64 SeedCount = 4U;
constexpr uint64 IdentityBase = 0xDB0000000003ULL;
constexpr std::size_t TreeCount = 2U;
constexpr std::size_t FrameCount = 24U;
constexpr std::size_t PhaseOneBatches = 40U;
constexpr std::size_t PhaseTwoBatches = 12U;
constexpr std::size_t MaximumOperationsPerBatch = 4U;
// Two overflow pages at the small geometry (about 460 chunk bytes each). Four such values fill the batch's overflow pages exactly.
constexpr std::size_t OverflowValueBytes = 900U;
constexpr std::size_t AbortOneIn = 6U;


// The rows of every tree, by tree position.
using TreeRows = std::vector<RowMap>;


// One operation of a batch, resolved against the rows the batch starts from so that it can be replayed exactly.
struct Operation {
	std::size_t tree = 0;
	bool erase = false;
	bool insertNew = false;
	std::string key;
	std::string value;
};


struct Batch {
	std::vector<Operation> operations;
};


// The batches attempted so far, not counting aborted ones, and the rows after each prefix of them: states[j] is the
// state after the first j batches, so states has one more entry than history. The first acknowledged batches are the
// ones whose commit returned success.
struct Scenario {
	Config config;
	std::vector<TreeId> trees;
	std::vector<Batch> history;
	std::vector<TreeRows> states = std::vector<TreeRows>(1, TreeRows(TreeCount));
	std::size_t acknowledged = 0;
};


struct RunResult {
	uint64 phaseOneSteps = 0;
	uint64 phaseTwoSteps = 0;
	bool phaseOneCompleted = false;
};


// Page size 512 or 1024, with 40 slots per segment so that 24 frames of dirty pages, up to 8 overflow pages, the usage page and a commit
// record always fit. The segment budget is 8, so the store cleans and retires segments within a few commits.
Config ConfigFor(uint64 seed) {
	Config config = SmallDatabaseConfig();
	config.segmentStore.pageSize = 512U << static_cast<unsigned>(seed % 2);
	config.segmentStore.segmentSize = config.segmentStore.pageSize * 41U;
	config.frameCount = static_cast<uint32>(FrameCount);
	config.maximumSegments = 8U;
	return config;
}


// A batch of one to four operations on the rows the batch starts from. Keys are often reused, so updates and deletes of
// existing rows are common.
Batch PlanBatch(Random& random, const TreeRows& base, const Config& config) {
	Batch batch;
	TreeRows pending = base;
	const std::size_t count = 1 + random.Below(MaximumOperationsPerBatch);
	for (std::size_t step = 0; step < count; step++) {
		Operation operation;
		operation.tree = random.Below(TreeCount);
		RowMap& rows = pending[operation.tree];
		const bool useExisting = !rows.empty() && random.Below(2) == 0;
		operation.key = useExisting ? ExistingKey(random, rows) : RandomKey(random, config.maximumKeyBytes);
		if (random.Below(4) == 0) {
			operation.erase = true;
			rows.erase(operation.key);
		} else {
			const std::size_t valueLimit = random.Below(4) == 0 ? OverflowValueBytes : config.maximumInlineValueBytes;
			operation.value = RandomValue(random, valueLimit);
			operation.insertNew = !rows.contains(operation.key);
			rows[operation.key] = operation.value;
		}
		batch.operations.push_back(operation);
	}
	return batch;
}


TreeRows ApplyBatch(const TreeRows& base, const Batch& batch) {
	TreeRows rows = base;
	for (const Operation& operation : batch.operations) {
		if (operation.erase) {
			rows[operation.tree].erase(operation.key);
		} else {
			rows[operation.tree][operation.key] = operation.value;
		}
	}
	return rows;
}


// A call that fails is acceptable only because the power was cut. Returns false, which ends the phase.
bool EndAtPowerCut(FaultInjectingFileSystem& fileSystem) {
	EBDB_CHECK(fileSystem.PowerIsOff());
	return false;
}


// Runs count batches, one commit or abort each. Returns true when every call succeeded; a call that fails because of a
// power cut ends the run early and returns false. A batch is recorded in the history before it is sent, because a
// commit may reach the disk before the call returns.
bool RunBatches(
	Database& database,
	FaultInjectingFileSystem& fileSystem,
	Scenario& scenario,
	Random& random,
	std::size_t count)
{
	for (std::size_t attempt = 0; attempt < count; attempt++) {
		const bool abort = random.Below(AbortOneIn) == 0;
		const Batch batch = PlanBatch(random, scenario.states.back(), scenario.config);
		if (!abort) {
			scenario.history.push_back(batch);
			scenario.states.push_back(ApplyBatch(scenario.states.back(), batch));
		}

		if (database.Begin() != ResultStatus::ok) {
			return EndAtPowerCut(fileSystem);
		}
		for (const Operation& operation : batch.operations) {
			const TreeId tree = scenario.trees[operation.tree];
			if (operation.erase) {
				Result<bool> removed = database.Delete(tree, Bytes(operation.key));
				if (!removed.IsOk()) {
					return EndAtPowerCut(fileSystem);
				}
			} else {
				const ResultStatus written = operation.insertNew
					? database.Insert(tree, Bytes(operation.key), Bytes(operation.value))
					: database.Update(tree, Bytes(operation.key), Bytes(operation.value));
				if (written != ResultStatus::ok) {
					return EndAtPowerCut(fileSystem);
				}
			}
		}
		if (abort) {
			if (database.Abort() != ResultStatus::ok) {
				return EndAtPowerCut(fileSystem);
			}
			continue;
		}
		if (!database.Commit().IsOk()) {
			return EndAtPowerCut(fileSystem);
		}
		scenario.acknowledged = scenario.history.size();
	}
	return true;
}


// Checks a recovered database: both trees are still there under their names, and their rows equal the model after some
// prefix of the history that keeps every acknowledged batch. Then trims the history to that prefix.
void VerifyRecovered(Database& database, Scenario& scenario) {
	TreeRows actual(TreeCount);
	for (std::size_t index = 0; index < TreeCount; index++) {
		Result<TreeId> found = database.FindTree("tree" + std::to_string(index));
		EBDB_CHECK(found.IsOk() && *found == scenario.trees[index]);
		if (!found.IsOk() || *found != scenario.trees[index]) {
			return;
		}
		Result<RowMap> rows = ReadAllRows(database, scenario.trees[index], scenario.config);
		EBDB_CHECK(rows.IsOk());
		if (!rows.IsOk()) {
			return;
		}
		actual[index] = *rows;
	}

	std::optional<std::size_t> matched;
	for (std::size_t count = scenario.acknowledged; count <= scenario.history.size() && !matched; count++) {
		if (scenario.states[count] == actual) {
			matched = count;
		}
	}
	EBDB_CHECK(matched.has_value());
	if (!matched.has_value()) {
		return;
	}
	scenario.history.resize(*matched);
	scenario.states.resize(*matched + 1);
	scenario.acknowledged = *matched;
}


// Opens the database in a fresh arena after power is back, retrying once if the cut landed inside the open itself, and
// verifies it. The verification reads are not part of the workload, so a cut still armed for the workload waits.
Result<Database> RecoverAndVerify(FaultInjectingFileSystem& fileSystem, Scenario& scenario, std::deque<std::vector<uint8>>& arenas) {
	arenas.emplace_back(Database::RequiredArenaBytes(scenario.config), uint8 {0});
	std::span<uint8> arena = arenas.back();
	Result<Database> opened = Database::Open(fileSystem, "", scenario.config, arena);
	if (!opened.IsOk() && fileSystem.PowerIsOff()) {
		fileSystem.RestorePower();
		opened = Database::Open(fileSystem, "", scenario.config, arena);
	}
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return opened;
	}

	const uint64 pendingCut = fileSystem.StepsUntilArmedCut();
	fileSystem.DisarmPowerCut();
	VerifyRecovered(*opened, scenario);
	EBDB::Test::VerifyStorage(*opened, fileSystem);
	if (pendingCut > 0) {
		fileSystem.ArmPowerCutAfter(pendingCut);
	}
	return opened;
}


// One full run, as in the segment store harness: create the trees, a workload cut at cutInPhaseOne steps (0 means no cut),
// recovery, a second workload cut at cutInPhaseTwo steps counted from the start of that recovery (0 means no cut), and
// a final recovery. Power is cut at the end of each phase.
RunResult RunScenario(uint64 seed, uint64 cutInPhaseOne, uint64 cutInPhaseTwo) {
	RunResult result;
	FaultInjectingFileSystem fileSystem(seed * 7919U + 17U);
	Scenario scenario;
	scenario.config = ConfigFor(seed);
	std::deque<std::vector<uint8>> arenas;
	arenas.emplace_back(Database::RequiredArenaBytes(scenario.config), uint8 {0});
	Random random(seed);

	Result<Database> created = Database::Create(fileSystem, "", scenario.config, IdentityBase + seed, arenas.back());
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return result;
	}
	// The trees are created and committed before any cut is armed, so every run starts from the same catalog.
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	for (std::size_t index = 0; index < TreeCount; index++) {
		Result<TreeId> tree = created->CreateTree("tree" + std::to_string(index), TreeKind::ordered);
		EBDB_CHECK(tree.IsOk());
		if (!tree.IsOk()) {
			return result;
		}
		scenario.trees.push_back(*tree);
	}
	EBDB_CHECK(created->Commit().IsOk());

	const uint64 phaseOneStart = fileSystem.StepCount();
	if (cutInPhaseOne > 0) {
		fileSystem.ArmPowerCutAfter(cutInPhaseOne);
	}
	result.phaseOneCompleted = RunBatches(*created, fileSystem, scenario, random, PhaseOneBatches);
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
	Result<Database> reopened = RecoverAndVerify(fileSystem, scenario, arenas);
	bool phaseTwoCompleted = false;
	if (reopened.IsOk()) {
		phaseTwoCompleted = RunBatches(*reopened, fileSystem, scenario, random, PhaseTwoBatches);
	}
	result.phaseTwoSteps = fileSystem.StepCount() - phaseTwoStart;
	if (cutInPhaseTwo == 0) {
		EBDB_CHECK(reopened.IsOk() && phaseTwoCompleted);
	}
	fileSystem.CutPowerNow();
	fileSystem.DisarmPowerCut();

	fileSystem.RestorePower();
	Result<Database> finalDatabase = RecoverAndVerify(fileSystem, scenario, arenas);
	EBDB_CHECK(finalDatabase.IsOk());
	if (finalDatabase.IsOk() && cutInPhaseTwo == 0) {
		// Nothing was cut in the second phase, so every attempted batch must be there.
		EBDB_CHECK(scenario.acknowledged == scenario.history.size());
	}
	return result;
}


// The wedge phase: the fill and deletes of the wedge workload in TestBTree. The fill inserts overflow values until a commit is filled,
// and the deletes then run under pressure, so Begin runs cleaning commits before the batches open. Each step is one batch of one
// operation on the first tree. A commit refused with filled is not a batch of the history: it is taken back out, and it ends the fill.
constexpr std::size_t WedgeValueBytes = 2400U;
constexpr std::size_t WedgeFillLimit = 4000U;
constexpr uint64 WedgeSeedCount = 1U;


enum class Sent : uint8 {
	committed,
	refused,
	cut,
};


// The steps of the phase, counted from its start. A Begin does nothing but cleaning commits, so every step a Begin takes is a step of
// cleaning, and each Begin that takes steps is recorded as a range: a cut value c lies in the range when start < c <= end.
struct WedgeResult {
	uint64 phaseStart = 0;
	uint64 phaseSteps = 0;
	std::vector<std::pair<uint64, uint64>> cleaningRanges;
	bool phaseCompleted = false;
	bool cutInCleaning = false;
};


Config WedgeConfigFor(uint64 seed) {
	Config config = ConfigFor(seed);
	config.frameCount = static_cast<uint32>(EBDB::Detail::MinimumFrameCount);
	config.maximumValueBytes = static_cast<uint32>(WedgeValueBytes);
	return config;
}


std::string WedgeKey(std::size_t index) {
	return "k" + std::to_string(100000U + index);
}


Batch SingleOperation(bool erase, bool insertNew, const std::string& key, const std::string& value) {
	Operation operation;
	operation.tree = 0;
	operation.erase = erase;
	operation.insertNew = insertNew;
	operation.key = key;
	operation.value = value;
	Batch batch;
	batch.operations.push_back(operation);
	return batch;
}


// Sends one batch: Begin, the operation, Commit. The steps that Begin spends on cleaning commits are counted in the result.
Sent SendBatch(
	Database& database,
	FaultInjectingFileSystem& fileSystem,
	Scenario& scenario,
	WedgeResult& result,
	const Batch& batch)
{
	const Operation& operation = batch.operations.front();
	const uint64 stepsBefore = fileSystem.StepCount();
	if (database.Begin() != ResultStatus::ok) {
		result.cutInCleaning = fileSystem.PowerIsOff();
		EndAtPowerCut(fileSystem);
		return Sent::cut;
	}
	if (fileSystem.StepCount() > stepsBefore) {
		result.cleaningRanges.emplace_back(stepsBefore - result.phaseStart, fileSystem.StepCount() - result.phaseStart);
	}
	const TreeId tree = scenario.trees[operation.tree];
	if (operation.erase) {
		Result<bool> removed = database.Delete(tree, Bytes(operation.key));
		if (!removed.IsOk()) {
			EndAtPowerCut(fileSystem);
			return Sent::cut;
		}
	} else {
		const ResultStatus written = operation.insertNew
			? database.Insert(tree, Bytes(operation.key), Bytes(operation.value))
			: database.Update(tree, Bytes(operation.key), Bytes(operation.value));
		if (written != ResultStatus::ok) {
			EndAtPowerCut(fileSystem);
			return Sent::cut;
		}
	}
	Result<EBDB::CommitReceipt> receipt = database.Commit();
	if (receipt.IsOk()) {
		scenario.acknowledged = scenario.history.size();
		return Sent::committed;
	}
	if (receipt.Error() == ResultStatus::filled && !fileSystem.PowerIsOff()) {
		EBDB_CHECK(database.Abort() == ResultStatus::ok);
		return Sent::refused;
	}
	EndAtPowerCut(fileSystem);
	return Sent::cut;
}


// Runs the fill, then deletes every other row in key order, one per commit. Returns true when every commit returned its expected status.
bool RunWedgeBatches(Database& database, FaultInjectingFileSystem& fileSystem, Scenario& scenario, WedgeResult& result) {
	const std::string value(WedgeValueBytes, 'w');
	bool filled = false;
	for (std::size_t index = 0; index < WedgeFillLimit && !filled; index++) {
		const Batch batch = SingleOperation(false, true, WedgeKey(index), value);
		scenario.history.push_back(batch);
		scenario.states.push_back(ApplyBatch(scenario.states.back(), batch));
		const Sent sent = SendBatch(database, fileSystem, scenario, result, batch);
		if (sent == Sent::cut) {
			return false;
		}
		if (sent == Sent::refused) {
			scenario.history.pop_back();
			scenario.states.pop_back();
			filled = true;
		}
	}
	EBDB_CHECK(filled || fileSystem.PowerIsOff());

	std::vector<std::string> keys;
	for (const auto& [key, ignored] : scenario.states.back()[0]) {
		keys.push_back(key);
	}
	for (std::size_t index = 0; index < keys.size(); index += 2) {
		const Batch batch = SingleOperation(true, false, keys[index], std::string());
		scenario.history.push_back(batch);
		scenario.states.push_back(ApplyBatch(scenario.states.back(), batch));
		if (SendBatch(database, fileSystem, scenario, result, batch) != Sent::committed) {
			return false;
		}
	}
	return true;
}


// One run of the wedge phase: the trees are created and committed, the phase runs with a power cut after cutAfter steps (0 means no
// cut), then the database is recovered and verified. Returns the phase's steps and the steps its cleaning commits took.
WedgeResult RunWedgeScenario(uint64 seed, uint64 cutAfter) {
	WedgeResult result;
	FaultInjectingFileSystem fileSystem(seed * 15485863U + 29U);
	Scenario scenario;
	scenario.config = WedgeConfigFor(seed);
	std::deque<std::vector<uint8>> arenas;
	arenas.emplace_back(Database::RequiredArenaBytes(scenario.config), uint8 {0});

	Result<Database> created = Database::Create(fileSystem, "", scenario.config, IdentityBase + 100U + seed, arenas.back());
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return result;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	for (std::size_t index = 0; index < TreeCount; index++) {
		Result<TreeId> tree = created->CreateTree("tree" + std::to_string(index), TreeKind::ordered);
		EBDB_CHECK(tree.IsOk());
		if (!tree.IsOk()) {
			return result;
		}
		scenario.trees.push_back(*tree);
	}
	EBDB_CHECK(created->Commit().IsOk());

	const uint64 phaseStart = fileSystem.StepCount();
	result.phaseStart = phaseStart;
	if (cutAfter > 0) {
		fileSystem.ArmPowerCutAfter(cutAfter);
	}
	result.phaseCompleted = RunWedgeBatches(*created, fileSystem, scenario, result);
	result.phaseSteps = fileSystem.StepCount() - phaseStart;
	if (cutAfter == 0) {
		EBDB_CHECK(result.phaseCompleted);
	}
	fileSystem.CutPowerNow();
	fileSystem.DisarmPowerCut();

	fileSystem.RestorePower();
	Result<Database> reopened = RecoverAndVerify(fileSystem, scenario, arenas);
	EBDB_CHECK(reopened.IsOk());
	if (reopened.IsOk() && cutAfter == 0) {
		EBDB_CHECK(scenario.acknowledged == scenario.history.size());
	}
	return result;
}


}  // namespace


EBDB_TEST(WedgePhaseHoldsAtSampledPowerCutPoints) {
	// Every cleaning Begin of the baseline takes one cut point, in the middle of its steps, so each cleaning Begin is cut once. The
	// workload is about 0.2 s a run, so the sweep runs one seed; the cuts inside cleaning are the ones the wedge needs. Each seed must
	// land at least one cut inside cleaning, and each such cut is checked by the same recovery as the others.
	const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	uint64 runs = 0;
	uint64 cleaningCuts = 0;
	for (uint64 seed = 1; seed <= WedgeSeedCount; seed++) {
		const WedgeResult baseline = RunWedgeScenario(seed, 0);
		EBDB_CHECK(baseline.phaseCompleted);
		EBDB_CHECK(baseline.phaseSteps > 0);
		EBDB_CHECK(!baseline.cleaningRanges.empty());
		uint64 seedCleaningCuts = 0;
		for (const auto& [start, end] : baseline.cleaningRanges) {
			const uint64 cut = start + (end - start + 1) / 2;
			const WedgeResult run = RunWedgeScenario(seed, cut);
			runs += 1;
			if (run.cutInCleaning) {
				seedCleaningCuts += 1;
			}
		}
		EBDB_CHECK(seedCleaningCuts > 0);
		cleaningCuts += seedCleaningCuts;
	}
	const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
	std::printf("wedge crash sweep: %llu seeds, %llu runs, %llu cuts inside cleaning, %.2f s\n",
		static_cast<unsigned long long>(WedgeSeedCount),
		static_cast<unsigned long long>(runs),
		static_cast<unsigned long long>(cleaningCuts),
		elapsed.count());
	EBDB_CHECK(runs > 0);
}


EBDB_TEST(BTreeRecoveryHoldsAtEveryPowerCutPoint) {
	// Every I/O step of the first workload is a cut point; the second cut lands at a step chosen from the seed. Every
	// step of the second workload, its recovery included, is also a cut point once per seed.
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
	std::printf("btree crash sweep: %llu seeds, %llu runs, %.2f s\n",
		static_cast<unsigned long long>(SeedCount),
		static_cast<unsigned long long>(runs),
		elapsed.count());
	EBDB_CHECK(runs > 0);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
