idf_component_register(
    SRCS "main.cpp"
         "qmx_transport.cpp"
         "hl2_transport.cpp"
         "hl2_radio.cpp"
         "listen_task.cpp"
         "radio_select.cpp"
         "decode_seams.cpp"
         "porta_board.cpp"
         "porta_host.cpp"
         "station_storage.cpp"
         "radio_identity.cpp"
         "tx_scheduler.cpp"
         "flash_table_update.cpp"
    INCLUDE_DIRS "."
    REQUIRES usb usb_host_cdc_acm usb_host_uac esp_timer radio_control amp_band_prime swr_sweep swr_trip tx_watchdog
             autoseq callsign_hashtable protocol ft8_audio_pipeline decode_pipeline
             rtc_core iq_frontend porta porta_proto debug_log
             storage_service station qso_log adif flash_table spi_flash app_update
             hl2_proto hl2_tx gfsk_tx listen_dsp esp_eth esp_netif esp_event lwip
    # decode_seams.cpp defines this board's side of the seams
    # (log_rxtx_line, ...) that shared components bare-forward-declare
    # rather than REQUIRES --
    # nothing in main.cpp itself calls them, so the linker's normal
    # reference-driven archive extraction never has a reason to pull these
    # objects in. WHOLE_ARCHIVE (same mechanism ESP-IDF's own components use
    # for registration-pattern code) includes every object in this library
    # unconditionally instead of relying on scan-order luck.
    WHOLE_ARCHIVE
)

# The firmware carries its partition table, to grow `storage` on a board flashed with a smaller one
# (flash_table_update.cpp): the file the build writes for the flasher.
idf_build_get_property(build_dir BUILD_DIR)
# Another directory's rule writes it, so say here that it is generated: a clean build has no such file
# when CMake looks for it.
set_source_files_properties("${build_dir}/partition_table/partition-table.bin" PROPERTIES GENERATED TRUE)
target_add_binary_data(${COMPONENT_LIB} "${build_dir}/partition_table/partition-table.bin" BINARY
                       DEPENDS partition_table_bin)
