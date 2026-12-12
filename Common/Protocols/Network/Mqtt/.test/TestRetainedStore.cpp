// The retained store of the MQTT broker: the RetainedStore concept at compile time, the RAM store (MemoryRetainedStore) with a store, a replace
// and a delete that keep the indices dense, a full store, a topic and a payload one byte too large, Clear, and the views after a replace.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// A store that misses Store: the concept must refuse it.
class MissingStoreMember {
public:
	std::size_t GetCount() const {
		return 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	void Clear() {
	}
};


// A store that misses GetCount.
class MissingCountMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	void Clear() {
	}
};


// A store that misses Get.
class MissingGetMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return 0U;
	}


	void Clear() {
	}
};


// A store that misses Clear.
class MissingClearMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}
};


// A store whose GetCount is not const, so it cannot be read through a const store.
class NonConstCountMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	std::size_t GetCount() {
		return 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	void Clear() {
	}
};


// A store whose Store returns bool instead of ResultStatus.
class BoolStoreMember {
public:
	bool Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return true;
	}


	std::size_t GetCount() const {
		return 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	void Clear() {
	}
};


// A store whose GetCount returns int instead of std::size_t.
class IntCountMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	int GetCount() const {
		return 0;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	void Clear() {
	}
};


// A store whose Get returns a view instead of a RetainedMessage.
class ViewGetMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return 0U;
	}


	std::string_view Get(std::size_t) const {
		return std::string_view();
	}


	void Clear() {
	}
};


// A store whose Clear returns bool instead of void.
class BoolClearMember {
public:
	ResultStatus Store(std::string_view, std::span<const uint8>, Mqtt::QualityOfService) {
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t) const {
		return Mqtt::RetainedMessage{};
	}


	bool Clear() {
		return true;
	}
};


// A user's store, written as RetainedStore.h shows: it keeps one message in its own fields.
class OneMessageStore {
public:
	ResultStatus Store(std::string_view topic, std::span<const uint8> payload, Mqtt::QualityOfService quality) {
		if (payload.empty()) {
			present = false;
			return ResultStatus::ok;
		}

		present = true;
		lastTopic = topic;
		lastQuality = quality;
		return ResultStatus::ok;
	}


	std::size_t GetCount() const {
		return present ? 1U : 0U;
	}


	Mqtt::RetainedMessage Get(std::size_t index) const {
		Mqtt::RetainedMessage message;
		if (present && index == 0U) {
			message.topic = lastTopic;
			message.quality = lastQuality;
		}

		return message;
	}


	void Clear() {
		present = false;
	}


private:
	bool present = false;
	std::string_view lastTopic;
	Mqtt::QualityOfService lastQuality = Mqtt::QualityOfService::AtMostOnce;
};


static_assert(!Mqtt::RetainedStore<MissingStoreMember>, "A store without Store must not satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<MissingCountMember>, "A store without GetCount must not satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<MissingGetMember>, "A store without Get must not satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<MissingClearMember>, "A store without Clear must not satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<NonConstCountMember>, "GetCount must be const to satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<BoolStoreMember>, "Store must return ResultStatus to satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<IntCountMember>, "GetCount must return std::size_t to satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<ViewGetMember>, "Get must return RetainedMessage to satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<BoolClearMember>, "Clear must return void to satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<Mqtt::NoRetainedStore>, "The module-off store has no members and must not satisfy RetainedStore");
static_assert(!Mqtt::RetainedStore<int>, "A plain type must not satisfy RetainedStore");
static_assert(Mqtt::RetainedStore<Mqtt::MemoryRetainedStore<4U, 16U, 32U>>, "MemoryRetainedStore must satisfy RetainedStore");
static_assert(Mqtt::RetainedStore<OneMessageStore>, "A user's store with the four members must satisfy RetainedStore");


using Store = Mqtt::MemoryRetainedStore<4U, 16U, 32U>;


static std::span<const uint8> AsBytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
}


static bool PayloadIs(const Mqtt::RetainedMessage& message, std::string_view text) {
	return std::equal(message.payload.begin(), message.payload.end(), text.begin(), text.end());
}


