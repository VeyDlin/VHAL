#pragma once
// Desktop stand-in for the ESP-IDF panel IO operations used by DSIAdapterESP (components/esp_lcd/include/esp_lcd_panel_io.h,
// v5.5.2). esp_lcd_panel_io_del() frees the IO and drops its live count. The parameter transfers are recorded and can fail once.
#include <cstddef>

#include "esp_lcd_types.h"


struct esp_lcd_panel_io_t {
	int serial = 0;
};


inline esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io) {
	if (DsiStubRecord("esp_lcd_panel_io_del", io)) {
		return ESP_FAIL;
	}

	dsiStubRegistry.liveIos--;
	delete io;
	return ESP_OK;
}


inline esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int, const void *, size_t) {
	return DsiStubResult("esp_lcd_panel_io_tx_param", io);
}


inline esp_err_t esp_lcd_panel_io_rx_param(esp_lcd_panel_io_handle_t io, int, void *, size_t) {
	return DsiStubResult("esp_lcd_panel_io_rx_param", io);
}
