# cJSON 1.7.19 (github.com/DaveGamble/cJSON, MIT), unmodified: station.json's reader and writer
# (docs/architecture/main_board.md, The settings file). Vendored and not ESP-IDF's copy, so the host
# tests build the same source the firmware links.
idf_component_register(
    SRCS "cJSON.c"
    INCLUDE_DIRS "."
)
