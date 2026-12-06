#pragma once
// Desktop stand-in for the ESP-IDF panel operations used by DSIAdapterESP (components/esp_lcd/include/esp_lcd_panel_ops.h,
// v5.5.2). Each call is recorded and can be made to fail once. esp_lcd_panel_del() also frees the panel and drops its live count.
#include "esp_lcd_types.h"


struct esp_lcd_panel_t {
	int serial = 0;
};


inline esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel) {
	if (DsiStubRecord("esp_lcd_panel_del", panel)) {
		return ESP_FAIL;
	}

	dsiStubRegistry.livePanels--;
	delete panel;
	return ESP_OK;
}


inline esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel) {
	return DsiStubResult("esp_lcd_panel_init", panel);
}


inline esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t panel, int, int, int, int, const void *) {
	return DsiStubResult("esp_lcd_panel_draw_bitmap", panel);
}


inline esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t panel, bool, bool) {
	return DsiStubResult("esp_lcd_panel_mirror", panel);
}


inline esp_err_t esp_lcd_panel_swap_xy(esp_lcd_panel_handle_t panel, bool) {
	return DsiStubResult("esp_lcd_panel_swap_xy", panel);
}


inline esp_err_t esp_lcd_panel_set_gap(esp_lcd_panel_handle_t panel, int, int) {
	return DsiStubResult("esp_lcd_panel_set_gap", panel);
}


inline esp_err_t esp_lcd_panel_invert_color(esp_lcd_panel_handle_t panel, bool) {
	return DsiStubResult("esp_lcd_panel_invert_color", panel);
}


inline esp_err_t esp_lcd_panel_disp_on_off(esp_lcd_panel_handle_t panel, bool) {
	return DsiStubResult("esp_lcd_panel_disp_on_off", panel);
}


inline esp_err_t esp_lcd_panel_disp_sleep(esp_lcd_panel_handle_t panel, bool) {
	return DsiStubResult("esp_lcd_panel_disp_sleep", panel);
}
