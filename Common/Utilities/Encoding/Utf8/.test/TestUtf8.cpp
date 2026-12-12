// The UTF-8 check of RFC 3629: the whole-text check and the incremental Validator. Every byte sequence here is written out by hand
// from the RFC tables, not produced by the code under test. The Validator is also run one byte at a time, and the constant
// expressions are checked at compile time.
#include <Utilities/Encoding/Utf8/Utf8.h>
#include <VhalCheck.h>
#include <initializer_list>
#include <string>
#include <string_view>


// Checks the bytes as one text.
static bool Valid(std::initializer_list<uint8> bytes) {
	std::string text;
	for (uint8 byte : bytes) {
		text.push_back(static_cast<char>(byte));
	}

	return Utf8::IsValid(std::string_view(text));
}


// Feeds the bytes to a Validator one at a time, as a socket read might deliver them. The result is true when every byte is accepted
// and no character is left open.
static bool ValidByByte(std::initializer_list<uint8> bytes) {
	Utf8::Validator validator;
	for (uint8 byte : bytes) {
		if (!validator.Feed(byte)) {
			return false;
		}
	}

	return validator.Complete();
}


// Both ways of checking agree on the bytes.
static bool BothAgree(std::initializer_list<uint8> bytes, bool expected) {
	return Valid(bytes) == expected && ValidByByte(bytes) == expected;
}


static void AsciiIsValid() {
	VHAL_CHECK(BothAgree({}, true));
	VHAL_CHECK(BothAgree({ 0x00 }, true));
	VHAL_CHECK(BothAgree({ 'a', 'B', '~', 0x7F }, true));
	VHAL_CHECK(BothAgree({ 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xFF }, false));
}


static void TwoByteCharactersAreValidAtTheirRangeEnds() {
	VHAL_CHECK(BothAgree({ 0xC2, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xC3, 0xA9 }, true));
	VHAL_CHECK(BothAgree({ 0xDF, 0xBF }, true));
	VHAL_CHECK(BothAgree({ 0xC2, 0x7F }, false));
	VHAL_CHECK(BothAgree({ 0xC2, 0xC0 }, false));
	VHAL_CHECK(BothAgree({ 0xC2 }, false));
	VHAL_CHECK(BothAgree({ 0xC2, 0x41 }, false));
}


static void ThreeByteCharactersAreValidAtTheirRangeEnds() {
	VHAL_CHECK(BothAgree({ 0xE0, 0xA0, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xE2, 0x82, 0xAC }, true));
	VHAL_CHECK(BothAgree({ 0xED, 0x9F, 0xBF }, true));
	VHAL_CHECK(BothAgree({ 0xEE, 0x80, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xEF, 0xBF, 0xBF }, true));
	VHAL_CHECK(BothAgree({ 0xE2, 0x82 }, false));
	VHAL_CHECK(BothAgree({ 0xE2, 0x82, 0x41 }, false));
}


static void FourByteCharactersAreValidAtTheirRangeEnds() {
	VHAL_CHECK(BothAgree({ 0xF0, 0x90, 0x80, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xF0, 0x9F, 0x98, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xF1, 0x80, 0x80, 0x80 }, true));
	VHAL_CHECK(BothAgree({ 0xF3, 0xBF, 0xBF, 0xBF }, true));
	VHAL_CHECK(BothAgree({ 0xF4, 0x8F, 0xBF, 0xBF }, true));
	VHAL_CHECK(BothAgree({ 0xF0, 0x90, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xF0, 0x9F, 0x98 }, false));
}


static void OverlongFormsAreRejected() {
	VHAL_CHECK(BothAgree({ 0xC0, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xC0, 0xAF }, false));
	VHAL_CHECK(BothAgree({ 0xC1, 0xBF }, false));
	VHAL_CHECK(BothAgree({ 0xE0, 0x80, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xE0, 0x9F, 0xBF }, false));
	VHAL_CHECK(BothAgree({ 0xF0, 0x80, 0x80, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xF0, 0x8F, 0xBF, 0xBF }, false));
}


