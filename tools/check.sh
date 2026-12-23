#!/usr/bin/env bash
# Every check CI runs, from one command. CI calls this script, one check per
# step, so the two cannot drift. What each check covers: docs/TEST_PLAN.md
# (Automated).
#
#   tools/check.sh                every check
#   tools/check.sh --changed      only the checks a change since BASE can affect
#   tools/check.sh --only a,b     the named checks
#   tools/check.sh --list         the checks, and which --changed would run
#
#   --base REV   what --changed, docs and commits compare against
#                (default: the merge base of HEAD and origin/main)
#   --head REV   the last commit the commits check reads (default: HEAD)
#   --allow-skip a,b
#                accept a named check that cannot run here; it is still
#                reported SKIP, as not verified. Only the person running the
#                checks passes this (AGENTS.md, Never report a field check
#                as passed)
#   -v           every check's output as it runs (the default under CI);
#                otherwise it goes to build/check/<name>.log, and a failing
#                check prints its last lines
#
# The firmware builds (p4, sidekick) need idf.py on PATH (source
# esp-idf/export.sh), and the web checks need Node and npm. A selected check
# whose tool is missing stops the run before it starts and exits 2, and a
# SKIP that gets past that (or one --allow-skip accepted) is never a pass:
# an unallowed one exits 1.
# CI builds firmware in its own jobs, in ESP-IDF's container.
set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

CHECKS="web webapp host_mock sim browser tx_e2e decode_recall tools getting_started docs commits locks sidekick p4"
HOST_CHECKS="web webapp host_mock sim browser tx_e2e decode_recall tools getting_started"
LOG_DIR="build/check"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
IDF_VERSION="v5.5.6"  # AGENTS.md, Local IDF build / flash

# What a changed path can affect, as case patterns (a * also crosses /). A
# changed .md file counts only for a pattern that names it. A tracked path no
# check claims, and not in NO_CHECK, runs every host check; an untracked one
# counts only where a check claims it, so local clutter does not run them all.
triggers() {
  case "$1" in
    web)             echo 'webapp/app/* webapp/tools/*' ;;
    webapp)          echo 'webapp/*' ;;
    host_mock)       echo 'components/* host_mock/* sidekick/main/* webapp/tools/app_pack.py' ;;
    sim)             echo 'components/* host_mock/* sidekick/main/* webapp/tests/*' ;;
    browser)         echo 'webapp/app/* webapp/tools/* webapp/tests/browser/* host_mock/sim_station.cpp host_mock/sim_listen.* host_mock/scenario.* host_mock/test_qso.json host_mock/Makefile components/listen_dsp/* sidekick/main/listen_ring.* components/station/* components/autoseq/* components/radio_control/qmx_iq_channel.cpp components/hl2_proto/include/hl2_rx_frontend.h tools/serve_webapp_local.py sidekick/main/web/pairing.js' ;;
    tx_e2e)          echo 'components/* tests/tx_e2e/*' ;;
    decode_recall)   echo 'components/* tools/decode_recall/* tools/iq_convert/*' ;;
    tools)           echo 'tools/qmx_record.py tools/hl2_record.py tools/hl2_pcap.py tools/p4_console.py tools/decode_bench/score_events.py tools/make_manifest.py tools/build_version.py tools/dev_build.py tools/cut_release.py tools/licences.py tools/test_*.py test_apps/decode_bench/tools/run_on_device.py test_apps/decode_bench/tools/test_run_on_device.py webapp/tools/sidekick.py webapp/tools/install_firmware.py webapp/tools/install_app.py webapp/tools/app_pack.py sidekick/main/app_push.c sidekick/main/app_serve.c components/porta_proto/include/porta_proto.h sidekick/partitions.csv' ;;
    getting_started) echo 'webapp/app/* webapp/tools/* webapp/getting-started.md webapp/getting-started-hl2.md sidekick/main/* poe_p4/main/*' ;;
    # The paths filter of ci.yml's `changes` job, which gates CI's firmware jobs, but for the web
    # app's sources: CI builds firmware on a change to them because the sidekick's image carries
    # the app and a dev build must be published, while here an app edit is proved by the web
    # checks, and selecting the sidekick's build for it would ask every web change for ESP-IDF.
    # The sidekick's build does run the web build's packer, so those two files are its own.
    sidekick)        echo 'components/* sidekick/* poe_p4/* idf_component.yml */idf_component.yml tools/*.cmake tools/build_version.py tools/check_ram_budget.py tools/licences.py webapp/app/licences.json .github/workflows/ci.yml webapp/tools/build.py webapp/tools/app_pack.py' ;;
    p4)              echo 'components/* sidekick/* poe_p4/* idf_component.yml */idf_component.yml tools/*.cmake tools/build_version.py tools/check_ram_budget.py tools/licences.py webapp/app/licences.json .github/workflows/ci.yml' ;;
  esac
}
NO_CHECK='*.md docs/* LICENSE *.jpeg *.jpg *.png *.svg .gitignore */.gitignore .cursor/*'
ALL_HOST='.github/workflows/ci.yml'  # claimed by the firmware checks, and also what runs the host ones

