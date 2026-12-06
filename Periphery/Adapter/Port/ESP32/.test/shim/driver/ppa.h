#pragma once
// Desktop stand-in for ESP-IDF's components/esp_driver_ppa/include/driver/ppa.h (v5.5.2): the client API, the operation configs
// with the field names and types the PPA adapter writes, and the color, alpha, rotation and transfer-mode enumerators. The
// registry keeps the clients that are registered. A do-operation fails unless its client is registered for that operation, the
// way the driver would reject it, so a test can see whether an operation registered a client again.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"


typedef enum {
	PPA_OPERATION_SRM,
	PPA_OPERATION_BLEND,
	PPA_OPERATION_FILL,
	PPA_OPERATION_INVALID,
} ppa_operation_t;


struct ppa_client_t {
	int serial = 0;
};


typedef struct ppa_client_t *ppa_client_handle_t;


typedef struct {
	ppa_operation_t oper_type;
	uint32_t max_pending_trans_num;
} ppa_client_config_t;


enum ppa_fill_color_mode_t {
	PPA_FILL_COLOR_MODE_ARGB8888,
	PPA_FILL_COLOR_MODE_RGB888,
	PPA_FILL_COLOR_MODE_RGB565,
	PPA_FILL_COLOR_MODE_YUV422_UYVY,
	PPA_FILL_COLOR_MODE_GRAY8,
};


enum ppa_blend_color_mode_t {
	PPA_BLEND_COLOR_MODE_ARGB8888,
	PPA_BLEND_COLOR_MODE_RGB888,
	PPA_BLEND_COLOR_MODE_RGB565,
	PPA_BLEND_COLOR_MODE_A8,
	PPA_BLEND_COLOR_MODE_A4,
	PPA_BLEND_COLOR_MODE_YUV420,
	PPA_BLEND_COLOR_MODE_YUV422_UYVY,
	PPA_BLEND_COLOR_MODE_GRAY8,
};


enum ppa_srm_color_mode_t {
	PPA_SRM_COLOR_MODE_ARGB8888,
	PPA_SRM_COLOR_MODE_RGB888,
	PPA_SRM_COLOR_MODE_RGB565,
	PPA_SRM_COLOR_MODE_YUV420,
	PPA_SRM_COLOR_MODE_YUV444,
	PPA_SRM_COLOR_MODE_YUV422_UYVY,
	PPA_SRM_COLOR_MODE_GRAY8,
};


enum ppa_data_burst_length_t {
	PPA_DATA_BURST_LENGTH_8,
	PPA_DATA_BURST_LENGTH_16,
	PPA_DATA_BURST_LENGTH_32,
	PPA_DATA_BURST_LENGTH_64,
	PPA_DATA_BURST_LENGTH_128,
};


enum ppa_alpha_update_mode_t {
	PPA_ALPHA_NO_CHANGE,
	PPA_ALPHA_FIX_VALUE,
	PPA_ALPHA_SCALE,
	PPA_ALPHA_INVERT,
};


enum ppa_srm_rotation_angle_t {
	PPA_SRM_ROTATION_ANGLE_0,
	PPA_SRM_ROTATION_ANGLE_90,
	PPA_SRM_ROTATION_ANGLE_180,
	PPA_SRM_ROTATION_ANGLE_270,
};


typedef enum {
	PPA_TRANS_MODE_BLOCKING,
	PPA_TRANS_MODE_NON_BLOCKING,
} ppa_trans_mode_t;


typedef union {
	uint32_t val;
} color_pixel_argb8888_data_t;


typedef union {
	uint32_t val;
} color_pixel_rgb888_data_t;


typedef struct {
	void *buffer;
	uint32_t pic_w;
	uint32_t pic_h;
	uint32_t block_w;
	uint32_t block_h;
	uint32_t block_offset_x;
	uint32_t block_offset_y;
	union {
		ppa_srm_color_mode_t srm_cm;
		ppa_blend_color_mode_t blend_cm;
		ppa_fill_color_mode_t fill_cm;
	};
} ppa_in_pic_blk_config_t;


typedef struct {
	void *buffer;
	uint32_t buffer_size;
	uint32_t pic_w;
	uint32_t pic_h;
	uint32_t block_offset_x;
	uint32_t block_offset_y;
	union {
		ppa_srm_color_mode_t srm_cm;
		ppa_blend_color_mode_t blend_cm;
		ppa_fill_color_mode_t fill_cm;
	};
} ppa_out_pic_blk_config_t;


