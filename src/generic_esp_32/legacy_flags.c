/*
 * Build flags were renamed from CONFIG_TWOMES_* to CONFIG_NFH_* (NFH = NeedForHeat). Stop a build that still uses an
 * old name, instead of silently building without the feature it asked for.
 */
#if defined(CONFIG_TWOMES_PRESENCE_DETECTION) || defined(CONFIG_TWOMES_PRESENCE_DETECTION_PARALLEL) ||                 \
    defined(CONFIG_TWOMES_OTA_FIRMWARE_UPDATE) || defined(CONFIG_TWOMES_PROV_TRANSPORT_BLE) ||                          \
    defined(CONFIG_TWOMES_PROV_TRANSPORT_SOFTAP) || defined(CONFIG_TWOMES_CUSTOM_GPIO) ||                               \
    defined(CONFIG_TWOMES_STRESS_TEST) || defined(CONFIG_TWOMES_SERVER_HOSTNAME) ||                                     \
    defined(CONFIG_TWOMES_ALT_SERVER_HOSTNAMES) || defined(CONFIG_TWOMES_API_PREFIX) ||                                 \
    defined(CONFIG_TWOMES_SCD41_PROTO_HAT) || defined(CONFIG_TWOMES_SCD41_CO2L)
#error "Build flags are renamed: use CONFIG_NFH_* instead of CONFIG_TWOMES_*."
#endif
