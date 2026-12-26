#pragma once
#include <Adapter/BleAdapter.h>
#include "BleConversions.h"
#include <cstddef>
#include <cstring>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>


// The GATT database of BleAdapterZephyr, built from the Service list. All arrays are members, sized by the Kconfig limits, so the table
// uses no heap. The host keeps pointers to the attributes, the UUIDs, the declarations and the CCC data, so this object must not be
// copied or moved, and it must outlive the radio.
//
// Build() checks the list and fills the arrays. Register() adds the services to the host and reads the handles back into the
// characteristics. Unregister() takes them out again and clears the handles, so a later start builds a valid table.
//
// Each characteristic has one attribute array entry for its declaration, one for its value, one for its Client Characteristic
// Configuration when it has notify or indicate, and one for each descriptor. The Service list is walked in the order it was built.
template<uint8 Services, uint8 Characteristics, uint8 Descriptors, uint8 Connections>
class BleGattTable {
public:
	// The sums can pass 255 when every Kconfig limit is at its largest, so they are counted in 16 bits.
	static constexpr uint16 maxAttributes = static_cast<uint16>(Services) + 3U * Characteristics + Descriptors;
	static constexpr uint16 maxUuids = static_cast<uint16>(Services) + Characteristics + Descriptors;


	// The records of the characteristics. The host keeps pointers to declaration and ccc, and the CCC callback finds the record from the
	// CCC attribute's data (see OnConfigurationWrite()).
	// Receives a change of the configuration of a characteristic: the context, the characteristic, the connection and the new flags. The host
	// has not stored the change yet when the write callback runs (gatt.c, bt_gatt_attr_write_ccc), so the sink records the change and the
	// application's onSubscribe runs later, from the queue of the adapter.
	using SubscriptionSink = void (*)(void *context, BleAdapter::Characteristic &characteristic, BleAdapter::ConnectionHandle connection,
		bool notify, bool indicate);

	struct CharacteristicRecord {
		bt_gatt_chrc declaration = {};
		bt_gatt_ccc_managed_user_data ccc = {};
		BleAdapter::Characteristic *owner = nullptr;
		bt_gatt_attr *valueAttribute = nullptr;

		// Where a change of the configuration goes, and the context that the sink gets (see SubscriptionSink).
		SubscriptionSink sink = nullptr;
		void *context = nullptr;

		// The flags that the application was told last, for each connection.
		uint8 told[Connections] = {};
	};


private:
	static constexpr uint8 toldNotify = 0x01U;
	static constexpr uint8 toldIndicate = 0x02U;

	bt_gatt_service services[Services] = {};
	bt_gatt_attr attributes[maxAttributes] = {};
	CharacteristicRecord records[Characteristics] = {};
	BleConversions::UuidStorage uuids[maxUuids] = {};

