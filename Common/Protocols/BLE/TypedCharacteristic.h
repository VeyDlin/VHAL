#pragma once
#include <Adapter/BLEAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>
#include <bit>
#include <cstring>
#include <type_traits>


// A characteristic that holds one trivially copyable value. The storage is inside the object, so the value is in the table and
// nothing else needs to keep a buffer alive. Set() writes the value, and Get() reads it back.
//
// On the air the value is little-endian, as GATT sends it. An integer or an enum is converted with ByteConverter, so the encoding
// does not depend on the host. Any other type is sent in its memory layout, which is little-endian on every VHAL target; the
// static_assert below stops a big-endian host from building that form.
//
// Get() returns invalidData when the stored length is not sizeof(T), which a remote write of another length can cause.
template<typename T>
class TypedCharacteristic : public BLEAdapter::CharacteristicStatic<sizeof(T)> {
	static_assert(std::is_trivially_copyable_v<T>, "TypedCharacteristic: the value must be trivially copyable");

public:
	TypedCharacteristic(BLEAdapter::Uuid uuid, BLEAdapter::Properties properties)
		: BLEAdapter::CharacteristicStatic<sizeof(T)>(uuid, properties) {
		// The value is zero until the application sets it, so a read before that is a valid value and not an empty one.
		Set(T{});
	}


	ResultStatus Set(const T& value) {
		std::array<uint8, sizeof(T)> bytes = Encode(value);
		return this->SetValue(bytes.data(), static_cast<uint16>(sizeof(T)));
	}


	Result<T> Get() const {
		if (this->GetLength() != sizeof(T)) {
			return ResultStatus::invalidData;
		}

		std::array<uint8, sizeof(T)> bytes = {};
		std::memcpy(bytes.data(), this->GetValue(), sizeof(T));
		return Decode(bytes);
	}


private:
	static std::array<uint8, sizeof(T)> Encode(const T& value) {
		if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
			return ByteConverter::ToBytes<T, ByteOrder::little>(value);
		} else {
			static_assert(std::endian::native == std::endian::little, "TypedCharacteristic: a struct is sent in its memory layout, which needs a little-endian host");

			std::array<uint8, sizeof(T)> bytes = {};
			std::memcpy(bytes.data(), &value, sizeof(T));
			return bytes;
		}
	}


	static T Decode(const std::array<uint8, sizeof(T)>& bytes) {
		if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
			return ByteConverter::FromBytes<T, ByteOrder::little>(std::span<const uint8>(bytes));
		} else {
			static_assert(std::endian::native == std::endian::little, "TypedCharacteristic: a struct is sent in its memory layout, which needs a little-endian host");

			T value = {};
			std::memcpy(&value, bytes.data(), sizeof(T));
			return value;
		}
	}
};
