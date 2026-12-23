# Where a board's full configuration lives, and when it is made again. Included by each board's
# CMakeLists.txt before ESP-IDF's project.cmake.
#
# sdkconfig.defaults is the source: the settings we chose, each with its reason. The full sdkconfig ESP-IDF
# generates from it is build output, so it is kept in the build directory, as ESP-IDF's own
# examples/build_system/cmake/multi_config does. ESP-IDF applies a default only to a setting sdkconfig does not
# hold yet, so a default changed after sdkconfig exists is ignored without a word, and a file kept beside the
# source outlives every pull: a sidekick built that way ran for ten days without the transmit buffers its
# defaults set aside (2026-12-23). So when the defaults are newer than the sdkconfig made from them, it is
# deleted here and ESP-IDF makes it again, and a change to the defaults configures the build again, which
# ESP-IDF does not arrange itself.
#
# What that costs: a setting changed by hand (idf.py menuconfig) lasts until the defaults next change. One
# worth keeping belongs in sdkconfig.defaults.
set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
set(sdkconfig_source "${CMAKE_SOURCE_DIR}/sdkconfig.defaults")
if(EXISTS "${SDKCONFIG}" AND "${sdkconfig_source}" IS_NEWER_THAN "${SDKCONFIG}")
    message(STATUS "sdkconfig.defaults is newer than ${SDKCONFIG}: making it again")
    file(REMOVE "${SDKCONFIG}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sdkconfig_source}")