usage() { sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }

MODE=all ONLY="" ALLOW_SKIP="" BASE="" HEAD_REV=HEAD LIST=0 VERBOSE=0
[ -n "${CI:-}" ] && VERBOSE=1
while [ $# -gt 0 ]; do
  case "$1" in
    --changed) MODE=changed ;;
    --only) [ $# -ge 2 ] || usage; MODE=only ONLY="$(echo "$2" | tr ',' ' ')"; shift ;;
    --allow-skip) [ $# -ge 2 ] || usage; ALLOW_SKIP="$(echo "$2" | tr ',' ' ')"; shift ;;
    --base) [ $# -ge 2 ] || usage; BASE="$2"; shift ;;
    --head) [ $# -ge 2 ] || usage; HEAD_REV="$2"; shift ;;
    --list) LIST=1 ;;
    -v|--verbose) VERBOSE=1 ;;
    -h|--help) usage ;;
    *) echo "check.sh: unknown argument $1" >&2; usage ;;
  esac
  shift
done

# A push that creates a branch has no `before`; GitHub sends all zeros.
case "$BASE" in *[!0]*) ;; *) BASE="" ;; esac
if [ -n "$BASE" ]; then
  git rev-parse --verify -q "$BASE^{commit}" >/dev/null || { echo "check.sh: --base $BASE is not a commit here" >&2; exit 2; }
elif git rev-parse --verify -q origin/main >/dev/null; then
  # A shallow clone (CI's host-tests checkout) may not reach the merge base.
  BASE="$(git merge-base HEAD origin/main 2>/dev/null || git rev-parse HEAD)"
else
  BASE="$(git rev-parse HEAD)"
fi

for name in $ONLY $ALLOW_SKIP; do
  case " $CHECKS " in *" $name "*) ;; *) echo "check.sh: no check named $name (checks: $CHECKS)" >&2; exit 2 ;; esac
done

# ---- selection ------------------------------------------------------------

# "T<tab>path" for each tracked path changed since BASE, "U<tab>path" for each
# untracked one.
changed_files() {
  git diff --name-only --no-renames "$BASE" | sed 's/^/T	/'
  git ls-files --others --exclude-standard | sed 's/^/U	/'
}

SELECTED=" docs commits locks "
select_check() {  # name, the path that selected it
  case "$SELECTED" in *" $1 "*) return ;; esac
  SELECTED="$SELECTED$1 "
  printf -v "WHY_$1" '%s' "$2"
}

matches() {  # path, patterns...
  local path="$1" pat; shift
  for pat in "$@"; do
    case "$path" in *.md) case "$pat" in *.md) ;; *) continue ;; esac ;; esac
    # shellcheck disable=SC2254
    case "$path" in $pat) return 0 ;; esac
  done
  return 1
}

