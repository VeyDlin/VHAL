#include <Utilities/Database/EBDB/Storage/FileAccess.h>
#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "EBDBTestRunner.h"
#include "FaultInjectingFileSystem.h"


// Segment store checks: commits and their recovery across reopen, arena sizes, anchors and their fallback, the commit chain,
// the page checksums, and the refusals. The store writes into the root directory of the fault-injecting file system, so the file
// names in these checks are the plain segment and anchor names.


namespace {


constexpr uint64 TestIdentity = 0x1122334455667788ULL;


EBDB::SegmentStoreConfig SmallConfig() {
	EBDB::SegmentStoreConfig config;
	config.pageSize = 512U;
	config.segmentSize = 4096U;
	return config;
}


// One slot per segment after the header: every commit with no pages takes a whole segment.
EBDB::SegmentStoreConfig OneSlotConfig() {
	EBDB::SegmentStoreConfig config;
	config.pageSize = 512U;
	config.segmentSize = 1024U;
	return config;
}


std::vector<uint8> ToBytes(std::string_view text) {
	return std::vector<uint8>(text.begin(), text.end());
}


bool Exists(EBDB::Test::FaultInjectingFileSystem& fileSystem, std::string_view name) {
	const Result<bool> found = EBDB::Storage::PathExists(fileSystem, name);
	return found.IsOk() && *found;
}


Result<EBDB::CommitReceipt> CommitPages(
	EBDB::SegmentStore& store,
	const std::vector<std::vector<uint8>>& payloads,
	std::string_view root)
{
	std::vector<EBDB::PageInput> pages;
	for (const std::vector<uint8>& payload : payloads) {
		EBDB::PageInput input;
		input.payload = payload;
		pages.push_back(input);
	}
	const std::vector<uint8> rootBytes = ToBytes(root);
	return store.Commit(pages, rootBytes);
}


// Reads the page back and compares it with the payload it was written from.
bool PageReadsBack(EBDB::SegmentStore& store, EBDB::PageAddress address, const std::vector<uint8>& payload) {
	std::vector<uint8> buffer(payload.size() + 1);
	const Result<std::size_t> length = store.ReadPage(address, buffer);
	if (!length.IsOk() || *length != payload.size()) {
		return false;
	}
	return std::ranges::equal(std::span<const uint8>(buffer).first(*length), payload);
}


bool SameBytes(std::span<const uint8> actual, const std::vector<uint8>& expected) {
	return std::ranges::equal(actual, expected);
}


}  // namespace


EBDB_TEST(StoreCommitsSurviveReopen) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(1);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));

	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	const std::vector<std::vector<uint8>> firstPages = {ToBytes("alpha"), ToBytes("beta")};
	const std::vector<std::vector<uint8>> secondPages = {ToBytes("gamma"), ToBytes("delta")};
	const std::vector<std::vector<uint8>> thirdPages = {ToBytes("epsilon"), ToBytes("zeta")};

	Result<EBDB::CommitReceipt> first = CommitPages(*created, firstPages, "root-1");
	Result<EBDB::CommitReceipt> second = CommitPages(*created, secondPages, "root-2");
	// Two commits of three slots use six of the seven slots, so the third commit starts a new segment.
	Result<EBDB::CommitReceipt> third = CommitPages(*created, thirdPages, "root-3");
	EBDB_CHECK(first.IsOk() && second.IsOk() && third.IsOk());
	if (!first.IsOk() || !second.IsOk() || !third.IsOk()) {
		return;
	}
	EBDB_CHECK(first->sequence == 1 && second->sequence == 2 && third->sequence == 3);
	EBDB_CHECK(first->segmentSequence == second->segmentSequence);
	EBDB_CHECK(third->segmentSequence == first->segmentSequence + 1);
	EBDB_CHECK(third->firstSlot == 0);

	std::vector<uint8> reopenArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(fileSystem, "", config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	EBDB_CHECK(reopened->LastCommitSequence() == 3);
	EBDB_CHECK(SameBytes(reopened->RootPayload(), ToBytes("root-3")));
	EBDB_CHECK(PageReadsBack(*reopened, EBDB::PageAddress {second->segmentSequence, second->firstSlot + 1}, secondPages[1]));
	EBDB_CHECK(PageReadsBack(*reopened, EBDB::PageAddress {third->segmentSequence, third->firstSlot}, thirdPages[0]));

	// New commits after recovery continue the sequence and survive another reopen.
	Result<EBDB::CommitReceipt> fourth = CommitPages(*reopened, firstPages, "root-4");
	EBDB_CHECK(fourth.IsOk());
	if (!fourth.IsOk()) {
		return;
	}
	EBDB_CHECK(fourth->sequence == 4);
	EBDB_CHECK(fourth->segmentSequence > third->segmentSequence);

	std::vector<uint8> thirdArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> reopenedAgain = EBDB::SegmentStore::Open(fileSystem, "", config, thirdArena);
	EBDB_CHECK(reopenedAgain.IsOk());
	if (reopenedAgain.IsOk()) {
		EBDB_CHECK(reopenedAgain->LastCommitSequence() == 4);
		EBDB_CHECK(SameBytes(reopenedAgain->RootPayload(), ToBytes("root-4")));
	}
}


