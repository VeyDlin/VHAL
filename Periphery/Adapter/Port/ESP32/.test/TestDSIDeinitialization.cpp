#include <VHAL.h>
#include <esp_lcd_mipi_dsi.h>
#include <Adapter/Port/ESP32/Common/DSIAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 DSI adapter, against the ESP-IDF stand-ins in shim (esp_lcd_mipi_dsi.h,
// esp_lcd_panel_ops.h, esp_lcd_panel_io.h). Deinitialization() must delete the DPI panel, then the DBI IO, then the DSI bus, and
// the checked operations must return noInit until the next successful SetParameters().

namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDSIDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define DSI_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	dsiStubRegistry = {};
}


void ClearCalls() {
	dsiStubRegistry.calls.clear();
	dsiStubRegistry.callHandles.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (dsiStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != dsiStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


bool AllReleased() {
	return dsiStubRegistry.liveBuses == 0 && dsiStubRegistry.liveIos == 0 && dsiStubRegistry.livePanels == 0;
}


// Video-mode configuration with one frame buffer, so Start() builds the DPI panel.
void SetUpAdapter(DSIAdapterESP& dsi) {
	DSIAdapter::Parameters params;
	params.clockSource = DSIAdapterESP::ClockSource::Default;
	params.colorFormat = DSIAdapterESP::ColorFormat::RGB888;
	params.frameBufferCount = DSIAdapterESP::FrameBufferCount::Single;
	dsi.SetParameters(params);
}


// Stops the panel, then the DBI IO, then the bus, and each of the three handles is the one the adapter created.
void TestDeinitializationReleasesPanelIoAndBusInOrder() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();
	ClearCalls();

	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(CallsAre({ "esp_lcd_panel_del", "esp_lcd_panel_io_del", "esp_lcd_del_dsi_bus" }));
	DSI_TRUE(AllReleased());
	DSI_TRUE(dsi.GetFrameBuffer(0) == nullptr);
}


// Every status-returning public operation returns noInit once deinitialized, and none of them reaches the driver.
void TestCheckedOperationsReturnNoInitAfterDeinitialization() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();
	dsi.Deinitialization();
	ClearCalls();

	uint8 data[1] = {};
	DSI_TRUE(dsi.Start() == ResultStatus::noInit);
	DSI_TRUE(dsi.Stop() == ResultStatus::noInit);
	DSI_TRUE(dsi.DrawBitmap(0, 0, 1, 1, nullptr) == ResultStatus::noInit);
	DSI_TRUE(dsi.Mirror(true, false) == ResultStatus::noInit);
	DSI_TRUE(dsi.SwapXY(true) == ResultStatus::noInit);
	DSI_TRUE(dsi.SetGap(0, 0) == ResultStatus::noInit);
	DSI_TRUE(dsi.InvertColor(true) == ResultStatus::noInit);
	DSI_TRUE(dsi.DisplayOnOff(true) == ResultStatus::noInit);
	DSI_TRUE(dsi.DisplaySleep(false) == ResultStatus::noInit);
	DSI_TRUE(dsi.WriteCommand(0x01) == ResultStatus::noInit);
	DSI_TRUE(dsi.ReadCommandBytes(0x04, data, 1) == ResultStatus::noInit);
	DSI_TRUE(dsiStubRegistry.calls.empty());
}


// SetParameters() after Deinitialization() builds the bus and the IO again, and the panel can be started.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Deinitialization();

	SetUpAdapter(dsi);
	DSI_TRUE(dsiStubRegistry.liveBuses == 1);
	DSI_TRUE(dsiStubRegistry.liveIos == 1);
	DSI_TRUE(dsi.Start() == ResultStatus::ok);
	DSI_TRUE(dsiStubRegistry.livePanels == 1);
	DSI_TRUE(dsi.DrawBitmap(0, 0, 1, 1, nullptr) == ResultStatus::ok);
}


// A failing before-hook returns its status and nothing is changed: no driver call, and the panel still draws. Once the hook passes,
// a second call releases every handle, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();
	ClearCalls();

	dsi.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	DSI_TRUE(dsi.Deinitialization() == ResultStatus::error);
	DSI_TRUE(dsiStubRegistry.calls.empty());
	DSI_TRUE(dsi.DrawBitmap(0, 0, 1, 1, nullptr) == ResultStatus::ok);

	dsi.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::ok; };
	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(AllReleased());
}