static void EncodedSurrogatesAreRejected() {
	VHAL_CHECK(BothAgree({ 0xED, 0xA0, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xED, 0xAE, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xED, 0xBF, 0xBF }, false));
}


static void CodePointsAboveTenFFFFAreRejected() {
	VHAL_CHECK(BothAgree({ 0xF4, 0x90, 0x80, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xF4, 0xBF, 0xBF, 0xBF }, false));
	VHAL_CHECK(BothAgree({ 0xF5, 0x80, 0x80, 0x80 }, false));
	VHAL_CHECK(BothAgree({ 0xF7, 0xBF, 0xBF, 0xBF }, false));
	VHAL_CHECK(BothAgree({ 0xF8, 0x88, 0x80, 0x80, 0x80 }, false));
}


static void TruncatedSequencesAreRejected() {
	VHAL_CHECK(BothAgree({ 0xC3 }, false));
	VHAL_CHECK(BothAgree({ 0xE2 }, false));
	VHAL_CHECK(BothAgree({ 0xF0, 0x9F }, false));
	VHAL_CHECK(BothAgree({ 0x80 }, false));
	VHAL_CHECK(BothAgree({ 'a', 0xE2, 0x82 }, false));
	VHAL_CHECK(BothAgree({ 'a', 0xE2, 0x82, 0xAC, 'b' }, true));
}


static void ValidatorRejectsAtTheFirstBadByte() {
	Utf8::Validator overlong;
	VHAL_CHECK(overlong.Feed(0xE0));
	VHAL_CHECK(!overlong.Complete());
	VHAL_CHECK(!overlong.Feed(0x80));

	Utf8::Validator surrogate;
	VHAL_CHECK(surrogate.Feed(0xED));
	VHAL_CHECK(!surrogate.Feed(0xA0));

	Utf8::Validator lead;
	VHAL_CHECK(!lead.Feed(0xFF));
}


static void ValidatorCarriesACharacterAcrossFeeds() {
	Utf8::Validator validator;
	VHAL_CHECK(validator.Feed(0xE2));
	VHAL_CHECK(!validator.Complete());
	VHAL_CHECK(validator.Feed(0x82));
	VHAL_CHECK(!validator.Complete());
	VHAL_CHECK(validator.Feed(0xAC));
	VHAL_CHECK(validator.Complete());
	VHAL_CHECK(validator.Feed('x'));
	VHAL_CHECK(validator.Complete());
}


static void FeedingByteByByteMatchesTheWholeText() {
	VHAL_CHECK(ValidByByte({ 'h', 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80 }));
	VHAL_CHECK(!ValidByByte({ 'h', 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98 }));
	VHAL_CHECK(!ValidByByte({ 0xE0, 0x80, 0x80 }));
	VHAL_CHECK(!ValidByByte({ 0xED, 0xA0, 0x80 }));
}


// The same checks at compile time. The functions are constexpr, so these fail the build when they are not.
static constexpr bool ValidatorIsAConstantExpression() {
	Utf8::Validator validator;
	bool accepted = validator.Feed(0xF0) && validator.Feed(0x9F) && validator.Feed(0x98) && validator.Feed(0x80);
	return accepted && validator.Complete();
}


static_assert(Utf8::IsValid("h\xC3\xA9"));
static_assert(Utf8::IsValid(""));
static_assert(!Utf8::IsValid("\xED\xA0\x80"));
static_assert(!Utf8::IsValid("\xE2\x82"));
static_assert(ValidatorIsAConstantExpression());


int main() {
	AsciiIsValid();
	TwoByteCharactersAreValidAtTheirRangeEnds();
	ThreeByteCharactersAreValidAtTheirRangeEnds();
	FourByteCharactersAreValidAtTheirRangeEnds();
	OverlongFormsAreRejected();
	EncodedSurrogatesAreRejected();
	CodePointsAboveTenFFFFAreRejected();
	TruncatedSequencesAreRejected();
	ValidatorRejectsAtTheFirstBadByte();
	ValidatorCarriesACharacterAcrossFeeds();
	FeedingByteByByteMatchesTheWholeText();
	return VhalCheck::Finish("TestUtf8");
}