EBDB_TEST(StoreExactArenaHoldsAFullRootPayload) {
	// The arena is exactly RequiredArenaBytes: the root area must fit at its end, and a full-size root must survive.
	EBDB::Test::FaultInjectingFileSystem fileSystem(14);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	const std::size_t required = EBDB::SegmentStore::RequiredArenaBytes(config);
	std::vector<uint8> arena(required);
	const std::string fullRootText(EBDB::maximumRootPayloadBytes, 'r');
	const std::vector<uint8> fullRoot = ToBytes(fullRootText);

	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	Result<EBDB::CommitReceipt> receipt = CommitPages(*created, {}, fullRootText);
	EBDB_CHECK(receipt.IsOk());
	EBDB_CHECK(created->RootPayload().size() == EBDB::maximumRootPayloadBytes);

	std::vector<uint8> reopenArena(required);
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(fileSystem, "", config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (reopened.IsOk()) {
		EBDB_CHECK(reopened->LastCommitSequence() == 1);
		EBDB_CHECK(SameBytes(reopened->RootPayload(), fullRoot));
	}

	std::vector<uint8> shortArena(required - 1);
	Result<EBDB::SegmentStore> refused = EBDB::SegmentStore::Open(fileSystem, "", config, shortArena);
	EBDB_CHECK(!refused.IsOk() && refused.Error() == ResultStatus::outOfMemory);
}


EBDB_TEST(StoreOpenOfNothingIsNotFound) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(2);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> opened = EBDB::SegmentStore::Open(fileSystem, "", config, arena);
	EBDB_CHECK(!opened.IsOk() && opened.Error() == ResultStatus::noSuchFileOrDirectory);
}


EBDB_TEST(StoreCreateRefusesAnExistingStore) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(3);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	Result<EBDB::SegmentStore> again = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(!again.IsOk() && again.Error() == ResultStatus::fileExists);
}


EBDB_TEST(StoreArenaTooSmallIsNoMemory) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(4);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	const std::size_t required = EBDB::SegmentStore::RequiredArenaBytes(config);
	// The arena holds one page, the record area and the root area.
	EBDB_CHECK(required > config.pageSize);

	std::vector<uint8> tooSmall(required - 1);
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, tooSmall);
	EBDB_CHECK(!created.IsOk() && created.Error() == ResultStatus::outOfMemory);

	std::vector<uint8> exact(required);
	Result<EBDB::SegmentStore> fits = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, exact);
	EBDB_CHECK(fits.IsOk());

	std::vector<uint8> reopenTooSmall(required - 1);
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(fileSystem, "", config, reopenTooSmall);
	EBDB_CHECK(!reopened.IsOk() && reopened.Error() == ResultStatus::outOfMemory);
}


EBDB_TEST(StoreRejectsGeometryOutsideTheFormat) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(5);
	std::vector<uint8> arena(4U * 65536U);

	EBDB::SegmentStoreConfig notPowerOfTwo = SmallConfig();
	notPowerOfTwo.pageSize = 1000U;
	EBDB::SegmentStoreConfig tooSmall = SmallConfig();
	tooSmall.pageSize = 256U;
	EBDB::SegmentStoreConfig tooLarge = SmallConfig();
	tooLarge.pageSize = 16384U;
	tooLarge.segmentSize = 65536U;
	EBDB::SegmentStoreConfig segmentNotMultiple = SmallConfig();
	segmentNotMultiple.segmentSize = 4000U;
	EBDB::SegmentStoreConfig segmentWithoutRoom = SmallConfig();
	segmentWithoutRoom.segmentSize = 512U;

	const EBDB::SegmentStoreConfig badConfigs[] = {
		notPowerOfTwo,
		tooSmall,
		tooLarge,
		segmentNotMultiple,
		segmentWithoutRoom,
	};
	for (const EBDB::SegmentStoreConfig& config : badConfigs) {
		Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
		EBDB_CHECK(!created.IsOk() && created.Error() == ResultStatus::invalidArgument);
		EBDB_CHECK(EBDB::SegmentStore::RequiredArenaBytes(config) == 0);
	}
}


