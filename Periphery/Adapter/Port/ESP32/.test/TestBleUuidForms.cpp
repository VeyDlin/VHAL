#include <VHAL.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <nvs_flash.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_att.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_hs.h>
#include <host/ble_hs_adv.h>
#include <host/ble_hs_id.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <os/os_mbuf.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>
#include <cstdio>


// Host tests of the short forms of the ESP32 adapter's UUIDs: a text literal or a 16-bit number takes the place of the long form,
// as a class member, a static, a local and a static constexpr. Each form must give the UUID of the long form.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBleUuidForms.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define FORM_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


constexpr const char* timerText = "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E";


// The sample of the owner: a characteristic as a class member, with a text literal and with a 16-bit number.
class Profile {
public:
	ABle::CharacteristicStatic<2> timer { "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E", { .read = true, .notify = true } };
	ABle::CharacteristicStatic<2> level { 0x2A19, { .read = true } };
};


static ABle::CharacteristicStatic<2> staticTimer { "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E", { .read = true, .notify = true } };
static constexpr ABle::Uuid staticConstexprUuid = "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E";
static constexpr ABle::Uuid staticConstexprShort = "2A6E";


void TestClassMemberCarriesTheLongFormUuid() {
	Profile profile;
	FORM_TRUE(profile.timer.uuid == BleAdapter::Uuid::FromString(timerText));
	FORM_TRUE(profile.timer.properties.read);
	FORM_TRUE(profile.timer.properties.notify);
	FORM_TRUE(profile.level.uuid == BleAdapter::Uuid(0x2A19));
	FORM_TRUE(profile.level.properties.read);
}


void TestStaticCarriesTheLongFormUuid() {
	FORM_TRUE(staticTimer.uuid == BleAdapter::Uuid::FromString(timerText));
}


void TestLocalCarriesTheLongFormUuid() {
	ABle::CharacteristicStatic<2> local { "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E", { .read = true } };
	ABle::CharacteristicStatic<2> localShort { 0x2A6E, { .read = true } };
	FORM_TRUE(local.uuid == BleAdapter::Uuid::FromString(timerText));
	FORM_TRUE(localShort.uuid == BleAdapter::Uuid(0x2A6E));
}


void TestStaticConstexprIsTheLongFormUuid() {
	static_assert(staticConstexprUuid == BleAdapter::Uuid::FromString(timerText));
	static_assert(staticConstexprShort == BleAdapter::Uuid(0x2A6E));
	FORM_TRUE(staticConstexprUuid == BleAdapter::Uuid::FromString(timerText));
	FORM_TRUE(staticConstexprShort.size == 2);
}


}


int main() {
	TestClassMemberCarriesTheLongFormUuid();
	TestStaticCarriesTheLongFormUuid();
	TestLocalCarriesTheLongFormUuid();
	TestStaticConstexprIsTheLongFormUuid();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBleUuidForms: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBleUuidForms: all checks passed\n");
	return 0;
}
