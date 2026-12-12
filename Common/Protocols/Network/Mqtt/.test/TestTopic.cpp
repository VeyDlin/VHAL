// The topic rules of MQTT 3.1.1 section 4.7 and MQTT 5.0 section 4.7: the examples given in the spec, and the edge cases of the
// wildcard placement, the empty levels, the $ rule and the string limits. Each expected result is taken from the spec text, not
// from the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <cstddef>
#include <string>
#include <string_view>


using Mqtt::Topic;


// ---------------------------------------------------------------------------------------------------------------------
// Compile-time checks of the matcher: the results are known before the program runs.

static_assert(Topic::Matches("sport/tennis/player1/#", "sport/tennis/player1"));
static_assert(Topic::Matches("sport/#", "sport"));
static_assert(!Topic::Matches("sport/+", "sport"));
static_assert(!Topic::Matches("#", "$SYS/monitor"));
static_assert(Topic::Matches("$SYS/#", "$SYS/monitor/Clients"));
static_assert(!Topic::Matches("+/monitor/Clients", "$SYS/monitor/Clients"));


// ---------------------------------------------------------------------------------------------------------------------
// Topic Names (MQTT 3.1.1 section 4.7.1 and 4.7.3)

static void AcceptsValidTopicNames() {
	VHAL_CHECK(Topic::IsValidName("a"));
	VHAL_CHECK(Topic::IsValidName("/"));
	VHAL_CHECK(Topic::IsValidName("//"));
	VHAL_CHECK(Topic::IsValidName("/finance"));
	VHAL_CHECK(Topic::IsValidName("sport/tennis/"));
	VHAL_CHECK(Topic::IsValidName("sport/tennis/player1"));
	VHAL_CHECK(Topic::IsValidName("$SYS/broker/clients"));
	VHAL_CHECK(Topic::IsValidName("Accounts"));
	VHAL_CHECK(Topic::IsValidName("ACCOUNTS"));
	VHAL_CHECK(Topic::IsValidName("with space"));
	VHAL_CHECK(Topic::IsValidName("\xE2\x82\xAC"));
	VHAL_CHECK(Topic::IsValidName("\xF0\x9D\x84\x9E/x"));
}


static void RejectsWildcardsInTopicNames() {
	VHAL_CHECK(!Topic::IsValidName("+"));
	VHAL_CHECK(!Topic::IsValidName("#"));
	VHAL_CHECK(!Topic::IsValidName("a/+"));
	VHAL_CHECK(!Topic::IsValidName("a/#"));
	VHAL_CHECK(!Topic::IsValidName("sport+"));
	VHAL_CHECK(!Topic::IsValidName("+a"));
}


static void RejectsEmptyAndBrokenTopicNames() {
	VHAL_CHECK(!Topic::IsValidName(""));
	VHAL_CHECK(!Topic::IsValidName(std::string_view("a\0b", 3)));
	VHAL_CHECK(!Topic::IsValidName("\xC3"));
	VHAL_CHECK(!Topic::IsValidName("\xED\xA0\x80"));
	VHAL_CHECK(!Topic::IsValidName("\xC0\xAF"));
}


static void TopicNameLengthLimitIs65535Bytes() {
	std::string longest(65535, 'a');
	VHAL_CHECK(Topic::IsValidName(longest));

	std::string tooLong(65536, 'a');
	VHAL_CHECK(!Topic::IsValidName(tooLong));

	// Three bytes per character: 21844 characters are 65532 bytes, so three more bytes make 65535 and four make 65536.
	std::string threeBytes;
	for (int index = 0; index < 21844; index++) {
		threeBytes += "\xE2\x82\xAC";
	}

	VHAL_CHECK_EQ(threeBytes.size(), 65532);
	VHAL_CHECK(Topic::IsValidName(threeBytes + "abc"));
	VHAL_CHECK(!Topic::IsValidName(threeBytes + "abcd"));
}


// ---------------------------------------------------------------------------------------------------------------------
// Topic Filters (MQTT 3.1.1 section 4.7.1)