typedef struct {
	ppa_out_pic_blk_config_t out;
	uint32_t fill_block_w;
	uint32_t fill_block_h;
	union {
		color_pixel_argb8888_data_t fill_argb_color;
		uint32_t fill_color_val;
	};
	ppa_trans_mode_t mode;
	void *user_data;
} ppa_fill_oper_config_t;


typedef struct {
	ppa_in_pic_blk_config_t in_bg;
	ppa_in_pic_blk_config_t in_fg;
	ppa_out_pic_blk_config_t out;
	ppa_alpha_update_mode_t bg_alpha_update_mode;
	union {
		uint32_t bg_alpha_fix_val;
		float bg_alpha_scale_ratio;
	};
	ppa_alpha_update_mode_t fg_alpha_update_mode;
	union {
		uint32_t fg_alpha_fix_val;
		float fg_alpha_scale_ratio;
	};
	color_pixel_rgb888_data_t fg_fix_rgb_val;
	ppa_trans_mode_t mode;
	void *user_data;
} ppa_blend_oper_config_t;


typedef struct {
	ppa_in_pic_blk_config_t in;
	ppa_out_pic_blk_config_t out;
	ppa_srm_rotation_angle_t rotation_angle;
	float scale_x;
	float scale_y;
	bool mirror_x;
	bool mirror_y;
	ppa_alpha_update_mode_t alpha_update_mode;
	union {
		uint32_t alpha_fix_val;
		float alpha_scale_ratio;
	};
	bool rgb_swap;
	bool byte_swap;
	ppa_trans_mode_t mode;
	void *user_data;
} ppa_srm_oper_config_t;


// One registered client: the handle and the operation it was registered for.
struct PpaClientRecord {
	const void *handle;
	ppa_operation_t operation;
};


struct PpaStubRegistry {
	std::vector<std::string> calls;
	std::vector<const void*> callHandles;
	const char *failCall = "";
	std::vector<PpaClientRecord> liveClients;
	const void *lastClient = nullptr;
};

inline PpaStubRegistry ppaStubRegistry;


// Records one call and the handle it used, and reports whether the test asked this call to fail once.
inline bool PpaStubRecord(const char *name, const void *handle) {
	ppaStubRegistry.calls.push_back(name);
	ppaStubRegistry.callHandles.push_back(handle);
	if (ppaStubRegistry.failCall[0] != '\0' && std::string(ppaStubRegistry.failCall) == name) {
		ppaStubRegistry.failCall = "";
		return true;
	}

	return false;
}


// True when the handle is a registered client for the given operation.
inline bool PpaClientIs(const void *client, ppa_operation_t operation) {
	for (const PpaClientRecord &record : ppaStubRegistry.liveClients) {
		if (record.handle == client && record.operation == operation) {
			return true;
		}
	}

	return false;
}


inline esp_err_t ppa_register_client(const ppa_client_config_t *config, ppa_client_handle_t *ret_client) {
	if (PpaStubRecord("ppa_register_client", nullptr)) {
		return ESP_FAIL;
	}

	auto *client = new ppa_client_t();
	ppaStubRegistry.liveClients.push_back({ client, config->oper_type });
	ppaStubRegistry.lastClient = client;
	*ret_client = client;
	return ESP_OK;
}


inline esp_err_t ppa_unregister_client(ppa_client_handle_t client) {
	if (PpaStubRecord("ppa_unregister_client", client)) {
		return ESP_FAIL;
	}

	for (auto it = ppaStubRegistry.liveClients.begin(); it != ppaStubRegistry.liveClients.end(); ++it) {
		if (it->handle == client) {
			ppaStubRegistry.liveClients.erase(it);
			delete client;
			return ESP_OK;
		}
	}

	return ESP_ERR_INVALID_ARG;
}


inline esp_err_t ppa_do_fill(ppa_client_handle_t client, const ppa_fill_oper_config_t *) {
	if (PpaStubRecord("ppa_do_fill", client)) {
		return ESP_FAIL;
	}

	return PpaClientIs(client, PPA_OPERATION_FILL) ? ESP_OK : ESP_ERR_INVALID_ARG;
}


inline esp_err_t ppa_do_blend(ppa_client_handle_t client, const ppa_blend_oper_config_t *) {
	if (PpaStubRecord("ppa_do_blend", client)) {
		return ESP_FAIL;
	}

	return PpaClientIs(client, PPA_OPERATION_BLEND) ? ESP_OK : ESP_ERR_INVALID_ARG;
}


inline esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t client, const ppa_srm_oper_config_t *) {
	if (PpaStubRecord("ppa_do_scale_rotate_mirror", client)) {
		return ESP_FAIL;
	}

	return PpaClientIs(client, PPA_OPERATION_SRM) ? ESP_OK : ESP_ERR_INVALID_ARG;
}