	uint8 serviceCount = 0;
	uint8 characteristicCount = 0;
	uint8 registeredCount = 0;


public:
	// Checks the list and fills the arrays. Memory only: the host is not touched. outOfRange when there are more services, characteristics or
	// descriptors than the arrays hold. invalidParameter for a UUID of another size, a constant value with a write property, a
	// constant descriptor with write permission, or a descriptor with the Client Characteristic Configuration UUID.
	ResultStatus Build(BleAdapter::Service *first, SubscriptionSink sink, void *context) {
		serviceCount = 0;
		characteristicCount = 0;
		registeredCount = 0;

		uint16 attributeCount = 0;
		uint16 uuidCount = 0;
		uint16 descriptorCount = 0;

		for (BleAdapter::Service *service = first; service != nullptr; service = service->next) {
			if (serviceCount >= Services) {
				return ResultStatus::outOfRange;
			}

			ResultStatus status = BleConversions::StoreUuid(service->uuid, uuids[uuidCount]);
			if (status != ResultStatus::ok) {
				return status;
			}

			const uint16 serviceAttributeStart = attributeCount;
			bt_gatt_attr& serviceAttribute = attributes[attributeCount];
			attributeCount++;
			serviceAttribute.uuid = BT_UUID_GATT_PRIMARY;
			serviceAttribute.read = bt_gatt_attr_read_service;
			serviceAttribute.write = nullptr;
			serviceAttribute.user_data = const_cast<bt_uuid *>(BleConversions::UuidOf(uuids[uuidCount]));
			serviceAttribute.handle = 0;
			serviceAttribute.perm = BT_GATT_PERM_READ;
			uuidCount++;

			for (BleAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (characteristicCount >= Characteristics) {
					return ResultStatus::outOfRange;
				}

				const BleAdapter::Properties& properties = characteristic->properties;
				bool writable = properties.write || properties.writeWithoutResponse;
				if (characteristic->IsConstant() && writable) {
					return ResultStatus::invalidParameter;
				}

				status = BleConversions::StoreUuid(characteristic->uuid, uuids[uuidCount]);
				if (status != ResultStatus::ok) {
					return status;
				}

				CharacteristicRecord& record = records[characteristicCount];
				record = CharacteristicRecord();
				record.owner = characteristic;
				record.sink = sink;
				record.context = context;
				record.declaration.uuid = BleConversions::UuidOf(uuids[uuidCount]);
				record.declaration.value_handle = 0;
				record.declaration.properties = BleConversions::ToChrcProperties(properties);
				record.ccc.cfg_write = OnConfigurationWrite;
				uuidCount++;

				bt_gatt_attr& declarationAttribute = attributes[attributeCount];
				attributeCount++;
				declarationAttribute.uuid = BT_UUID_GATT_CHRC;
				declarationAttribute.read = bt_gatt_attr_read_chrc;
				declarationAttribute.write = nullptr;
				declarationAttribute.user_data = &record.declaration;
				declarationAttribute.handle = 0;
				declarationAttribute.perm = BT_GATT_PERM_READ;

				bt_gatt_attr& valueAttribute = attributes[attributeCount];
				attributeCount++;
				valueAttribute.uuid = BleConversions::UuidOf(uuids[uuidCount - 1]);
				valueAttribute.read = ReadCharacteristic;
				valueAttribute.write = writable ? WriteCharacteristic : nullptr;
				valueAttribute.user_data = characteristic;
				valueAttribute.handle = 0;
				valueAttribute.perm = 0;
				if (properties.read) {
					valueAttribute.perm |= BleConversions::ReadPermission(characteristic->readSecurity);
				}

				if (writable) {
					valueAttribute.perm |= BleConversions::WritePermission(characteristic->writeSecurity);
				}

				record.valueAttribute = &valueAttribute;

				// The host finds a characteristic's CCC by walking back from it to the value and declaration (gatt.c, ccc_get_chrc_props), so it
				// follows the value directly. A characteristic with notify or indicate gets one.
				if (properties.notify || properties.indicate) {
					bt_gatt_attr& cccAttribute = attributes[attributeCount];
					attributeCount++;
					cccAttribute.uuid = BT_UUID_GATT_CCC;
					cccAttribute.read = bt_gatt_attr_read_ccc;
					cccAttribute.write = bt_gatt_attr_write_ccc;
					cccAttribute.user_data = &record.ccc;
					cccAttribute.handle = 0;
					// The peer writes its subscription under the characteristic's read security, so an encrypted characteristic cannot be
					// subscribed to over an open link. Reading the configuration stays open.
					cccAttribute.perm = BT_GATT_PERM_READ | BleConversions::WritePermission(characteristic->readSecurity);
				}

				for (BleAdapter::Descriptor *descriptor = characteristic->descriptors; descriptor != nullptr; descriptor = descriptor->next) {
					if (descriptorCount >= Descriptors) {
						return ResultStatus::outOfRange;
					}

					if (descriptor->uuid == BleAdapter::Uuid(BleAdapter::clientCharacteristicConfigurationUuid)) {
						return ResultStatus::invalidParameter;
					}

					if (descriptor->IsConstant() && descriptor->permissions.write) {
						return ResultStatus::invalidParameter;
					}

					status = BleConversions::StoreUuid(descriptor->uuid, uuids[uuidCount]);
					if (status != ResultStatus::ok) {
						return status;
					}

					bt_gatt_attr& descriptorAttribute = attributes[attributeCount];
					attributeCount++;
					descriptorAttribute.uuid = BleConversions::UuidOf(uuids[uuidCount]);
					descriptorAttribute.read = ReadDescriptor;
					descriptorAttribute.write = descriptor->permissions.write ? WriteDescriptor : nullptr;
					descriptorAttribute.user_data = descriptor;
					descriptorAttribute.handle = 0;
					descriptorAttribute.perm = 0;
					if (descriptor->permissions.read) {
						descriptorAttribute.perm |= BleConversions::ReadPermission(descriptor->readSecurity);
					}

					if (descriptor->permissions.write) {
						descriptorAttribute.perm |= BleConversions::WritePermission(descriptor->writeSecurity);
					}

					uuidCount++;
					descriptorCount++;
				}

				characteristicCount++;
			}

			services[serviceCount].attrs = &attributes[serviceAttributeStart];
			services[serviceCount].attr_count = attributeCount - serviceAttributeStart;
			serviceCount++;
		}

		return ResultStatus::ok;
	}