static void AcceptsValidTopicFilters() {
	VHAL_CHECK(Topic::IsValidFilter("+"));
	VHAL_CHECK(Topic::IsValidFilter("#"));
	VHAL_CHECK(Topic::IsValidFilter("/"));
	VHAL_CHECK(Topic::IsValidFilter("+/+"));
	VHAL_CHECK(Topic::IsValidFilter("+/tennis/#"));
	VHAL_CHECK(Topic::IsValidFilter("sport/tennis/+"));
	VHAL_CHECK(Topic::IsValidFilter("sport/+/player1"));
	VHAL_CHECK(Topic::IsValidFilter("sport/tennis/player1/#"));
	VHAL_CHECK(Topic::IsValidFilter("sport/#"));
	VHAL_CHECK(Topic::IsValidFilter("/#"));
	VHAL_CHECK(Topic::IsValidFilter("+/#"));
	VHAL_CHECK(Topic::IsValidFilter("//+"));
	VHAL_CHECK(Topic::IsValidFilter("$SYS/#"));
}


static void RejectsMisplacedWildcardsInTopicFilters() {
	VHAL_CHECK(!Topic::IsValidFilter("sport+"));
	VHAL_CHECK(!Topic::IsValidFilter("sport/tennis#"));
	VHAL_CHECK(!Topic::IsValidFilter("sport/tennis/#/ranking"));
	VHAL_CHECK(!Topic::IsValidFilter("#/"));
	VHAL_CHECK(!Topic::IsValidFilter("#a"));
	VHAL_CHECK(!Topic::IsValidFilter("a#/"));
	VHAL_CHECK(!Topic::IsValidFilter("+a"));
	VHAL_CHECK(!Topic::IsValidFilter("a+"));
	VHAL_CHECK(!Topic::IsValidFilter("a/+b"));
	VHAL_CHECK(!Topic::IsValidFilter("##"));
	VHAL_CHECK(!Topic::IsValidFilter("++"));
	VHAL_CHECK(!Topic::IsValidFilter("a/#/#"));
}


static void RejectsEmptyAndBrokenTopicFilters() {
	VHAL_CHECK(!Topic::IsValidFilter(""));
	VHAL_CHECK(!Topic::IsValidFilter(std::string_view("a\0b", 3)));
	VHAL_CHECK(!Topic::IsValidFilter("sport/\xFF"));
	VHAL_CHECK(!Topic::IsValidFilter("\xED\xBF\xBF"));
}


static void TopicFilterLengthLimitIs65535Bytes() {
	std::string longest = "a/" + std::string(65533, 'b');
	VHAL_CHECK(Topic::IsValidFilter(longest));

	std::string tooLong = "a/" + std::string(65534, 'b');
	VHAL_CHECK(!Topic::IsValidFilter(tooLong));
}


// ---------------------------------------------------------------------------------------------------------------------
// Matching (MQTT 3.1.1 section 4.7.1 examples, section 4.7.2 and 4.7.3)

static void MultiLevelWildcardMatchesItsLevelsAndTheParent() {
	VHAL_CHECK(Topic::Matches("sport/tennis/player1/#", "sport/tennis/player1"));
	VHAL_CHECK(Topic::Matches("sport/tennis/player1/#", "sport/tennis/player1/ranking"));
	VHAL_CHECK(Topic::Matches("sport/tennis/player1/#", "sport/tennis/player1/score/wimbledon"));
	VHAL_CHECK(!Topic::Matches("sport/tennis/player1/#", "sport/tennis/player2"));
	VHAL_CHECK(Topic::Matches("sport/#", "sport"));
	VHAL_CHECK(Topic::Matches("sport/#", "sport/"));
	VHAL_CHECK(!Topic::Matches("sport/#", "sportx"));
	VHAL_CHECK(!Topic::Matches("sport/tennis/#", "sport"));
}


static void HashAloneMatchesEveryNameButNotDollarNames() {
	VHAL_CHECK(Topic::Matches("#", "sport"));
	VHAL_CHECK(Topic::Matches("#", "sport/tennis/player1"));
	VHAL_CHECK(Topic::Matches("#", "/finance"));
	VHAL_CHECK(Topic::Matches("#", "/"));
	VHAL_CHECK(!Topic::Matches("#", "$SYS"));
	VHAL_CHECK(!Topic::Matches("#", "$SYS/monitor/Clients"));
}