EBDB_TEST(StoreCommitLargerThanASegmentIsTxnTooLarge) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(6);
	const EBDB::SegmentStoreConfig config = OneSlotConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	const std::vector<std::vector<uint8>> onePage = {ToBytes("too big for one slot")};
	Result<EBDB::CommitReceipt> refused = CommitPages(*created, onePage, "r");
	EBDB_CHECK(!refused.IsOk() && refused.Error() == ResultStatus::transactionTooLarge);

	// The refusal comes before any write, so the store is still usable.
	Result<EBDB::CommitReceipt> accepted = CommitPages(*created, {}, "empty pages are fine");
	EBDB_CHECK(accepted.IsOk());
	if (accepted.IsOk()) {
		EBDB_CHECK(accepted->sequence == 1);
	}
}


EBDB_TEST(StoreCommitRollsToTheNextSegmentWhenItDoesNotFit) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(7);
	EBDB::SegmentStoreConfig config = SmallConfig();
	config.segmentSize = 2048U;   // three slots after the header
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	const std::vector<std::vector<uint8>> pages = {ToBytes("one"), ToBytes("two")};
	Result<EBDB::PageAddress> predicted = created->PredictFirstPageAddress(pages.size(), 4);
	Result<EBDB::CommitReceipt> first = CommitPages(*created, pages, "abcd");
	EBDB_CHECK(predicted.IsOk() && first.IsOk());
	if (predicted.IsOk() && first.IsOk()) {
		EBDB_CHECK(predicted->segmentSequence == first->segmentSequence);
		EBDB_CHECK(predicted->slot == first->firstSlot);
	}

	// Three slots are used by the first commit, so the second one must start a new segment.
	predicted = created->PredictFirstPageAddress(pages.size(), 4);
	Result<EBDB::CommitReceipt> second = CommitPages(*created, pages, "abcd");
	EBDB_CHECK(predicted.IsOk() && second.IsOk());
	if (predicted.IsOk() && second.IsOk()) {
		EBDB_CHECK(predicted->segmentSequence == second->segmentSequence);
		EBDB_CHECK(predicted->slot == second->firstSlot);
	}
	EBDB_CHECK(first.IsOk() && second.IsOk() && second->segmentSequence == first->segmentSequence + 1);
	EBDB_CHECK(first.IsOk() && second.IsOk() && second->firstSlot == 0);
}