	// Registers the services with the host. Call it before bt_enable(): the host accepts a service until settings are loaded, and it
	// refuses one after the start (bt_gatt_service_register, gatt.c). The handles of the values are read back into the characteristics.
	ResultStatus Register() {
		for (uint8 index = 0; index < serviceCount; index++) {
			int rc = bt_gatt_service_register(&services[index]);
			if (rc != 0) {
				Unregister();
				return BleConversions::MapError(rc);
			}

			registeredCount++;
		}

		for (uint8 index = 0; index < characteristicCount; index++) {
			CharacteristicRecord& record = records[index];
			record.owner->valueHandle = bt_gatt_attr_get_handle(record.valueAttribute);
			record.declaration.value_handle = record.owner->valueHandle;
		}

		return ResultStatus::ok;
	}


	// Takes the services out of the host and clears the handles of the characteristics. A call with nothing registered does nothing.
	void Unregister() {
		for (uint8 index = 0; index < registeredCount; index++) {
			bt_gatt_service_unregister(&services[index]);
		}

		registeredCount = 0;

		for (uint8 index = 0; index < characteristicCount; index++) {
			records[index].owner->valueHandle = 0;
			records[index].declaration.value_handle = 0;
		}
	}


	// The attribute of the value of the characteristic, or nullptr when the characteristic is not in the table.
	bt_gatt_attr *FindValueAttribute(const BleAdapter::Characteristic& characteristic) {
		for (uint8 index = 0; index < characteristicCount; index++) {
			if (records[index].owner == &characteristic) {
				return records[index].valueAttribute;
			}
		}

		return nullptr;
	}


	uint8 GetCharacteristicCount() const {
		return characteristicCount;
	}


	const CharacteristicRecord& GetRecord(uint8 index) const {
		return records[index];
	}


	// Keeps what the application is told about a subscription. False when it knows these flags already, and for a characteristic that is not in
	// the table. Only the thread that raises the callbacks calls it.
	bool Tell(const BleAdapter::Characteristic& characteristic, BleAdapter::ConnectionHandle connection, bool notify, bool indicate) {
		uint8 flags = static_cast<uint8>((notify ? toldNotify : 0U) | (indicate ? toldIndicate : 0U));
		for (uint8 index = 0; index < characteristicCount; index++) {
			if (records[index].owner == &characteristic && connection < Connections && records[index].told[connection] != flags) {
				records[index].told[connection] = flags;
				return true;
			}
		}

		return false;
	}


private:
	static BleAdapter::ConnectionHandle ConnectionIndex(const bt_conn *conn) {
		return static_cast<BleAdapter::ConnectionHandle>(bt_conn_index(conn));
	}


