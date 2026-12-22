# QMX moved-dial corpus, 2026-12-21

Does a QMX hear FT8 on 14.074 as well with its dial on 14.084 as with it on 14.074? The
station moves the dial there to hear 14.090 too ([radio.md](../../../../docs/architecture/radio.md)), which puts
14.074's audio 2 to 5 kHz from the LO in place of 12 to 15 kHz. **It does:** no loss found, in SNR or in decodes.

The audio, 240 WAVs (1 GB), is not published; the maintainer has it. The manifest here is a copy (`20m.jsonl`), so
every file's SHA-256 is in git.

## The station and the run

* QMX, firmware 1_04_010, its USB-C straight into a Linux workstation with NTP-synced time; IQ mode, Digi, VFO A.
  The main station ran on an HL2 meanwhile.
* `tools/qmx_record.py --mode-tag iq --alternate 2 --dial-hz 14074000 --alternate-dial 14084000 --minutes 60`:
  240 slots, 22:35:45–23:35:30 UTC (16:35–17:35 CST), two slots on each dial in turn, 0 overflows. The manifest's
  `recorder` reads `-dirty`: `--alternate-dial` was not yet committed.
* **Eight slots carry the wrong dial.** The QMX's sample clock runs fast, so by the last five minutes a slot's
  file started more than 0.5 s early, before the dial's move, which then went out 0.5 s before the boundary: the
  dial read at the file's start was the turn before's. They are the slots from 23:30:45 on whose `dial_hz` is not
  their turn's. The recorder now moves the dial 1 s before the boundary.

## How it was scored, and what it found

`python3 tools/decode_bench/score_ab.py DIR --arm-field dial_hz --channel-dial-hz 14074000` over the first 220
slots (55 minutes), whose dials are all right, and as a check over all 240 with the eight dials corrected. Its
output for both is `score.txt`. ± is one standard error.

| With the dial on 14.084, against 14.074 | First 55 minutes | All, corrected |
| --- | --- | --- |
| The same station's `jt9` SNR | 0.14 ± 0.07 dB better | 0.12 ± 0.07 dB better |
| Decodes lost, `jt9` | 0.7% ± 1.2% | 0.5% ± 1.1% |
| Decodes lost, ours | 1.5% ± 1.4% | 1.4% ± 1.3% |

* **The same station** is a sender heard within 5 Hz in two slots 30 s apart, one on each dial: 8,153 pairs in the
  55 minutes. It hardly depends on how many stations are on, as a count of decodes does.
* **Nearest the LO,** audio 200 to 1,000 Hz, stations of −10 dB and up read 0.09 ± 0.12 dB better with the dial
  moved, so nothing of the LO's shows there.
* **The limits set before scoring** were 0.5 dB and 5% of decodes.
* **Not measured:** other bands, another QMX. On 15 m and 10 m, 21.091 and 28.091 would put the dial 11 kHz above
  FT8's, FT8's audio 1 to 4 kHz from the LO, nearer than here.
