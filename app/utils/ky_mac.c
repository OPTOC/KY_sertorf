#include "ky_mac.h"


esp_err_t esp_efuse_mac_get_default_id(uint8_t *mac)
{
    esp_err_t err = esp_efuse_mac_get_default(mac);
    if (err != ESP_OK) {
        return err;
    }
#if CONFIG_SOC_IEEE802154_SUPPORTED
    return insert_mac_ext_into_mac(mac);
#else
    return ESP_OK;
#endif
}