select_changed() {
  local kind path name claimed
  set -f
  while IFS=$'\t' read -r kind path; do
    claimed=0
    for name in $CHECKS; do
      case "$name" in docs|commits) continue ;; esac
      # shellcheck disable=SC2046
      if matches "$path" $(triggers "$name"); then
        select_check "$name" "$path"
        claimed=1
      fi
    done
    # shellcheck disable=SC2086
    if { [ "$claimed" = 0 ] && [ "$kind" = T ] && ! matches "$path" $NO_CHECK; } || matches "$path" $ALL_HOST; then
      for name in $HOST_CHECKS; do select_check "$name" "$path"; done
    fi
  done < <(changed_files)
  set +f
}

case "$MODE" in
  all) SELECTED=" $CHECKS " ;;
  only) SELECTED=" $ONLY " ;;
  changed) select_changed ;;
esac

if [ "$LIST" = 1 ]; then
  echo "base $(git rev-parse --short "$BASE")$( [ "$MODE" = changed ] && echo ", checks a change since it can affect")"
  for name in $CHECKS; do
    why="WHY_$name"
    case "$SELECTED" in
      *" $name "*) printf '  run   %-16s %s\n' "$name" "${!why:-}" ;;
      *)           printf '  --    %-16s\n' "$name" ;;
    esac
  done
  exit 0
fi

# ---- tools ----------------------------------------------------------------

tools_for() {  # the commands a check cannot run without
  case "$1" in
    web|getting_started|browser) echo "node npm" ;;
    webapp|sim)          echo "node" ;;
    sidekick)            echo "idf.py node npm" ;;
    p4)                  echo "idf.py" ;;
  esac
}

# A selected check whose tool is missing stops the run here, in a second, with
# everything that is missing named at once, instead of after the checks that
# could run. The need_* functions below still skip, for a tool found here that
# fails there.
preflight() {
  # Outside CI, say when this clone has not turned on the pre-push hook that runs these checks.
  if [ -z "${CI:-}" ] && [ "$(git config core.hooksPath 2>/dev/null)" != ".githooks" ]; then
    echo "check.sh: the pre-push hook is off in this clone; turn it on: git config core.hooksPath .githooks" >&2
  fi
  local name tool missing="" hint=""
  for name in $CHECKS; do
    case "$SELECTED" in *" $name "*) ;; *) continue ;; esac
    case " $ALLOW_SKIP " in *" $name "*) continue ;; esac
    for tool in $(tools_for "$name"); do
      command -v "$tool" >/dev/null && continue
      missing="$missing  $name: $tool not on PATH"$'\n'
      case "$tool" in
        idf.py) hint="$hint  idf.py: source esp-idf/export.sh (ESP-IDF $IDF_VERSION)"$'\n' ;;
        *)      hint="$hint  $tool: install it (CONTRIBUTING.md, Setup)"$'\n' ;;
      esac
    done
  done
  [ -z "$missing" ] && return 0
  {
    echo "check.sh: NOT RUNNING. These checks cannot run on this machine, so a green result would verify nothing:"
    printf '%s' "$missing"
    echo "Fix:"
    printf '%s' "$hint" | sort -u
    echo "Only the person running the checks may accept the gap: --allow-skip <check>[,<check>]."
  } >&2
  exit 2
}

# ---- the checks -----------------------------------------------------------
# Each runs in a subshell under set -e. Exit 3 with a "SKIP: why" line means
# the check could not run here.

skip() { echo "SKIP: $*"; exit 3; }

need_submodule() {
  [ -e components/ft8_lib/vendor/ft8 ] ||
    { echo "components/ft8_lib/vendor is empty: run git submodule update --init (CONTRIBUTING.md, Setup)"; exit 1; }
}

need_node() {
  command -v node >/dev/null || skip "node not on PATH (CONTRIBUTING.md, Setup)"
}

need_npm() {
  need_node
  command -v npm >/dev/null || skip "npm not on PATH (CONTRIBUTING.md, Setup)"
  local lock=webapp/tools/package-lock.json installed=webapp/tools/node_modules/.package-lock.json
  if [ ! -f "$installed" ] || [ "$lock" -nt "$installed" ]; then npm ci --prefix webapp/tools; fi
}

