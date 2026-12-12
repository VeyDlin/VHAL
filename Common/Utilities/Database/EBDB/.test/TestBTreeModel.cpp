#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "DatabaseSupport.h"
#include "DatabaseTest.h"
#include "FaultInjectingFileSystem.h"


// Model check of the database: random batches over two trees, each batch committed or aborted, with the rows of both trees compared with
// an ordered map after every batch. A batch that the cache cannot hold ends with noMemory, is aborted, and the model keeps its old rows.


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


constexpr uint64 ModelIdentity = 0xDB0000000002ULL;
constexpr std::size_t ModelSeedCount = 6U;
constexpr std::size_t ModelBatchesPerSeed = 150U;
constexpr std::size_t MaximumOperationsPerBatch = 6U;
constexpr std::size_t TreesPerDatabase = 2U;


struct ModelRun {
	std::size_t committedBatches = 0;
	std::size_t abortedBatches = 0;
	std::size_t noMemoryBatches = 0;
	std::size_t operations = 0;
};


// Applies one random operation to the batch's view of one tree. Returns false when the database refused it with
// outOfMemory, which ends the batch; any other unexpected result is a test failure.
bool ApplyOperation(
	Database& database,
	Random& random,
	TreeId tree,
	RowMap& pending,
	const Config& config,
	ModelRun& run,
	bool& failed)
{
	const std::size_t action = random.Below(10);
	run.operations += 1;
	if (action < 5) {
		const bool updateExisting = !pending.empty() && random.Below(2) == 0;
		const std::string key = updateExisting ? ExistingKey(random, pending) : RandomKey(random, config.maximumKeyBytes);
		// One value in four is longer than the inline limit, so it lives in overflow pages.
		const std::size_t valueLimit = random.Below(4) == 0 ? config.maximumValueBytes : config.maximumInlineValueBytes;
		const std::string value = RandomValue(random, valueLimit);
		const bool present = pending.contains(key);
		const ResultStatus status = present
			? database.Update(tree, Bytes(key), Bytes(value))
			: database.Insert(tree, Bytes(key), Bytes(value));
		if (status != ResultStatus::ok) {
			if (status == ResultStatus::outOfMemory) {
				return false;
			}
			failed = true;
			return false;
		}
		pending[key] = value;
		return true;
	}

	const bool useExisting = !pending.empty() && random.Below(4) != 0;
	const std::string key = useExisting ? ExistingKey(random, pending) : RandomKey(random, config.maximumKeyBytes);
	Result<bool> removed = database.Delete(tree, Bytes(key));
	if (!removed.IsOk()) {
		if (removed.Error() == ResultStatus::outOfMemory) {
			return false;
		}
		failed = true;
		return false;
	}
	if (*removed != pending.contains(key)) {
		failed = true;
		return false;
	}
	pending.erase(key);
	return true;
}


// Runs random batches for one seed. Every batch ends in a commit or an abort, and the rows of both trees are compared
// with the model after each one.
bool RunSeed(uint64 seed, ModelRun& run) {
	FaultInjectingFileSystem fileSystem(seed);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena(Database::RequiredArenaBytes(config), uint8 {0});
	Result<Database> created = Database::Create(fileSystem, "", config, ModelIdentity + seed, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return false;
	}
	Database& database = *created;

	EBDB_CHECK(database.Begin() == ResultStatus::ok);
	std::vector<TreeId> trees;
	for (std::size_t index = 0; index < TreesPerDatabase; index++) {
		Result<TreeId> tree = database.CreateTree("tree" + std::to_string(index), TreeKind::ordered);
		EBDB_CHECK(tree.IsOk());
		if (!tree.IsOk()) {
			return false;
		}
		trees.push_back(*tree);
	}
	EBDB_CHECK(database.Commit().IsOk());

	Random random(seed);
	std::vector<RowMap> models(TreesPerDatabase);
	for (std::size_t batch = 0; batch < ModelBatchesPerSeed; batch++) {
		EBDB_CHECK(database.Begin() == ResultStatus::ok);
		std::vector<RowMap> pending = models;
		bool failed = false;
		bool refused = false;
		const std::size_t operationCount = 1 + random.Below(MaximumOperationsPerBatch);
		for (std::size_t step = 0; step < operationCount && !failed && !refused; step++) {
			const std::size_t treeIndex = random.Below(TreesPerDatabase);
			refused = !ApplyOperation(database, random, trees[treeIndex], pending[treeIndex], config, run, failed);
		}
		EBDB_CHECK(!failed);
		if (failed) {
			return false;
		}

		// A refused batch is aborted; the outOfMemory is part of the contract, so the model keeps its old rows.
		const bool commit = !refused && random.Below(5) != 0;
		if (refused) {
			run.noMemoryBatches += 1;
		}
		if (commit) {
			EBDB_CHECK(database.Commit().IsOk());
			models = pending;
			run.committedBatches += 1;
		} else {
			EBDB_CHECK(database.Abort() == ResultStatus::ok);
			run.abortedBatches += 1;
		}

		for (std::size_t index = 0; index < TreesPerDatabase; index++) {
			Result<RowMap> rows = ReadAllRows(database, trees[index], config);
			EBDB_CHECK(rows.IsOk());
			if (!rows.IsOk() || *rows != models[index]) {
				std::printf("seed %llu batch %zu tree %zu: rows differ from the model\n",
					static_cast<unsigned long long>(seed), batch, index);
				return false;
			}
		}
	}
	return true;
}


}  // namespace


EBDB_TEST(ModelMatchesOrderedMapAfterEveryBatchOverSeveralSeeds) {
	ModelRun total;
	for (uint64 seed = 1; seed <= ModelSeedCount; seed++) {
		ModelRun run;
		EBDB_CHECK(RunSeed(seed, run));
		total.committedBatches += run.committedBatches;
		total.abortedBatches += run.abortedBatches;
		total.noMemoryBatches += run.noMemoryBatches;
		total.operations += run.operations;
	}
	std::printf("model: %zu seeds, %zu batches committed, %zu aborted (%zu refused with outOfMemory), %zu operations\n",
		ModelSeedCount, total.committedBatches, total.abortedBatches, total.noMemoryBatches, total.operations);
	EBDB_CHECK(total.committedBatches > ModelSeedCount * ModelBatchesPerSeed / 2);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
