#pragma once
#include <Adapter/BleAdapter.h>
#include <cerrno>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>


// Conversions between the BleAdapter contract and the Zephyr Bluetooth host. Static functions only, so the port keeps no state here.
class BleConversions {
public:
	// Storage of one UUID that the host keeps a pointer to. The host reads it for as long as the attribute that names it exists, so
	// the storage must live as long as the GATT table. Both members start with the host's bt_uuid, so &storage.shortUuid.uuid
	// is the UUID of either size.
	union UuidStorage {
		bt_uuid_16 shortUuid;
		bt_uuid_128 fullUuid;
	};


	// Fills the storage with the UUID, in the host's byte order: a 16-bit value in host order, a 128-bit value little-endian.
	// invalidParameter when the UUID is neither 2 nor 16 bytes long.
	static ResultStatus StoreUuid(const BleAdapter::Uuid& uuid, UuidStorage& storage) {
		if (uuid.size == 2) {
			storage.shortUuid.uuid.type = BT_UUID_TYPE_16;
			storage.shortUuid.val = ByteConverter::Get<uint16, ByteOrder::big>(uuid.bytes, 0);
			return ResultStatus::ok;
		}

		if (uuid.size == BleAdapter::Uuid::maxSize) {
			storage.fullUuid.uuid.type = BT_UUID_TYPE_128;
			for (uint8 index = 0; index < BleAdapter::Uuid::maxSize; index++) {
				storage.fullUuid.val[index] = uuid.bytes[BleAdapter::Uuid::maxSize - 1 - index];
			}

			return ResultStatus::ok;
		}

		return ResultStatus::invalidParameter;
	}


	static const bt_uuid *UuidOf(const UuidStorage& storage) {
		return &storage.shortUuid.uuid;
	}


	// The host's address is little-endian and the contract's is in the order printed, so the bytes are reversed.
	static BleAdapter::Address ToAddress(const bt_addr_le_t& address) {
		BleAdapter::Address result;
		for (uint8 index = 0; index < MacAddress::size; index++) {
			result.address.bytes[index] = address.a.val[MacAddress::size - 1 - index];
		}

		bool random = (address.type == BT_ADDR_LE_RANDOM) || (address.type == BT_ADDR_LE_RANDOM_ID);
		result.type = random ? BleAdapter::AddressType::Random : BleAdapter::AddressType::Public;
		return result;
	}


	static bt_addr_le_t ToBtAddress(const BleAdapter::Address& address) {
		bt_addr_le_t result = {};
		result.type = (address.type == BleAdapter::AddressType::Random) ? BT_ADDR_LE_RANDOM : BT_ADDR_LE_PUBLIC;
		for (uint8 index = 0; index < MacAddress::size; index++) {
			result.a.val[index] = address.address.bytes[MacAddress::size - 1 - index];
		}

		return result;
	}


	// The property bits of a characteristic declaration (bt_gatt_chrc.properties).
	static uint8 ToChrcProperties(const BleAdapter::Properties& properties) {
		uint8 result = 0;
		if (properties.read) {
			result |= BT_GATT_CHRC_READ;
		}

		if (properties.write) {
			result |= BT_GATT_CHRC_WRITE;
		}

		if (properties.writeWithoutResponse) {
			result |= BT_GATT_CHRC_WRITE_WITHOUT_RESP;
		}

		if (properties.notify) {
			result |= BT_GATT_CHRC_NOTIFY;
		}

		if (properties.indicate) {
			result |= BT_GATT_CHRC_INDICATE;
		}

		return result;
	}


	// The permission of a read: Encrypted needs an encrypted link, Authenticated an authenticated one (bt_gatt_perm, gatt.h).
	static uint8 ReadPermission(BleAdapter::Security security) {
		switch (security) {
			case BleAdapter::Security::Encrypted:
				return BT_GATT_PERM_READ_ENCRYPT;

			case BleAdapter::Security::Authenticated:
				return BT_GATT_PERM_READ_AUTHEN;

			default:
				return BT_GATT_PERM_READ;
		}
	}


	static uint8 WritePermission(BleAdapter::Security security) {
		switch (security) {
			case BleAdapter::Security::Encrypted:
				return BT_GATT_PERM_WRITE_ENCRYPT;

			case BleAdapter::Security::Authenticated:
				return BT_GATT_PERM_WRITE_AUTHEN;

			default:
				return BT_GATT_PERM_WRITE;
		}
	}


	// Maps a negative errno from the host, or 0. The host's errno values are those of Zephyr's error.h (errno codes returned by the bt_* calls).
	static ResultStatus MapError(int error) {
		if (error == 0) {
			return ResultStatus::ok;
		}

		switch (error) {
			case -EALREADY:
			case -EBUSY:
			case -EAGAIN:
				return ResultStatus::busy;

			case -ENOTCONN:
				return ResultStatus::noConnection;

			case -EINVAL:
			case -EMSGSIZE:
				return ResultStatus::invalidParameter;

			case -ENOMEM:
			case -ENOBUFS:
				return ResultStatus::outOfMemory;

			case -ENOTSUP:
			case -ENOSYS:
				return ResultStatus::notSupported;

			case -ENOENT:
				return ResultStatus::notExist;

			default:
				return ResultStatus::error;
		}
	}
};