need_idf() {
  command -v idf.py >/dev/null || skip "idf.py not on PATH (source esp-idf/export.sh, ESP-IDF $IDF_VERSION)"
  case "$(idf.py --version 2>/dev/null)" in
    *"$IDF_VERSION"*) ;;
    *) echo "warning: $(idf.py --version 2>/dev/null), not ESP-IDF $IDF_VERSION as CI builds with" ;;
  esac
}

# The app the sidekick's image embeds (docs/architecture/webapp.md, Build): minify,
# compile-check every script, gzip, hold the size budget, pack; then the
# compress step and the pack on synthetic assets.
check_web() {
  need_npm
  python3 webapp/tools/build.py
  python3 webapp/tools/test_build.py
}

# Every webapp/tests/test_*.js but the station simulator's (check sim). Globbed,
# not listed: a hand-kept list misses the test added next.
check_webapp() {
  local t ran=0 failed=0
  need_npm  # test_script_layout.js parses with webapp/tools' terser
  for t in webapp/tests/test_*.js; do
    case "$t" in */test_sim_*) continue ;; esac
    echo "===== $t ====="
    node "$t" || failed=1
    ran=$((ran + 1))
  done
  echo "ran $ran webapp tests"
  return "$failed"
}

# The scenario runner over every test_*.json, then every host_test_* binary the
# Makefile built, globbed for the same reason as check_webapp.
check_host_mock() {
  local f t ran=0 failed=0
  need_submodule
  make -C host_mock -j"$JOBS"
  cd host_mock
  for f in test_*.json; do
    echo "===== $f ====="
    ./host_test "$f" || failed=1
  done
  for t in host_test_*; do
    [ -x "$t" ] && [ ! -d "$t" ] || continue
    case "$t" in *.exe) continue ;; esac
    echo "===== $t ====="
    ./"$t" || failed=1
    ran=$((ran + 1))
  done
  echo "ran $ran host_test_* binaries"
  # A Makefile or glob change that stops running the suite fails loudly
  # rather than passing with no tests.
  if [ "$ran" -lt 15 ]; then
    echo "${CI:+::error::}expected at least 15 host_test_* binaries, ran $ran"
    failed=1
  fi
  return "$failed"
}

check_sim() {
  local t failed=0
  need_node
  need_submodule
  make -C host_mock -j"$JOBS" sim_station
  for t in webapp/tests/test_sim_*.js; do
    echo "===== $t ====="
    node "$t" || failed=1
  done
  return "$failed"
}

