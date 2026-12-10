#pragma once
#include <Adapter/BLEAdapter.h>
#include <cstring>


// The Characteristic User Description descriptor (0x2901): a read-only UTF-8 text that names a characteristic for the user.
// The text is not copied. Its bytes must outlive the descriptor, so pass a string literal or a const array. nullptr is an empty text.
class CharacteristicUserDescription : public BLEAdapter::Descriptor {
public:
	static constexpr uint16 descriptorUuid = 0x2901;


	explicit CharacteristicUserDescription(const char *text)
		: BLEAdapter::Descriptor(
			BLEAdapter::Uuid(descriptorUuid),
			{ .read = true },
			reinterpret_cast<const uint8 *>(text != nullptr ? text : ""),
			static_cast<uint16>(text != nullptr ? std::strlen(text) : 0)
		) {
	}
};
