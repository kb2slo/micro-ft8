#pragma once

// Reads, at each CAT link-up, the QMX settings the station depends on, with the Menu Manager
// (architecture/radio.md, Menu Manager): each band's name, Transmit flag, four PTT outputs and
// frequency range from the Band config. table, then System config's Band version, Serial 6 on PTT,
// Band limits and RX outside band, then the settings
// Settings > Radio & bands shows (kQmxSettingPath, one per radio_setting_t). Pure: the caller
// sends each command and hands back the replies, so the host test drives it with made-up replies.
//
// One query at a time: `MM<path>;` then wait for its `MM<value>;`, or `?;` for an item the radio
// refused (read as unknown, and the read goes on). The band names are read from column 0 until a
// column reads 0 (no band) or the table's 16 columns end; only those columns' flags are read. No
// reply in time ends the read (NoReply): a radio that has stopped answering is not asked 70 times.
// A transmission pauses it, and the query in flight is asked again after. A link that drops forgets
// everything, since the next radio plugged in may be another.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static constexpr int kQmxMenuBandColumns = 16;  // Band config.[16] on QMX 1_04_010
static constexpr int64_t kQmxMenuReplyMs = 1000;

// The radio's settings that the app shows and writes (radio_setting_t, radio_control.h), each by its Menu
// Manager path and the shape its own menu editor takes. A setting is a line here and a key there.
static constexpr int kQmxSettingCount = 3;
static constexpr int kQmxSettingValueMax = 12;  // RADIO_SETTING_VALUE_MAX
static constexpr const char* kQmxSettingPath[kQmxSettingCount] = {
    "Protection|Tune %",          // RADIO_SETTING_TUNE_PCT: a byte, "25"
    "Protection|Max. PA voltage",  // RADIO_SETTING_PA_VOLTS: a decimal, "11.5" (QMX 1_04_010, 2026-11-15)
    "System config|RX outside band",  // RADIO_SETTING_RX_OUTSIDE: a list, "OFF" or "ON" (1_04_010, 2026-12-23)
};
static constexpr int kQmxSettingRxOutside = 2;

// What the radio's own menu editor lets an operator enter for each setting: whole digits, and digits
// after the point. The QMX stores whatever an MM write sends (Tune % 250 was taken and shown on its
// menu, 1_04_010, 2026-11-16), so this is the only range check (architecture/radio.md, The radio's
// settings in Radio & bands). Read from each item's description (`MM<path>?;`, its param: the
// editor's width), as tools/qmx_menu_probe printed it: Tune % a byte of 2, Max. PA voltage a decimal
// of 4 ("11.5"). A setting that is a switch takes the two words its list holds, ON and OFF, and no number.
struct QmxSettingShape {
    int8_t digits;    // before the point
    int8_t decimals;  // after it; 0: a whole number
    bool on_off;      // "ON" or "OFF" instead
};
static constexpr QmxSettingShape kQmxSettingShape[kQmxSettingCount] = {
    {2, 0, false},  // Tune %: 0 to 99
    {2, 1, false},  // Max. PA voltage: 0 to 99.9
    {0, 0, true},   // RX outside band
};

// A Band config. flag: 1 ENABLED, 0 DISABLED, -1 not read (refused, or not a known value).
enum QmxBandFlag : uint8_t {
    kQmxFlagTransmit,
    kQmxFlagTxPtt5v,
    kQmxFlagTxPttGround,
    kQmxFlagRxPtt5v,
    kQmxFlagRxPttGround,
    kQmxFlagCount,
};

// The Band config. row each flag is read from, by the name the radio gives it.
static constexpr const char* kQmxBandFlagRow[kQmxFlagCount] = {
    "Transmit", "TX PTT +5V", "TX PTT grounded", "RX PTT +5V", "RX PTT grounded",
};

// The Band config. rows that bound a band: a frequency set over CAT inside them selects this band and its
// filters (architecture/radio.md, What a QMX tunes to).
static constexpr int kQmxBandRangeRows = 2;
static constexpr const char* kQmxBandRangeRow[kQmxBandRangeRows] = {"Frequency min.", "Frequency max."};

struct QmxBandSettings {
    int band_m = 0;  // Band name (m): 160, 80, ... 6
    int8_t flag[kQmxFlagCount] = {-1, -1, -1, -1, -1};
    uint32_t range_hz[kQmxBandRangeRows] = {0, 0};  // Frequency min. and max., Hz; 0 not read
};

