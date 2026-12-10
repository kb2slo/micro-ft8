# Whether the partition table on flash is the one this build carries, or one it may grow into it
# (flash_table.h). No dependencies: the caller reads and writes the flash, so it is host-tested as is.
idf_component_register(
    SRCS "flash_table.cpp"
    INCLUDE_DIRS "include"
)
