// expect: MQTT: Version5() needs a session store with AddOutboundWithProperties
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


// A store written for MQTT 3.1.1: every member of ClientSessionStore, and no AddOutboundWithProperties.
struct StoreWithoutProperties {
	static constexpr bool keepsSession = false;

	ResultStatus AddOutbound(const Mqtt::OutboundEntry&) {
		return ResultStatus::ok;
	}

	std::optional<Mqtt::OutboundState> GetOutboundState(uint16) const {
		return std::nullopt;
	}

	void SetOutboundState(uint16, Mqtt::OutboundState) {
	}

	void RemoveOutbound(uint16) {
	}

	std::size_t GetOutboundCount() const {
		return 0U;
	}

	Mqtt::OutboundEntry GetOutbound(std::size_t) const {
		return {};
	}

	ResultStatus AddInbound(uint16) {
		return ResultStatus::ok;
	}

	bool HasInbound(uint16) const {
		return false;
	}

	void RemoveInbound(uint16) {
	}

	void Clear() {
	}
};


static_assert(Mqtt::ClientSessionStore<StoreWithoutProperties>);


static uint32 Now() {
	return 0U;
}


static_assert(Mqtt::ClientBuilder()
	.Transport<Mqtt::SocketTransport<>>()
	.Clock<&Now>()
	.QualityOfService(Mqtt::QualityOfService::AtLeastOnce)
	.SessionStore<StoreWithoutProperties>()
	.Version5()
	.Check()
);
