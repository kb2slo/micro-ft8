idf_component_register(
    SRCS "decode_pipeline.cpp" "decode_core.c" "decode_budget.c" "decode_workers.c" "decode_subtract.c" "decode_retry.c" "decode_core_busy.c"
         "decode_sync.c" "decode_snr.c" "decode_fields.cpp" "heard_grid.cpp" "heard_reply.cpp"
    INCLUDE_DIRS "include"
    REQUIRES decode_types ft8_lib ft8_audio_pipeline autoseq callsign_hashtable decode_tx_state pthread
             debug_log protocol rtc_core adif dial_history heard_ring porta_proto
)

# B89: decode loop at -O2, as ft8_lib (docs/architecture/decode.md, Build).
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
