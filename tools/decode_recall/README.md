# Decode recall

Scores the firmware decoder against pinned `jt9` truth: what it decodes, and how far its SNR sits from `jt9`'s. How it fits the decode budget is in [docs/architecture/decode.md](../../docs/architecture/decode.md) (**Recall against jt9**).

```bash
python3 tools/decode_recall/report.py
```

Today's firmware settings are the default. Flags (`--candidates`, `--time-osr`, `--freq-osr`, `--decodes`, `--min-score`, `--ldpc`, `--sample-rate`, `--agc on|off`, `--levels`, `--subtract-passes`, `--subtract-neighbors`, `--subtract-fraction`, `--budget-units`, `--cost-search`, `--cost-candidate`, `--lookahead`, `--workers`) select another configuration and skip the CI floor check. The firmware searches up to twice (`--subtract-passes 2`; a search that subtracts nothing is the last), lowering each decoded signal by half its estimated SNR (`--subtract-fraction 0.5`) in the decoded `time_sub` and the neighbouring one (`--subtract-neighbors 1`). `--subtract-passes 0` is one search and no subtraction. `--discordant a.log b.log` counts messages one saved run found and the other missed.

`budget.py` decodes both corpora under a range of decode budgets and prints recall and the slots each cut; `--units` adds each slot's work with no budget. `test_budget.py` is its host test, run beside the report by `tools/check.sh` ([decode.md](../../docs/architecture/decode.md), **The work budget**).

`--lookahead N` decodes each candidate N ahead of its commit, as N + 1 workers would (256: a whole search at once); the END line's `redone` and `wasted` count what that cost. `--workers 2` runs the firmware's driver with its helper thread (`decode_workers.h`). `--mode ft4` decodes FT4, and a path written `ft4:<file>` decodes that file as FT4 in any run; `--synth-ft4 DIR` writes synthetic FT4 periods; `--trigger-blocks N` starts the decode once N blocks are in. `sweep_start.py` scores decode starts at the budget two workers fit after each ([decode.md](../../docs/architecture/decode.md), **Decoding later in the slot**). `test_lookahead.py` holds both to the serial order's output on both corpora and prints those costs, also run by `tools/check.sh` ([decode.md](../../docs/architecture/decode.md), **Channels**).

The report also runs both corpora as synthetic I/Q through the receive front end ([tools/iq_convert](../iq_convert/README.md)), balanced and with a 0.5 dB, 2° mixer imbalance, with the corpus's next slot in the mirror channel; the balanced arm has floors, the imbalanced one is reported.

`--audio-rounds N` is host research for row [kkap](../../docs/ROADMAP.md#kkap), not what the firmware does: after a decode, each new message is taken out of the 6 kHz audio (`audio_subtract.c`: its GFSK phase rebuilt, its start and frequency refined on the audio, a slowly varying complex amplitude estimated and subtracted, strongest first) and the firmware's decode runs again on what is left, up to N more times; a round that finds nothing new is the last. `--audio-window SYMBOLS` is the amplitude filter's width (2), `--audio-refine 0` skips the refinement, `--audio-time-bias` and `--audio-time-span` place its search (−0.155 s, where the decoder's block grid sits against the samples at these settings, and 0.08 s either side), and `--audio-verbose` prints each fit. `tools/decode_bench/score_subtract.py` scores it; the measurement is in the [2026-11-02 corpus](../decode_bench/corpus/qmx-2026-11-02/README.md) (**Audio subtraction**).

`--write-truth` needs `jt9` from WSJT-X 3.0.1 on `PATH` and is not a CI step. `--write-baseline` records the floors CI enforces, including the SNR's mean error and spread against `jt9`; rerun it after a deliberate SNR change.
