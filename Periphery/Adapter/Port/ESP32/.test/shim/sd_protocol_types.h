#pragma once
// Desktop stand-in for ESP-IDF's components/sdmmc/include/sd_protocol_types.h (v5.5.2): the host flags, the default frequency, the
// host descriptor sdmmc_host_t and the card record sdmmc_card_t. Only the fields the SDMMC adapter reads or writes are modelled. They
// keep the relative order of the IDF structs, which SDMMC_HOST_DEFAULT() relies on for its designated initialisers.


#include <cstddef>
#include <cstdint>
#include <sd_pwr_ctrl.h>


#define SDMMC_HOST_FLAG_1BIT (1U << 0)
#define SDMMC_HOST_FLAG_4BIT (1U << 1)
#define SDMMC_HOST_FLAG_8BIT (1U << 2)
#define SDMMC_HOST_FLAG_DDR (1U << 4)
#define SDMMC_HOST_FLAG_DEINIT_ARG (1U << 5)

#define SDMMC_FREQ_DEFAULT 20000


// Decoded values of the card's CSD register that the adapter reads: the card size in sectors and the sector size in bytes.
typedef struct {
	int csd_ver;
	int capacity;
	int sector_size;
} sdmmc_csd_t;


typedef struct {
	uint32_t flags;
	int slot;
	int max_freq_khz;
	float io_voltage;
	sd_pwr_ctrl_handle_t pwr_ctrl_handle;
	bool (*check_buffer_alignment)(int slot, const void *buf, std::size_t size);
} sdmmc_host_t;


typedef struct {
	sdmmc_host_t host;
	sdmmc_csd_t csd;
} sdmmc_card_t;
