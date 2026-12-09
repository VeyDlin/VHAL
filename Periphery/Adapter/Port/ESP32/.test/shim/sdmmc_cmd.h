#pragma once
// Desktop stand-in for ESP-IDF's components/sdmmc/include/sdmmc_cmd.h (v5.5.2): the card probe and the sector transfers the SDMMC
// adapter calls. The card lives in the SdmmcModel of driver/sdmmc_host.h. A card that is absent times out at the probe, as a
// card that does not answer its first command does (sdmmc_cmd.c:170 returns ESP_ERR_TIMEOUT for a command with no response).


#include <driver/sdmmc_host.h>
#include <sd_protocol_types.h>
#include <cstring>


// Probes the card through the host. The host must hold the slot the descriptor names.
inline esp_err_t sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *outCard) {
	sdmmcModel.calls.push_back("sdmmc_card_init");
	if (SdmmcTakeFailure("sdmmc_card_init")) {
		return ESP_FAIL;
	}
	if (host == nullptr || outCard == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!sdmmcModel.hostInitialized || !sdmmcModel.slots[host->slot].inUse) {
		return ESP_ERR_INVALID_STATE;
	}

	std::memset(outCard, 0, sizeof(*outCard));
	outCard->host = *host;
	sdmmcModel.cardSlot = host->slot;
	sdmmcModel.cardMaxFreqKhz = host->max_freq_khz;
	sdmmcModel.cardPowerHandle = host->pwr_ctrl_handle;

	if (sdmmcModel.cardAbsent) {
		return ESP_ERR_TIMEOUT;
	}

	outCard->csd.sector_size = sdmmcModel.sectorSize;
	outCard->csd.capacity = static_cast<int>(sdmmcModel.sectorCount);
	return ESP_OK;
}


// Reads sectorCount sectors from startSector into dst, as the driver does for a sector count of zero, which returns ok at once.
inline esp_err_t sdmmc_read_sectors(sdmmc_card_t *card, void *dst, std::size_t startSector, std::size_t sectorCount) {
	if (sectorCount == 0) {
		return ESP_OK;
	}

	sdmmcModel.calls.push_back("sdmmc_read_sectors");
	sdmmcModel.transfers.push_back(SdmmcModelTransfer{false, startSector, sectorCount, dst});
	if (SdmmcTakeFailure("sdmmc_read_sectors") || sdmmcModel.readFails) {
		return ESP_ERR_INVALID_CRC;
	}
	if (card == nullptr || dst == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (startSector + sectorCount > sdmmcModel.sectorCount) {
		return ESP_ERR_INVALID_ARG;
	}

	std::size_t sectorBytes = static_cast<std::size_t>(sdmmcModel.sectorSize);
	if (!sdmmc_host_check_buffer_alignment(card->host.slot, dst, sectorCount * sectorBytes)) {
		sdmmcModel.unalignedDriverCalls++;
	}

	std::memcpy(dst, sdmmcModel.blocks.data() + startSector * sectorBytes, sectorCount * sectorBytes);
	return ESP_OK;
}


// Writes sectorCount sectors from src to startSector.
inline esp_err_t sdmmc_write_sectors(sdmmc_card_t *card, const void *src, std::size_t startSector, std::size_t sectorCount) {
	if (sectorCount == 0) {
		return ESP_OK;
	}

	sdmmcModel.calls.push_back("sdmmc_write_sectors");
	sdmmcModel.transfers.push_back(SdmmcModelTransfer{true, startSector, sectorCount, src});
	if (SdmmcTakeFailure("sdmmc_write_sectors") || sdmmcModel.writeFails) {
		return ESP_ERR_INVALID_CRC;
	}
	if (card == nullptr || src == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (startSector + sectorCount > sdmmcModel.sectorCount) {
		return ESP_ERR_INVALID_ARG;
	}

	std::size_t sectorBytes = static_cast<std::size_t>(sdmmcModel.sectorSize);
	if (!sdmmc_host_check_buffer_alignment(card->host.slot, src, sectorCount * sectorBytes)) {
		sdmmcModel.unalignedDriverCalls++;
	}

	std::memcpy(sdmmcModel.blocks.data() + startSector * sectorBytes, src, sectorCount * sectorBytes);
	return ESP_OK;
}