struct QmxRadioSettings {
    int band_count = 0;  // columns 0 .. band_count-1 hold a band
    QmxBandSettings bands[kQmxMenuBandColumns];
    char band_version[24] = {};  // "QMX+ 160-6m"; empty when not read
    int8_t serial6_on_ptt = -1;  // 1 ENABLED (the PTT jack is a serial port), 0 DISABLED, -1 not read
    int8_t band_limits = -1;     // 1 a region's limits apply ("ITU Region 2", "Japan"), 0 "None", -1 not read
    int8_t rx_outside_band = -1;  // 1 ON, 0 OFF, -1 not read
    char setting[kQmxSettingCount][kQmxSettingValueMax] = {};  // as the radio gives it; empty: not read
};

enum class QmxMenuReadPhase : uint8_t {
    Idle,     // the current query has not been sent
    Waiting,  // sent; its reply is awaited
    Done,     // read, or given up on; nothing more until the link drops
};

enum class QmxMenuReadAction : uint8_t {
    None,
    Send,     // send qmx_menu_read_command()
    Done,     // every item read: result holds the radio's settings
    NoReply,  // a query went unanswered: the read stopped, result is partial
};

// What is being read: the band names, then each band's flags and its range, then the System config
// items, then each setting.
enum class QmxMenuStage : uint8_t {
    BandName, BandFlag, BandRange, BandVersion, Serial6, BandLimits, Setting, Finished
};

struct QmxMenuRead {
    QmxMenuReadPhase phase = QmxMenuReadPhase::Idle;
    QmxMenuStage stage = QmxMenuStage::BandName;
    int column = 0;
    int flag = 0;
    int range = 0;
    int setting = 0;
    int64_t deadline_ms = 0;
    uint32_t mm_seen = 0;       // the caller's MM reply count when the query went out
    uint32_t refused_seen = 0;  // and its `?;` count
    QmxRadioSettings result;
};

// The command for the current query, such as `MMBand config.|TX PTT grounded[3];`.
static inline void qmx_menu_read_command(const QmxMenuRead& read, char* out, size_t cap)
{
    switch (read.stage) {
        case QmxMenuStage::BandName:
            snprintf(out, cap, "MMBand config.|Band name (m)[%d];", read.column);
            return;
        case QmxMenuStage::BandFlag:
            snprintf(out, cap, "MMBand config.|%s[%d];", kQmxBandFlagRow[read.flag], read.column);
            return;
        case QmxMenuStage::BandRange:
            snprintf(out, cap, "MMBand config.|%s[%d];", kQmxBandRangeRow[read.range], read.column);
            return;
        case QmxMenuStage::BandVersion:
            snprintf(out, cap, "MMSystem config|Band version;");
            return;
        case QmxMenuStage::BandLimits:
            snprintf(out, cap, "MMSystem config|Band limits;");
            return;
        case QmxMenuStage::Serial6:
            snprintf(out, cap, "MMSystem config|GPS & Ser. ports|Serial 6 on PTT;");
            return;
        case QmxMenuStage::Setting:
            snprintf(out, cap, "MM%s;", kQmxSettingPath[read.setting]);
            return;
        case QmxMenuStage::Finished:
            break;
    }
    if (cap > 0) {
        out[0] = 0;
    }
}

// ENABLED 1, DISABLED 0, anything else -1.
static inline int8_t qmx_menu_flag_value(const char* value)
{
    if (strcmp(value, "ENABLED") == 0) {
        return 1;
    }
    if (strcmp(value, "DISABLED") == 0) {
        return 0;
    }
    return -1;
}

// A band name: digits only, else 0 (no band).
static inline int qmx_menu_band_value(const char* value)
{
    int m = 0;
    if (value[0] == 0) {
        return 0;
    }
    for (const char* p = value; *p; ++p) {
        if (*p < '0' || *p > '9' || m > 100000) {
            return 0;
        }
        m = m * 10 + (*p - '0');
    }
    return m;
}

// A frequency in Hz: digits only and at most 4 GHz, else 0 (not read).
static inline uint32_t qmx_menu_hz_value(const char* value)
{
    uint64_t hz = 0;
    if (value[0] == 0) {
        return 0;
    }
    for (const char* p = value; *p; ++p) {
        if (*p < '0' || *p > '9' || hz > 4000000000ull) {
            return 0;
        }
        hz = hz * 10 + (uint64_t)(*p - '0');
    }
    return hz > 4000000000ull ? 0 : (uint32_t)hz;
}

