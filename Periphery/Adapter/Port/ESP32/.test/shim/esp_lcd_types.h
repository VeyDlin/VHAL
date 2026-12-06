#pragma once
// Desktop stand-in for the ESP-IDF LCD types that the DSI adapter uses (components/esp_lcd/include/esp_lcd_types.h and
// hal/include/hal/lcd_types.h of ESP-IDF v5.5.2). The names and enumerators match those headers; only the members the adapter
// reads or writes are kept. The shared registry records each DSI, panel and panel IO call with the handle it used, and lets a
// test make one named call fail once. Live counts show which objects the adapter still holds.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"


typedef struct esp_lcd_panel_io_t *esp_lcd_panel_io_handle_t;
typedef struct esp_lcd_panel_t *esp_lcd_panel_handle_t;


typedef struct {
	uint32_t h_size;
	uint32_t v_size;
	uint32_t hsync_pulse_width;
	uint32_t hsync_back_porch;
	uint32_t hsync_front_porch;
	uint32_t vsync_pulse_width;
	uint32_t vsync_back_porch;
	uint32_t vsync_front_porch;
} esp_lcd_video_timing_t;


enum lcd_color_rgb_pixel_format_t {
	LCD_COLOR_PIXEL_FORMAT_RGB565,
	LCD_COLOR_PIXEL_FORMAT_RGB666,
	LCD_COLOR_PIXEL_FORMAT_RGB888,
};


enum lcd_rgb_data_endian_t {
	LCD_RGB_DATA_ENDIAN_BIG,
	LCD_RGB_DATA_ENDIAN_LITTLE,
};


enum lcd_color_space_t {
	LCD_COLOR_SPACE_RGB,
	LCD_COLOR_SPACE_YUV,
};


enum lcd_color_range_t {
	LCD_COLOR_RANGE_LIMIT,
	LCD_COLOR_RANGE_FULL,
};


enum lcd_yuv_sample_t {
	LCD_YUV_SAMPLE_422,
	LCD_YUV_SAMPLE_420,
	LCD_YUV_SAMPLE_411,
};


enum lcd_yuv_conv_std_t {
	LCD_YUV_CONV_STD_BT601,
	LCD_YUV_CONV_STD_BT709,
};


enum lcd_yuv422_pack_order_t {
	LCD_YUV422_PACK_ORDER_YUYV,
	LCD_YUV422_PACK_ORDER_YVYU,
	LCD_YUV422_PACK_ORDER_UYVY,
	LCD_YUV422_PACK_ORDER_VYUY,
};


// Every DSI, panel and panel IO call, in order, with the handle it used (nullptr for a call without one).
struct DsiStubRegistry {
	std::vector<std::string> calls;
	std::vector<const void*> callHandles;
	const char *failCall = "";
	int liveBuses = 0;
	int livePanels = 0;
	int liveIos = 0;
	const void *lastBus = nullptr;
};

inline DsiStubRegistry dsiStubRegistry;


// Records one call and the handle it used, and reports whether the test asked this call to fail once.
inline bool DsiStubRecord(const char *name, const void *handle) {
	dsiStubRegistry.calls.push_back(name);
	dsiStubRegistry.callHandles.push_back(handle);
	if (dsiStubRegistry.failCall[0] != '\0' && std::string(dsiStubRegistry.failCall) == name) {
		dsiStubRegistry.failCall = "";
		return true;
	}

	return false;
}


// The ESP-IDF return value of a modelled call: ESP_FAIL when the test made this call fail, ESP_OK otherwise.
inline esp_err_t DsiStubResult(const char *name, const void *handle) {
	if (DsiStubRecord(name, handle)) {
		return ESP_FAIL;
	}

	return ESP_OK;
}