// A store, a replace and a delete. The delete moves the last entry into the hole, so the indices stay dense, and the copy of the caller's
// bytes is kept after the caller changes them.
static void TestStoreReplaceAndDeleteKeepDenseIndices() {
	Store store;
	std::array<uint8, 3U> changing{ 'o', 'n', 'e' };
	VHAL_CHECK(store.Store("a/b", std::span<const uint8>(changing), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	changing[0] = 'X';
	VHAL_CHECK(store.Store("c/d", AsBytes("two"), Mqtt::QualityOfService::AtLeastOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("e", AsBytes("three"), Mqtt::QualityOfService::AtLeastOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 3U);
	VHAL_CHECK(PayloadIs(store.Get(0U), "one"));

	VHAL_CHECK(store.Store("c/d", AsBytes("TWO"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 3U);
	VHAL_CHECK(store.Get(1U).topic == "c/d");
	VHAL_CHECK(PayloadIs(store.Get(1U), "TWO"));
	VHAL_CHECK(store.Get(1U).quality == Mqtt::QualityOfService::AtMostOnce);

	VHAL_CHECK(store.Store("a/b", std::span<const uint8>(), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(store.Get(0U).topic == "e");
	VHAL_CHECK(PayloadIs(store.Get(0U), "three"));
	VHAL_CHECK(store.Get(0U).quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(store.Get(1U).topic == "c/d");
	VHAL_CHECK(PayloadIs(store.Get(1U), "TWO"));

	VHAL_CHECK(store.Store("missing", std::span<const uint8>(), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(store.Get(2U).topic.empty());
	VHAL_CHECK(store.Get(2U).payload.empty());
}


// A full store refuses a new topic with filled, and a replace of an existing topic still has room. A delete makes room for a new topic.
static void TestFullStoreRefusesNewTopicsOnly() {
	Mqtt::MemoryRetainedStore<2U, 16U, 32U> store;
	VHAL_CHECK(store.Store("a", AsBytes("1"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("b", AsBytes("2"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("c", AsBytes("3"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::filled);
	VHAL_CHECK_EQ(store.GetCount(), 2U);

	VHAL_CHECK(store.Store("a", AsBytes("9"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(PayloadIs(store.Get(0U), "9"));

	VHAL_CHECK(store.Store("b", std::span<const uint8>(), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("c", AsBytes("3"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 2U);
	VHAL_CHECK(store.Get(1U).topic == "c");
}


// A topic one byte longer than MaxTopicLength, and a payload one byte longer than MaxPayloadBytes, return outOfRange. A failed Store also removes
// the older message of its topic, so the store holds no message for it (MQTT-3.3.1-7).
static void TestTopicAndPayloadOneByteTooLarge() {
	Mqtt::MemoryRetainedStore<4U, 4U, 3U> store;
	VHAL_CHECK(store.Store("abcde", AsBytes("x"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK(store.Store("abcd", AsBytes("x"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("abcd", AsBytes("abc"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("abcd", AsBytes("abcd"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 0U);

	VHAL_CHECK(store.Store("ab", AsBytes("ok"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("ab", AsBytes("long"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::outOfRange);
	VHAL_CHECK_EQ(store.GetCount(), 0U);
}


// Clear removes every message, and the store takes new ones afterwards.
static void TestClearRemovesEveryMessage() {
	Store store;
	VHAL_CHECK(store.Store("a", AsBytes("1"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("b", AsBytes("2"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	store.Clear();
	VHAL_CHECK_EQ(store.GetCount(), 0U);
	VHAL_CHECK(store.Get(0U).topic.empty());

	VHAL_CHECK(store.Store("c", AsBytes("3"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK_EQ(store.GetCount(), 1U);
	VHAL_CHECK(store.Get(0U).topic == "c");
}


// The views of Get are read again after a Store: a replace shows the new payload, the same topic and the new quality, and the other entries
// keep their content.
static void TestViewsAfterAReplaceShowTheNewContent() {
	Store store;
	VHAL_CHECK(store.Store("a", AsBytes("1234"), Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(store.Store("b", AsBytes("bb"), Mqtt::QualityOfService::AtLeastOnce) == ResultStatus::ok);

	VHAL_CHECK(store.Store("a", AsBytes("xy"), Mqtt::QualityOfService::AtLeastOnce) == ResultStatus::ok);
	const Mqtt::RetainedMessage replaced = store.Get(0U);
	VHAL_CHECK(replaced.topic == "a");
	VHAL_CHECK(PayloadIs(replaced, "xy"));
	VHAL_CHECK(replaced.quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(store.Get(1U).topic == "b");
	VHAL_CHECK(PayloadIs(store.Get(1U), "bb"));
}


int main() {
	TestStoreReplaceAndDeleteKeepDenseIndices();
	TestFullStoreRefusesNewTopicsOnly();
	TestTopicAndPayloadOneByteTooLarge();
	TestClearRemovesEveryMessage();
	TestViewsAfterAReplaceShowTheNewContent();
	return VhalCheck::Finish("TestRetainedStore");
}
