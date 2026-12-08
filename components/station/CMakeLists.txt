# The station's settings: the key=value lines CONFIG carries, and station.json, the file they are kept
# in. No ESP-IDF; host_mock builds the same units.
idf_component_register(
    SRCS "station.cpp" "station_file.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES cjson porta_proto
)