	// onRead runs at offset 0 only, so a long read gets one consistent value: the host asks for the whole value again at each offset.
	static ssize_t ReadCharacteristic(bt_conn *conn, const bt_gatt_attr *attr, void *buffer, uint16 length, uint16 offset) {
		BleAdapter::Characteristic *characteristic = static_cast<BleAdapter::Characteristic *>(attr->user_data);
		if (offset == 0 && characteristic->onRead != nullptr) {
			characteristic->onRead(ConnectionIndex(conn));
		}

		return bt_gatt_attr_read(conn, attr, buffer, length, offset, characteristic->GetValue(), characteristic->GetLength());
	}


	static ssize_t ReadDescriptor(bt_conn *conn, const bt_gatt_attr *attr, void *buffer, uint16 length, uint16 offset) {
		BleAdapter::Descriptor *descriptor = static_cast<BleAdapter::Descriptor *>(attr->user_data);
		if (offset == 0 && descriptor->onRead != nullptr) {
			descriptor->onRead(ConnectionIndex(conn));
		}

		return bt_gatt_attr_read(conn, attr, buffer, length, offset, descriptor->GetValue(), descriptor->GetLength());
	}


	static ssize_t WriteCharacteristic(bt_conn *conn, const bt_gatt_attr *attr, const void *buffer, uint16 length, uint16 offset, uint8 flags) {
		BleAdapter::Characteristic *characteristic = static_cast<BleAdapter::Characteristic *>(attr->user_data);
		return StoreWrite(conn, *characteristic, characteristic->onWrite, buffer, length, offset, flags);
	}


	static ssize_t WriteDescriptor(bt_conn *conn, const bt_gatt_attr *attr, const void *buffer, uint16 length, uint16 offset, uint8 flags) {
		BleAdapter::Descriptor *descriptor = static_cast<BleAdapter::Descriptor *>(attr->user_data);
		return StoreWrite(conn, *descriptor, descriptor->onWrite, buffer, length, offset, flags);
	}


	// A prepared write (BT_GATT_WRITE_FLAG_PREPARE) is only checked here: the host queues it, and the execute comes as one write at offset
	// 0 with the whole value (exec_write_reassemble, att.c). A write longer than the capacity is refused, and the stored value stays as it was.
	static ssize_t StoreWrite(
		bt_conn *conn,
		BleAdapter::AttributeValue& value,
		Callback::Function<void(BleAdapter::ConnectionHandle connection)>& onWrite,
		const void *buffer,
		uint16 length,
		uint16 offset,
		uint8 flags)
	{
		if ((flags & BT_GATT_WRITE_FLAG_PREPARE) != 0) {
			if (static_cast<uint32>(offset) + length > value.GetCapacity()) {
				return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
			}

			return length;
		}

		if (offset != 0) {
			return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
		}

		if (length > value.GetCapacity()) {
			return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
		}

		if (length > 0) {
			std::memcpy(value.GetStorage(), buffer, length);
		}

		value.SetLength(length);
		if (onWrite != nullptr) {
			onWrite(ConnectionIndex(conn));
		}

		return length;
	}


	// The CCC write callback. The host calls it before it stores the new value, so bt_gatt_is_subscribed() still reports the old state here
	// (gatt.c, bt_gatt_attr_write_ccc). The sink gets a change when the notify or indicate flag changes.
	static ssize_t OnConfigurationWrite(bt_conn *conn, const bt_gatt_attr *attr, uint16 value) {
		CharacteristicRecord *record = reinterpret_cast<CharacteristicRecord *>(static_cast<uint8 *>(attr->user_data) - offsetof(CharacteristicRecord, ccc));
		BleAdapter::Characteristic *characteristic = record->owner;

		bool notify = (value & BT_GATT_CCC_NOTIFY) != 0;
		bool indicate = (value & BT_GATT_CCC_INDICATE) != 0;
		bool wasNotify = bt_gatt_is_subscribed(conn, record->valueAttribute, BT_GATT_CCC_NOTIFY);
		bool wasIndicate = bt_gatt_is_subscribed(conn, record->valueAttribute, BT_GATT_CCC_INDICATE);

		if (record->sink != nullptr && (notify != wasNotify || indicate != wasIndicate)) {
			record->sink(record->context, *characteristic, ConnectionIndex(conn), notify, indicate);
		}

		return sizeof(uint16);
	}
};