# The web app as it ships, in headless Chrome against the station simulator: every
# webapp/tests/browser/test_*.js (webapp/tests/browser/harness.js). Chrome is the one installed; without
# it the check skips here and fails under CI, as the getting-started sheet does.
check_browser() {
  local t rc secs failed=0 ran=0 runs n changed dir out par
  need_npm
  need_submodule
  python3 webapp/tools/build.py
  make -C host_mock -j"$JOBS" sim_station
  # A test this change adds or edits runs three times: one that reads the simulator's clock can pass twice in
  # three, and a single green run lets it through (AGENTS.md, Judge by verifiability). CI's checkout has no base
  # to compare against, so there every test runs once.
  changed="$(changed_files 2>/dev/null | cut -f2)"
  dir="$(mktemp -d)"
  for t in webapp/tests/browser/test_*.js; do
    runs=1
    printf '%s\n' "$changed" | grep -qxF "$t" && runs=3
    for n in $(seq 1 "$runs"); do echo "$t $n $runs"; done
  done > "$dir/jobs"
  # A test that measures time itself (a tap to its frame, a redraw count in a settle window) says so with a line
  # "// check.sh: alone" and runs after the rest, with the processor to itself: beside three others on four cores
  # test_rows_panel.js counted a second redraw in two runs of three (2026-12-21).
  : > "$dir/shared"; : > "$dir/alone"
  while read -r t n runs; do
    if grep -q '^// check\.sh: alone$' "$t"; then echo "$t $n $runs" >> "$dir/alone"; else echo "$t $n $runs" >> "$dir/shared"; fi
  done < "$dir/jobs"
  # Several at a time, two for every core and eight at most (BROWSER_JOBS says otherwise; 1 runs them one after
  # another): each test starts a station and a Chrome of its own, on ports of its own, so they share nothing but the
  # processor, and a test waits far more than it computes, about 3 s of processor in 3 to 30 s. On GitHub's
  # four-core runners eight at a time passed 12 runs of 12 in about 90 s, against 340 s one at a time (2026-12-21).
  # What fails with more at once is a check a slow machine outruns, which the stress run finds first (AGENTS.md).
  # Each run's output goes to a file, printed below in the tests' order with its time.
  par="${BROWSER_JOBS:-$(( JOBS >= 4 ? 8 : JOBS * 2 ))}"
  for n in "$par shared" "1 alone"; do
    # shellcheck disable=SC2016
    xargs -P "${n% *}" -L 1 sh -c 'out="$0/$(basename "$1" .js).$2"; s=$(date +%s)
      node "$1" > "$out.log" 2>&1; echo "$? $(( $(date +%s) - s ))" > "$out.rc"' "$dir" < "$dir/${n#* }"
  done
  while read -r t n runs; do
    out="$dir/$(basename "$t" .js).$n"
    read -r rc secs < "$out.rc"
    echo "===== $t$( [ "$runs" -gt 1 ] && echo " (run $n of $runs)") ====="
    cat "$out.log"
    echo "-- ${secs} s"
    if [ "$rc" = 3 ]; then
      rm -rf "$dir"
      [ -n "${CI:-}" ] && { echo "${CI:+::error::}no Chrome on the runner"; return 1; }
      skip "no Chrome found; set CHROME to its path"
    fi
    [ "$rc" = 0 ] || failed=1
    [ "$n" = 1 ] && ran=$((ran + 1))
  done < "$dir/jobs"
  # The slowest, so a test that grows is seen: a wait the page makes by its own clock is skipped with the
  # harness's clock (webapp/tests/browser/harness.js, clock), not sat through. Printed, never a failure: a limit on
  # time would fail on a busy machine, which is what these tests must not do.
  echo "slowest: $(while read -r t n runs; do read -r rc secs < "$dir/$(basename "$t" .js).$n.rc"; echo "$secs $(basename "$t" .js)"; done < "$dir/jobs" |
    sort -rn | awk '!seen[$2]++' | head -5 | awk '{printf "%s%s %ss", (NR > 1 ? ", " : ""), $2, $1}')"
  rm -rf "$dir"
  echo "ran $ran browser tests, $par at a time"
  return "$failed"
}

check_tx_e2e() {
  need_submodule
  cmake -S tests/tx_e2e -B tests/tx_e2e/build -DCMAKE_BUILD_TYPE=Release
  cmake --build tests/tx_e2e/build -j"$JOBS"
  ctest --test-dir tests/tx_e2e/build --output-on-failure
}

# The recall harness (docs/architecture/decode.md). Truth is committed; this does not run jt9. The first run clones
# howard0su/ft8_lib at the pinned SHA for the 20m_busy WAVs.
check_decode_recall() {
  need_submodule
  python3 tools/decode_recall/report.py
  python3 tools/decode_recall/test_budget.py
  python3 tools/decode_recall/test_lookahead.py
}

# The recorders, the capture converter, the download manifest and the sidekick
# client, each against synthetic input: no radio, no audio device, no build, no packages.
check_tools() {
  python3 tools/test_build_version.py
  python3 tools/test_dev_build.py
  python3 tools/test_cut_release.py
  python3 tools/test_make_manifest.py
  python3 tools/test_qmx_record.py
  python3 tools/test_hl2_record.py
  python3 tools/test_hl2_pcap.py
  python3 tools/test_p4_console.py
  python3 tools/test_sidekick_http.py
  python3 tools/test_licences.py
  python3 test_apps/decode_bench/tools/test_run_on_device.py
}

# The sheet's on-screen-text check, and its page limit wherever Chrome is
# found. CI always prints it, and fails without Chrome.
check_getting_started() {
  need_npm
  if [ -n "${CI:-}" ]; then
    node webapp/tools/getting_started.mjs --pdf
  else
    node webapp/tools/getting_started.mjs --pdf-if-chrome
  fi
}

