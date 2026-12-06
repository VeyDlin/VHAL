#pragma once
// Desktop stand-in for ESP-IDF's components/esp_lcd/dsi/include/esp_lcd_mipi_dsi.h (v5.5.2) and the DSI PHY and DPI clock enums of
// soc/esp32p4/include/soc/clk_tree_defs.h. Only the members and enumerators that DSIAdapterESP uses are kept. Each bus, DBI IO and
// DPI panel is a heap object, so a test can check the handle each call used and the live counts in dsiStubRegistry.
#include <cstdarg>
#include <cstdint>

#include "esp_attr.h"
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"


enum mipi_dsi_phy_pllref_clock_source_t {
	MIPI_DSI_PHY_CLK_SRC_DEFAULT,
	MIPI_DSI_PHY_CLK_SRC_RC_FAST,
	MIPI_DSI_PHY_CLK_SRC_PLL_F25M,
	MIPI_DSI_PHY_CLK_SRC_PLL_F20M,
};


enum mipi_dsi_dpi_clock_source_t {
	MIPI_DSI_DPI_CLK_SRC_DEFAULT,
};


struct esp_lcd_dsi_bus_t {
	int busId = 0;
};


typedef struct esp_lcd_dsi_bus_t *esp_lcd_dsi_bus_handle_t;


typedef struct {
	int bus_id;
	uint8_t num_data_lanes;
	mipi_dsi_phy_pllref_clock_source_t phy_clk_src;
	uint32_t lane_bit_rate_mbps;
} esp_lcd_dsi_bus_config_t;


typedef struct {
	uint8_t virtual_channel;
	int lcd_cmd_bits;
	int lcd_param_bits;
} esp_lcd_dbi_io_config_t;


typedef struct {
	uint8_t virtual_channel;
	mipi_dsi_dpi_clock_source_t dpi_clk_src;
	uint32_t dpi_clock_freq_mhz;
	lcd_color_rgb_pixel_format_t pixel_format;
	uint8_t num_fbs;
	esp_lcd_video_timing_t video_timing;
	struct {
		uint32_t use_dma2d : 1;
		uint32_t disable_lp : 1;
	} flags;
} esp_lcd_dpi_panel_config_t;


typedef struct {
	int reserved = 0;
} esp_lcd_dpi_panel_event_data_t;


typedef bool (*esp_lcd_dpi_panel_general_cb_t)(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *edata, void *user_ctx);
typedef esp_lcd_dpi_panel_general_cb_t esp_lcd_dpi_panel_color_trans_done_cb_t;
typedef esp_lcd_dpi_panel_general_cb_t esp_lcd_dpi_panel_refresh_done_cb_t;


typedef struct {
	esp_lcd_dpi_panel_color_trans_done_cb_t on_color_trans_done;
	esp_lcd_dpi_panel_refresh_done_cb_t on_refresh_done;
} esp_lcd_dpi_panel_event_callbacks_t;


inline esp_err_t esp_lcd_new_dsi_bus(const esp_lcd_dsi_bus_config_t *bus_config, esp_lcd_dsi_bus_handle_t *ret_bus) {
	if (DsiStubRecord("esp_lcd_new_dsi_bus", nullptr)) {
		return ESP_FAIL;
	}

	auto *bus = new esp_lcd_dsi_bus_t();
	bus->busId = bus_config->bus_id;
	dsiStubRegistry.liveBuses++;
	dsiStubRegistry.lastBus = bus;
	*ret_bus = bus;
	return ESP_OK;
}


inline esp_err_t esp_lcd_del_dsi_bus(esp_lcd_dsi_bus_handle_t bus) {
	if (DsiStubRecord("esp_lcd_del_dsi_bus", bus)) {
		return ESP_FAIL;
	}

	dsiStubRegistry.liveBuses--;
	delete bus;
	return ESP_OK;
}


inline esp_err_t esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t bus, const esp_lcd_dbi_io_config_t *, esp_lcd_panel_io_handle_t *ret_io) {
	if (DsiStubRecord("esp_lcd_new_panel_io_dbi", bus)) {
		return ESP_FAIL;
	}

	*ret_io = new esp_lcd_panel_io_t();
	dsiStubRegistry.liveIos++;
	return ESP_OK;
}


inline esp_err_t esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t bus, const esp_lcd_dpi_panel_config_t *, esp_lcd_panel_handle_t *ret_panel) {
	if (DsiStubRecord("esp_lcd_new_panel_dpi", bus)) {
		return ESP_FAIL;
	}

	*ret_panel = new esp_lcd_panel_t();
	dsiStubRegistry.livePanels++;
	return ESP_OK;
}


// Hands out one fake frame buffer per requested slot. The first slot is fb0 and the others come from the variable arguments.
inline esp_err_t esp_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t dpi_panel, uint32_t fb_num, void **fb0, ...) {
	if (DsiStubRecord("esp_lcd_dpi_panel_get_frame_buffer", dpi_panel)) {
		return ESP_FAIL;
	}

	va_list args;
	va_start(args, fb0);
	for (uint32_t i = 0; i < fb_num; i++) {
		void **slot = (i == 0) ? fb0 : va_arg(args, void**);
		*slot = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1000u * (i + 1u)));
	}
	va_end(args);
	return ESP_OK;
}


inline esp_err_t esp_lcd_dpi_panel_register_event_callbacks(esp_lcd_panel_handle_t dpi_panel, const esp_lcd_dpi_panel_event_callbacks_t *, void *) {
	return DsiStubResult("esp_lcd_dpi_panel_register_event_callbacks", dpi_panel);
}