EBDB_TEST(StoreAnchorCheckpointStartsRecoveryAtItsSegment) {
	// Commits 1-3 each fill a segment, so the checkpoint names segment 2 as the start of recovery.
	EBDB::Test::FaultInjectingFileSystem fileSystem(8);
	const EBDB::SegmentStoreConfig config = OneSlotConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	for (std::size_t index = 0; index < 3; index++) {
		EBDB_CHECK(CommitPages(*created, {}, "checkpointed").IsOk());
	}
	EBDB_CHECK(created->Checkpoint() == ResultStatus::ok);
	EBDB_CHECK(Exists(fileSystem, "ANCHOR0.EBD"));
	EBDB_CHECK(Exists(fileSystem, "ANCHOR1.EBD"));

	// With the newer anchor chosen, recovery starts at segment 2 and never looks at segments 0 and 1. Removing them
	// proves it: an older anchor would stop at the missing segment and lose commits.
	const std::string segmentZero(EBDB::Storage::SegmentFileName(0)->Text());
	const std::string segmentOne(EBDB::Storage::SegmentFileName(1)->Text());
	EBDB_CHECK(fileSystem.Remove(segmentZero) == ResultStatus::ok);
	EBDB_CHECK(fileSystem.Remove(segmentOne) == ResultStatus::ok);

	std::vector<uint8> reopenArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(fileSystem, "", config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (reopened.IsOk()) {
		EBDB_CHECK(reopened->LastCommitSequence() == 3);
	}
}


EBDB_TEST(StoreDamagedNewerAnchorFallsBackToTheOlderOne) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(9);
	const EBDB::SegmentStoreConfig config = OneSlotConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	for (std::size_t index = 0; index < 3; index++) {
		EBDB_CHECK(CommitPages(*created, {}, "checkpointed").IsOk());
	}
	EBDB_CHECK(created->Checkpoint() == ResultStatus::ok);

	// The newest anchor is ANCHOR0 (sequence 2). Damage it: the older ANCHOR1 must be used, and the scan from its start
	// still reaches every commit.
	const std::vector<uint8> garbage(132, uint8 {0xEE});
	fileSystem.SetContent("ANCHOR0.EBD", garbage);

	std::vector<uint8> reopenArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(fileSystem, "", config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (reopened.IsOk()) {
		EBDB_CHECK(reopened->LastCommitSequence() == 3);
	}
}


EBDB_TEST(StoreChainRejectsAValidRecordFromAnotherHistory) {
	// Store P commits three times. Store Q, with the same identity and geometry but other contents, commits a fourth
	// record in segment 3. That record has a valid checksum and a valid segment header; only the chain can reject it.
	EBDB::Test::FaultInjectingFileSystem primary(10);
	EBDB::Test::FaultInjectingFileSystem other(11);
	const EBDB::SegmentStoreConfig config = OneSlotConfig();
	std::vector<uint8> primaryArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	std::vector<uint8> otherArena(EBDB::SegmentStore::RequiredArenaBytes(config));

	Result<EBDB::SegmentStore> primaryStore = EBDB::SegmentStore::Create(primary, "", config, TestIdentity, primaryArena);
	Result<EBDB::SegmentStore> otherStore = EBDB::SegmentStore::Create(other, "", config, TestIdentity, otherArena);
	EBDB_CHECK(primaryStore.IsOk() && otherStore.IsOk());
	if (!primaryStore.IsOk() || !otherStore.IsOk()) {
		return;
	}
	for (std::size_t index = 1; index <= 3; index++) {
		EBDB_CHECK(CommitPages(*primaryStore, {}, "primary-" + std::to_string(index)).IsOk());
		EBDB_CHECK(CommitPages(*otherStore, {}, "other-" + std::to_string(index)).IsOk());
	}
	Result<EBDB::CommitReceipt> otherFourth = CommitPages(*otherStore, {}, "other-4");
	EBDB_CHECK(otherFourth.IsOk());
	if (!otherFourth.IsOk()) {
		return;
	}
	EBDB_CHECK(otherFourth->segmentSequence == 3);

	// Copy the other store's segment 3 into the primary's file system.
	const std::string segmentThree(EBDB::Storage::SegmentFileName(3)->Text());
	const std::vector<uint8> stale = other.ContentOf(segmentThree);
	EBDB_CHECK(!stale.empty());
	EBDB_CHECK(!Exists(primary, segmentThree));
	primary.SetContent(segmentThree, stale);

	std::vector<uint8> reopenArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> reopened = EBDB::SegmentStore::Open(primary, "", config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (reopened.IsOk()) {
		EBDB_CHECK(reopened->LastCommitSequence() == 3);
		EBDB_CHECK(SameBytes(reopened->RootPayload(), ToBytes("primary-3")));
	}

	// The other store, which really made commit 4, recovers it.
	std::vector<uint8> otherReopenArena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> otherReopened = EBDB::SegmentStore::Open(other, "", config, otherReopenArena);
	EBDB_CHECK(otherReopened.IsOk());
	if (otherReopened.IsOk()) {
		EBDB_CHECK(otherReopened->LastCommitSequence() == 4);
	}
}


EBDB_TEST(StoreReadPageRejectsADamagedPage) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(12);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	const std::vector<std::vector<uint8>> pages = {ToBytes("payload that will be damaged")};
	Result<EBDB::CommitReceipt> receipt = CommitPages(*created, pages, "r");
	EBDB_CHECK(receipt.IsOk());
	if (!receipt.IsOk()) {
		return;
	}

	const EBDB::PageAddress address {receipt->segmentSequence, receipt->firstSlot};
	EBDB_CHECK(PageReadsBack(*created, address, pages[0]));

	// Flip one payload byte inside slot 0 (the segment header occupies the first page-sized region).
	const std::string name(EBDB::Storage::SegmentFileName(address.segmentSequence)->Text());
	std::vector<uint8> content = fileSystem.ContentOf(name);
	content[config.pageSize + 60U] = static_cast<uint8>(content[config.pageSize + 60U] ^ 0x01U);
	fileSystem.SetContent(name, content);

	std::vector<uint8> buffer(config.pageSize);
	const Result<std::size_t> damaged = created->ReadPage(address, buffer);
	EBDB_CHECK(!damaged.IsOk() && damaged.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(StoreRefusesCommitRecordsAsPages) {
	EBDB::Test::FaultInjectingFileSystem fileSystem(13);
	const EBDB::SegmentStoreConfig config = SmallConfig();
	std::vector<uint8> arena(EBDB::SegmentStore::RequiredArenaBytes(config));
	Result<EBDB::SegmentStore> created = EBDB::SegmentStore::Create(fileSystem, "", config, TestIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB::PageInput input;
	input.type = EBDB::PageType::commitRecord;
	const std::vector<EBDB::PageInput> pages = {input};
	const Result<EBDB::CommitReceipt> refused = created->Commit(pages, std::span<const uint8> {});
	EBDB_CHECK(!refused.IsOk() && refused.Error() == ResultStatus::invalidArgument);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