check_docs() {
  python3 tools/check_docs.py --base "$BASE"
}

# On a pull request, CI also passes its title and number (PR_TITLE, PR_NUMBER),
# so the subject a squash merge would write is held to the same limit.
check_commits() {
  if [ -n "${PR_TITLE:-}" ] && [ -n "${PR_NUMBER:-}" ]; then
    python3 tools/check_commits.py "$BASE..$HEAD_REV" --pr-title "$PR_TITLE" --pr-number "$PR_NUMBER"
  else
    python3 tools/check_commits.py "$BASE..$HEAD_REV"
  fi
}

# A local path in a committed dependencies.lock names a directory on the machine that
# resolved it: the component manager writes path and override_path dependencies there
# as absolute paths, so every other checkout, CI's included, fails to configure.
check_locks() {
  local bad
  bad="$(git ls-files -z '*dependencies.lock' | xargs -0 grep -n -E '^[[:space:]]+path:' || true)"
  if [ -n "$bad" ]; then
    echo "local path in a committed dependencies.lock:"
    echo "$bad"
    echo "Vendor a component under components/ in EXTRA_COMPONENT_DIRS, not as a path or"
    echo "override_path dependency (docs/architecture/main_board.md, USB host stack)."
    return 1
  fi
  echo "no local paths in $(git ls-files '*dependencies.lock' | wc -l | tr -d ' ') lock file(s)"
}

# Its build runs the web build and embeds the pack, so it needs the minifier too.
check_sidekick() {
  need_idf
  need_npm
  need_submodule
  idf.py -C sidekick build
  python3 tools/licences.py --check sidekick/build/sidekick.map sidekick/build/bootloader/bootloader.map
}

check_p4() {
  need_idf
  need_submodule
  idf.py -C poe_p4 build
  python3 tools/licences.py --check poe_p4/build/poe_p4.map poe_p4/build/bootloader/bootloader.map
}

# ---- run ------------------------------------------------------------------

preflight

mkdir -p "$LOG_DIR"
SUMMARY="" FAILED=0 UNVERIFIED="" ALLOWED=""
for name in $CHECKS; do
  case "$SELECTED" in *" $name "*) ;; *) [ "$MODE" = changed ] && SUMMARY="$SUMMARY--    $name"$'\n'; continue ;; esac
  log="$LOG_DIR/$name.log"
  echo "== $name =="
  start=$SECONDS
  set +e
  if [ "$VERBOSE" = 1 ]; then
    ( set -e; "check_$name" ) 2>&1 | tee "$log"
    status=${PIPESTATUS[0]}
  else
    ( set -e; "check_$name" ) >"$log" 2>&1
    status=$?
  fi
  set -e
  took="$((SECONDS - start)) s"
  case "$status" in
    0) line="PASS  $name ($took)" ;;
    3) why="$(sed -n 's/^SKIP: //p' "$log" | tail -1)"
       case " $ALLOW_SKIP " in
         *" $name "*) line="SKIP  $name: $why (allowed by --allow-skip)"; ALLOWED="$ALLOWED $name" ;;
         *)           line="SKIP  $name: $why"; UNVERIFIED="$UNVERIFIED $name"; FAILED=1 ;;
       esac ;;
    *) line="FAIL  $name ($took, $log)"; FAILED=1
       [ "$VERBOSE" = 1 ] || { tail -n 40 "$log"; echo; } ;;
  esac
  echo "$line"
  SUMMARY="$SUMMARY$line"$'\n'
done

echo
echo "== summary: base $(git rev-parse --short "$BASE")$( [ "$MODE" = changed ] && echo ", --changed") =="
printf '%s' "$SUMMARY"
if [ -n "$UNVERIFIED" ]; then
  echo
  echo "NOT VERIFIED:$UNVERIFIED did not run. This is a failure, not a pass."
fi
if [ -n "$ALLOWED" ]; then
  echo
  echo "NOT VERIFIED, allowed by --allow-skip:$ALLOWED. Say so wherever this result is reported."
fi
exit "$FAILED"