// Stores one reply (`value` null: refused) and moves to the next query.
static inline void qmx_menu_read_take(QmxMenuRead& read, const char* value)
{
    QmxRadioSettings& r = read.result;
    switch (read.stage) {
        case QmxMenuStage::BandName: {
            const int m = value ? qmx_menu_band_value(value) : 0;
            if (m > 0) {
                r.bands[read.column].band_m = m;
                r.band_count = read.column + 1;
                if (++read.column < kQmxMenuBandColumns) {
                    return;
                }
            }
            read.column = 0;
            read.flag = 0;
            read.stage = r.band_count > 0 ? QmxMenuStage::BandFlag : QmxMenuStage::BandVersion;
            return;
        }
        case QmxMenuStage::BandFlag:
            r.bands[read.column].flag[read.flag] = value ? qmx_menu_flag_value(value) : -1;
            if (++read.flag < kQmxFlagCount) {
                return;
            }
            read.flag = 0;
            if (++read.column < r.band_count) {
                return;
            }
            read.column = 0;
            read.range = 0;
            read.stage = QmxMenuStage::BandRange;
            return;
        case QmxMenuStage::BandRange:
            r.bands[read.column].range_hz[read.range] = value ? qmx_menu_hz_value(value) : 0;
            if (++read.range < kQmxBandRangeRows) {
                return;
            }
            read.range = 0;
            if (++read.column < r.band_count) {
                return;
            }
            read.stage = QmxMenuStage::BandVersion;
            return;
        case QmxMenuStage::BandVersion:
            if (value) {
                snprintf(r.band_version, sizeof(r.band_version), "%s", value);
            }
            read.stage = QmxMenuStage::Serial6;
            return;
        case QmxMenuStage::Serial6:
            r.serial6_on_ptt = value ? qmx_menu_flag_value(value) : -1;
            read.stage = QmxMenuStage::BandLimits;
            return;
        case QmxMenuStage::BandLimits:
            // "None" lifts them; any other value names a region whose limits apply.
            r.band_limits = !value || !value[0] ? -1 : strcmp(value, "None") == 0 ? 0 : 1;
            read.setting = 0;
            read.stage = kQmxSettingCount > 0 ? QmxMenuStage::Setting : QmxMenuStage::Finished;
            return;
        case QmxMenuStage::Setting:
            if (value) {
                snprintf(r.setting[read.setting], sizeof(r.setting[read.setting]), "%s", value);
            }
            if (read.setting == kQmxSettingRxOutside) {
                r.rx_outside_band = !value ? -1 : strcmp(value, "ON") == 0 ? 1 : strcmp(value, "OFF") == 0 ? 0 : -1;
            }
            if (++read.setting >= kQmxSettingCount) {
                read.stage = QmxMenuStage::Finished;
            }
            return;
        case QmxMenuStage::Finished:
            return;
    }
}

// One step. `ready`: CAT is up. `busy`: a transmission, Tune, sweep or prime is running, so nothing
// goes out (a query in flight is asked again after). `mm_count` and `refused_count`: how many MM
// replies and `?;` replies the radio has sent since boot, never reset; `mm_value`: the last MM
// reply's value, without `MM` and `;`.
static inline QmxMenuReadAction qmx_menu_read_step(QmxMenuRead& read, bool ready, bool busy, uint32_t mm_count,
                                                   const char* mm_value, uint32_t refused_count, int64_t now_ms)
{
    if (!ready) {
        read = QmxMenuRead{};
        return QmxMenuReadAction::None;
    }
    switch (read.phase) {
        case QmxMenuReadPhase::Idle:
            if (busy) {
                return QmxMenuReadAction::None;
            }
            read.phase = QmxMenuReadPhase::Waiting;
            read.deadline_ms = now_ms + kQmxMenuReplyMs;
            read.mm_seen = mm_count;
            read.refused_seen = refused_count;
            return QmxMenuReadAction::Send;
        case QmxMenuReadPhase::Waiting:
            if (busy) {
                read.phase = QmxMenuReadPhase::Idle;
                return QmxMenuReadAction::None;
            }
            if (mm_count != read.mm_seen) {
                qmx_menu_read_take(read, mm_value);
            } else if (refused_count != read.refused_seen) {
                qmx_menu_read_take(read, nullptr);
            } else if (now_ms >= read.deadline_ms) {
                read.phase = QmxMenuReadPhase::Done;
                return QmxMenuReadAction::NoReply;
            } else {
                return QmxMenuReadAction::None;
            }
            if (read.stage == QmxMenuStage::Finished) {
                read.phase = QmxMenuReadPhase::Done;
                return QmxMenuReadAction::Done;
            }
            // The next query goes out at once, as Idle would send it.
            read.deadline_ms = now_ms + kQmxMenuReplyMs;
            read.mm_seen = mm_count;
            read.refused_seen = refused_count;
            return QmxMenuReadAction::Send;
        case QmxMenuReadPhase::Done:
            return QmxMenuReadAction::None;
    }
    return QmxMenuReadAction::None;
}