static void SingleLevelWildcardMatchesOneLevel() {
	VHAL_CHECK(Topic::Matches("sport/tennis/+", "sport/tennis/player1"));
	VHAL_CHECK(Topic::Matches("sport/tennis/+", "sport/tennis/player2"));
	VHAL_CHECK(!Topic::Matches("sport/tennis/+", "sport/tennis/player1/ranking"));
	VHAL_CHECK(!Topic::Matches("sport/tennis/+", "sport/tennis"));
	VHAL_CHECK(!Topic::Matches("sport/+", "sport"));
	VHAL_CHECK(Topic::Matches("sport/+", "sport/"));
	VHAL_CHECK(Topic::Matches("sport/+/player1", "sport/tennis/player1"));
	VHAL_CHECK(Topic::Matches("+/tennis/#", "sport/tennis/player1/ranking"));
}


static void SingleLevelWildcardMatchesEmptyLevels() {
	VHAL_CHECK(Topic::Matches("+/+", "/finance"));
	VHAL_CHECK(Topic::Matches("/+", "/finance"));
	VHAL_CHECK(!Topic::Matches("+", "/finance"));
	VHAL_CHECK(Topic::Matches("+", "finance"));
	VHAL_CHECK(Topic::Matches("/", "/"));
	VHAL_CHECK(!Topic::Matches("+/+", "//"));
	VHAL_CHECK(Topic::Matches("+/+/+", "//"));
	VHAL_CHECK(!Topic::Matches("/", "//"));
}


static void DollarNamesAreNotMatchedByLeadingWildcards() {
	VHAL_CHECK(!Topic::Matches("+/monitor/Clients", "$SYS/monitor/Clients"));
	VHAL_CHECK(!Topic::Matches("+/+/Clients", "$SYS/monitor/Clients"));
	VHAL_CHECK(!Topic::Matches("#", "$SYS/monitor/Clients"));
	VHAL_CHECK(!Topic::Matches("+", "$SYS"));
	VHAL_CHECK(Topic::Matches("$SYS/#", "$SYS/monitor/Clients"));
	VHAL_CHECK(Topic::Matches("$SYS/#", "$SYS"));
	VHAL_CHECK(Topic::Matches("$SYS/monitor/+", "$SYS/monitor/Clients"));
	VHAL_CHECK(Topic::Matches("$SYS", "$SYS"));
	VHAL_CHECK(!Topic::Matches("$SYS/+", "$SYS"));
}


static void MatchingIsCaseSensitiveAndExact() {
	VHAL_CHECK(Topic::Matches("Accounts", "Accounts"));
	VHAL_CHECK(!Topic::Matches("Accounts", "ACCOUNTS"));
	VHAL_CHECK(!Topic::Matches("sport/tennis", "sport/tennis/"));
	VHAL_CHECK(!Topic::Matches("sport/tennis/", "sport/tennis"));
	VHAL_CHECK(Topic::Matches("sport/tennis/", "sport/tennis/"));
	VHAL_CHECK(!Topic::Matches("a/b", "a/b/c"));
	VHAL_CHECK(!Topic::Matches("a/+", "a/b/c"));
	VHAL_CHECK(!Topic::Matches("a/b/c", "a/b"));
}


int main() {
	AcceptsValidTopicNames();
	RejectsWildcardsInTopicNames();
	RejectsEmptyAndBrokenTopicNames();
	TopicNameLengthLimitIs65535Bytes();
	AcceptsValidTopicFilters();
	RejectsMisplacedWildcardsInTopicFilters();
	RejectsEmptyAndBrokenTopicFilters();
	TopicFilterLengthLimitIs65535Bytes();
	MultiLevelWildcardMatchesItsLevelsAndTheParent();
	HashAloneMatchesEveryNameButNotDollarNames();
	SingleLevelWildcardMatchesOneLevel();
	SingleLevelWildcardMatchesEmptyLevels();
	DollarNamesAreNotMatchedByLeadingWildcards();
	MatchingIsCaseSensitiveAndExact();
	return VhalCheck::Finish("TestTopic");
}