// The hooks run in order: before, the three deletes, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();
	ClearCalls();

	dsi.beforePeripheryDeinitialization = [] () -> ResultStatus {
		dsiStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	dsi.afterPeripheryDeinitialization = [] () -> ResultStatus {
		dsiStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(CallsAre({ "before", "esp_lcd_panel_del", "esp_lcd_panel_io_del", "esp_lcd_del_dsi_bus", "after" }));
}


// A failing panel delete returns error with the panel, IO and bus kept and the after-hook not run. The panel still draws, and a
// second call releases everything.
void TestFailingPanelDeleteKeepsHandles() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();

	bool afterRan = false;
	dsi.afterPeripheryDeinitialization = [&afterRan] () -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};

	dsiStubRegistry.failCall = "esp_lcd_panel_del";
	DSI_TRUE(dsi.Deinitialization() == ResultStatus::error);
	DSI_TRUE(!afterRan);
	DSI_TRUE(dsiStubRegistry.livePanels == 1);
	DSI_TRUE(dsiStubRegistry.liveIos == 1);
	DSI_TRUE(dsiStubRegistry.liveBuses == 1);
	DSI_TRUE(dsi.DrawBitmap(0, 0, 1, 1, nullptr) == ResultStatus::ok);

	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(afterRan);
	DSI_TRUE(AllReleased());
}


// A failing IO delete keeps the IO and the bus. The panel is already gone, and the retry deletes only the IO and the bus.
void TestFailingIoDeleteRetriesWithRemainingHandles() {
	ResetDriver();
	DSIAdapterESP dsi;
	SetUpAdapter(dsi);
	dsi.Start();

	dsiStubRegistry.failCall = "esp_lcd_panel_io_del";
	DSI_TRUE(dsi.Deinitialization() == ResultStatus::error);
	DSI_TRUE(dsiStubRegistry.livePanels == 0);
	DSI_TRUE(dsiStubRegistry.liveIos == 1);
	DSI_TRUE(dsiStubRegistry.liveBuses == 1);
	ClearCalls();

	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(CallsAre({ "esp_lcd_panel_io_del", "esp_lcd_del_dsi_bus" }));
	DSI_TRUE(AllReleased());
}


// A SetParameters() whose IO step fails deletes the bus it created in the same call, so the adapter holds nothing and a later
// Deinitialization() makes no driver call.
void TestFailedSetParametersReleasesBus() {
	ResetDriver();
	DSIAdapterESP dsi;

	DSIAdapter::Parameters params;
	params.clockSource = DSIAdapterESP::ClockSource::Default;
	params.colorFormat = DSIAdapterESP::ColorFormat::RGB888;
	dsiStubRegistry.failCall = "esp_lcd_new_panel_io_dbi";
	DSI_TRUE(dsi.SetParameters(params) == ResultStatus::error);
	DSI_TRUE(CallsAre({ "esp_lcd_new_dsi_bus", "esp_lcd_new_panel_io_dbi", "esp_lcd_del_dsi_bus" }));
	DSI_TRUE(AllReleased());

	ClearCalls();
	DSI_TRUE(dsi.Deinitialization() == ResultStatus::ok);
	DSI_TRUE(dsiStubRegistry.calls.empty());
}


// A never-initialized adapter's destructor makes no driver call. An initialized one releases everything. A deinitialized one
// makes no call on destruction.
void TestDestructorFollowsState() {
	ResetDriver();
	{
		DSIAdapterESP never;
	}
	DSI_TRUE(dsiStubRegistry.calls.empty());

	ResetDriver();
	{
		DSIAdapterESP dsi;
		SetUpAdapter(dsi);
		dsi.Start();
		ClearCalls();
	}
	DSI_TRUE(AllReleased());
	DSI_TRUE(CallsAre({ "esp_lcd_panel_del", "esp_lcd_panel_io_del", "esp_lcd_del_dsi_bus" }));

	ResetDriver();
	{
		DSIAdapterESP dsi;
		SetUpAdapter(dsi);
		dsi.Deinitialization();
		ClearCalls();
	}
	DSI_TRUE(dsiStubRegistry.calls.empty());
}


// Deinitializing one adapter never touches the bus of a second adapter.
void TestNeighbourBusIsUntouched() {
	ResetDriver();
	DSIAdapterESP first(0);
	DSIAdapterESP second(1);
	SetUpAdapter(first);
	SetUpAdapter(second);
	const void *secondBus = dsiStubRegistry.lastBus;
	ClearCalls();

	DSI_TRUE(first.Deinitialization() == ResultStatus::ok);
	for (const void *used : dsiStubRegistry.callHandles) {
		DSI_TRUE(used != secondBus);
	}
	DSI_TRUE(dsiStubRegistry.liveBuses == 1);
}


}


int main() {
	TestDeinitializationReleasesPanelIoAndBusInOrder();
	TestCheckedOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestFailingPanelDeleteKeepsHandles();
	TestFailingIoDeleteRetriesWithRemainingHandles();
	TestFailedSetParametersReleasesBus();
	TestDestructorFollowsState();
	TestNeighbourBusIsUntouched();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDSIDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDSIDeinitialization: all checks passed\n");
	return 0;
}
