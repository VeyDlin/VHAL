#pragma once
// The Reason Codes of MQTT 5.0 (section 2.4, Table 2-6), and the packet types that each code may be sent in. A Reason Code is one byte:
// a value below 0x80 reports a successful completion, and 0x80 and above reports a failure (MQTT 5.0 section 2.4). Some names share a
// value, because the table gives one value to more than one meaning: 0x00 is Success in CONNACK, PUBACK, PUBREC, PUBREL, PUBCOMP, UNSUBACK
// and AUTH, Normal disconnection in DISCONNECT, and Granted QoS 0 in SUBACK. A received value is checked against the table by its value,
// so the packet decides the meaning. The packet tables of this folder are sets of packet types, one bit per PacketType (PacketSet).
// Each packet's own section gives the codes that packet may carry (MQTT 5.0 section 3.2.2.2 for CONNACK, 3.14.2.1 for DISCONNECT and
// 3.15.2.1 for AUTH); the rows below are section 2.4 with the Packet column of each row.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


namespace Mqtt::Version5 {


// A set of packet types, one bit per PacketType value. The bit of WillPropertiesSet is above them, and it stands for the Will Properties of
// CONNECT, which are not a packet (MQTT 5.0 section 3.1.3.2).
using PacketSet = uint32;

inline constexpr PacketSet WillPropertiesSet = 1U << 16U;

// Every packet type and the Will Properties. Used where a field is allowed in any packet (MQTT 5.0 section 2.2.2.2, User Property).
inline constexpr PacketSet AnyPacketSet = 0xFFFFFFFFU;


// The bit of one packet type in a PacketSet.
constexpr PacketSet PacketBit(PacketType type) {
	return 1U << static_cast<uint32>(type);
}


// The set of the packet types given. Each argument is a PacketType, and PacketBit refuses anything else at compile time.
template<typename... Types>
constexpr PacketSet PacketSetOf(Types... types) {
	return (PacketBit(types) | ... | 0U);
}


// The Reason Codes of MQTT 5.0 (section 2.4, Table 2-6). Names that share a value are listed one after the other with the same value.
enum class ReasonCode : uint8 {
	Success = 0x00,
	NormalDisconnection = 0x00,
	GrantedQualityOfService0 = 0x00,
	GrantedQualityOfService1 = 0x01,
	GrantedQualityOfService2 = 0x02,
	DisconnectWithWillMessage = 0x04,
	NoMatchingSubscribers = 0x10,
	NoSubscriptionExisted = 0x11,
	ContinueAuthentication = 0x18,
	ReAuthenticate = 0x19,
	UnspecifiedError = 0x80,
	MalformedPacket = 0x81,
	ProtocolError = 0x82,
	ImplementationSpecificError = 0x83,
	UnsupportedProtocolVersion = 0x84,
	ClientIdentifierNotValid = 0x85,
	BadUserNameOrPassword = 0x86,
	NotAuthorized = 0x87,
	ServerUnavailable = 0x88,
	ServerBusy = 0x89,
	Banned = 0x8A,
	ServerShuttingDown = 0x8B,
	BadAuthenticationMethod = 0x8C,
	KeepAliveTimeout = 0x8D,
	SessionTakenOver = 0x8E,
	TopicFilterInvalid = 0x8F,
	TopicNameInvalid = 0x90,
	PacketIdentifierInUse = 0x91,
	PacketIdentifierNotFound = 0x92,
	ReceiveMaximumExceeded = 0x93,
	TopicAliasInvalid = 0x94,
	PacketTooLarge = 0x95,
	MessageRateTooHigh = 0x96,
	QuotaExceeded = 0x97,
	AdministrativeAction = 0x98,
	PayloadFormatInvalid = 0x99,
	RetainNotSupported = 0x9A,
	QualityOfServiceNotSupported = 0x9B,
	UseAnotherServer = 0x9C,
	ServerMoved = 0x9D,
	SharedSubscriptionsNotSupported = 0x9E,
	ConnectionRateExceeded = 0x9F,
	MaximumConnectTime = 0xA0,
	SubscriptionIdentifiersNotSupported = 0xA1,
	WildcardSubscriptionsNotSupported = 0xA2
};


// One row of the table: a Reason Code and the packet types that may carry it.
struct ReasonCodeRow {
	ReasonCode code;
	PacketSet packets;
};


// The rows of section 2.4, Table 2-6, with the Packet column. A value can have more than one row (0x00), and a packet may carry a value when
// one of its rows has that value and that packet.
inline constexpr std::array ReasonCodeTable = {
	ReasonCodeRow{ ReasonCode::Success, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::PublishRelease, PacketType::PublishComplete, PacketType::UnsubscribeAcknowledge, PacketType::Authenticate) },
	ReasonCodeRow{ ReasonCode::NormalDisconnection, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::GrantedQualityOfService0, PacketSetOf(PacketType::SubscribeAcknowledge) },
	ReasonCodeRow{ ReasonCode::GrantedQualityOfService1, PacketSetOf(PacketType::SubscribeAcknowledge) },
	ReasonCodeRow{ ReasonCode::GrantedQualityOfService2, PacketSetOf(PacketType::SubscribeAcknowledge) },
	ReasonCodeRow{ ReasonCode::DisconnectWithWillMessage, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::NoMatchingSubscribers, PacketSetOf(PacketType::PublishAcknowledge, PacketType::PublishReceived) },
	ReasonCodeRow{ ReasonCode::NoSubscriptionExisted, PacketSetOf(PacketType::UnsubscribeAcknowledge) },
	ReasonCodeRow{ ReasonCode::ContinueAuthentication, PacketSetOf(PacketType::Authenticate) },
	ReasonCodeRow{ ReasonCode::ReAuthenticate, PacketSetOf(PacketType::Authenticate) },
	ReasonCodeRow{
		ReasonCode::UnspecifiedError,
		PacketSetOf(
			PacketType::ConnectAcknowledge,
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::SubscribeAcknowledge,
			PacketType::UnsubscribeAcknowledge,
			PacketType::Disconnect)
	},
	ReasonCodeRow{ ReasonCode::MalformedPacket, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::ProtocolError, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{
		ReasonCode::ImplementationSpecificError,
		PacketSetOf(
			PacketType::ConnectAcknowledge,
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::SubscribeAcknowledge,
			PacketType::UnsubscribeAcknowledge,
			PacketType::Disconnect)
	},
	ReasonCodeRow{ ReasonCode::UnsupportedProtocolVersion, PacketSetOf(PacketType::ConnectAcknowledge) },
	ReasonCodeRow{ ReasonCode::ClientIdentifierNotValid, PacketSetOf(PacketType::ConnectAcknowledge) },
	ReasonCodeRow{ ReasonCode::BadUserNameOrPassword, PacketSetOf(PacketType::ConnectAcknowledge) },
	ReasonCodeRow{
		ReasonCode::NotAuthorized,
		PacketSetOf(
			PacketType::ConnectAcknowledge,
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::SubscribeAcknowledge,
			PacketType::UnsubscribeAcknowledge,
			PacketType::Disconnect)
	},
	ReasonCodeRow{ ReasonCode::ServerUnavailable, PacketSetOf(PacketType::ConnectAcknowledge) },
	ReasonCodeRow{ ReasonCode::ServerBusy, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::Banned, PacketSetOf(PacketType::ConnectAcknowledge) },
	ReasonCodeRow{ ReasonCode::ServerShuttingDown, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::BadAuthenticationMethod, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::KeepAliveTimeout, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::SessionTakenOver, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{
		ReasonCode::TopicFilterInvalid,
		PacketSetOf(PacketType::SubscribeAcknowledge, PacketType::UnsubscribeAcknowledge, PacketType::Disconnect)
	},
	ReasonCodeRow{
		ReasonCode::TopicNameInvalid,
		PacketSetOf(PacketType::ConnectAcknowledge, PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::Disconnect)
	},
	ReasonCodeRow{
		ReasonCode::PacketIdentifierInUse,
		PacketSetOf(
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::SubscribeAcknowledge,
			PacketType::UnsubscribeAcknowledge)
	},
	ReasonCodeRow{ ReasonCode::PacketIdentifierNotFound, PacketSetOf(PacketType::PublishRelease, PacketType::PublishComplete) },
	ReasonCodeRow{ ReasonCode::ReceiveMaximumExceeded, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::TopicAliasInvalid, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::PacketTooLarge, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::MessageRateTooHigh, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{
		ReasonCode::QuotaExceeded,
		PacketSetOf(
			PacketType::ConnectAcknowledge,
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::SubscribeAcknowledge,
			PacketType::Disconnect)
	},
	ReasonCodeRow{ ReasonCode::AdministrativeAction, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{
		ReasonCode::PayloadFormatInvalid,
		PacketSetOf(PacketType::ConnectAcknowledge, PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::Disconnect)
	},
	ReasonCodeRow{ ReasonCode::RetainNotSupported, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::QualityOfServiceNotSupported, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::UseAnotherServer, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::ServerMoved, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::SharedSubscriptionsNotSupported, PacketSetOf(PacketType::SubscribeAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::ConnectionRateExceeded, PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::MaximumConnectTime, PacketSetOf(PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::SubscriptionIdentifiersNotSupported, PacketSetOf(PacketType::SubscribeAcknowledge, PacketType::Disconnect) },
	ReasonCodeRow{ ReasonCode::WildcardSubscriptionsNotSupported, PacketSetOf(PacketType::SubscribeAcknowledge, PacketType::Disconnect) }
};


// True when the packet type may carry the Reason Code with this value. The value is compared, not the name, so 0x00 is allowed in
// CONNACK (Success) and in DISCONNECT (Normal disconnection) alike.
constexpr bool IsReasonCodeAllowed(uint8 value, PacketType packet) {
	for (const ReasonCodeRow& row : ReasonCodeTable) {
		if (static_cast<uint8>(row.code) == value && (row.packets & PacketBit(packet)) != 0U) {
			return true;
		}
	}

	return false;
}


// The same check for a Reason Code value.
constexpr bool IsReasonCodeAllowed(ReasonCode code, PacketType packet) {
	return IsReasonCodeAllowed(static_cast<uint8>(code), packet);
}


// True when a client may send this Reason Code in its DISCONNECT: the rows of MQTT 5.0 Table 3-10 (section 3.14.2.1) whose sender is Client, or
// Client or Server. These are 0x00, 0x04, 0x80 to 0x83, 0x90, 0x93 to 0x99. A row that is Server only, such as 0x87, is refused.
constexpr bool IsClientDisconnectReasonCode(ReasonCode code) {
	uint8 value = static_cast<uint8>(code);
	if (value == 0x00U || value == 0x04U) {
		return true;
	}

	if (value >= 0x80U && value <= 0x83U) {
		return true;
	}

	if (value == 0x90U) {
		return true;
	}

	return value >= 0x93U && value <= 0x99U;
}


}
