# Contributing

micro-FT8 is a headless FT8 station: a [PoE-P4](docs/architecture/main_board.md) main board drives a QMX,
and an AtomS3 Lite sidekick serves the web app you operate it from. How the pieces fit:
[docs/architecture/system.md](docs/architecture/system.md).

Everyone taking part follows the [code of conduct](CODE_OF_CONDUCT.md).

It is in **beta**: releases are published for testers, anything can still change between them, and
until 1.0 nothing carries an old state forward ([AGENTS.md](AGENTS.md), **Before 1.0**). The maintainer is Jeff, KB2SLO.

## Before you start

- **A bug fix** can go straight to a pull request.
- **Anything else** — a feature, a renamed label, a changed behaviour — starts as an issue the maintainer
  has agreed to, even when a host test proves it. Agreed means it carries the `accepted` label: a row on
  the roadmap cites it. `docs/ROADMAP.md` is the plan; an idea
  that is not on it is an issue first, not a pull request.

## Setup

`ft8_lib` is a submodule, which GitHub's default clone leaves empty:

```bash
git clone --recurse-submodules git@github.com:kb2slo/micro-ft8.git
```

An existing tree: `git submodule update --init`. Then, once per clone, turn on the hook that runs
checks before every push and refuses the push when they fail: the quick ones (docs, commit messages, lock
files) on a push to a branch, since CI runs the rest before its pull request can merge, and every check the
change can affect on a push to `main`:

```bash
git config core.hooksPath .githooks
```

The checks need Python 3, Node, `make`, a C/C++
compiler, CMake and Chrome (the browser check and the getting-started sheet's PDF), and on their first run network access to GitHub: the decode recall check clones its
busy corpus ([`tools/decode_recall/README.md`](tools/decode_recall/README.md)). `tools/check.sh` refuses to run a check whose tool is missing, rather than call it a pass. The firmware needs
ESP-IDF v5.5.6, installed for both boards (`./install.sh esp32p4,esp32s3`): source its `export.sh`, then
[poe_p4/README.md](poe_p4/README.md) and [sidekick/README.md](sidekick/README.md) say how to build and
flash each board. The sidekick's image carries the web app, so its build runs the web build and needs Node
and, once per clone, the web build's packages:

```bash
npm ci --prefix webapp/tools
```

**A board's configuration is its `sdkconfig.defaults`.** The full `sdkconfig` ESP-IDF generates from it is
build output, kept in the board's `build/` and made again whenever the defaults change
(`tools/sdkconfig_in_build.cmake` says why). A setting changed with `idf.py menuconfig` therefore lasts only
until then: one worth keeping goes in `sdkconfig.defaults`, with its reason beside it.

Once per machine:

- **Serial access on Linux.** The boards' USB ports belong to the `dialout` group:
  `sudo usermod -aG dialout $USER`, then reboot. Logging out is not always enough: on a desktop whose
  terminals are started by the systemd user manager, they keep the groups it started with.
- **The sidekick's pairing token.** The first `python3 webapp/tools/install_app.py` on a machine waits
  for the sidekick's pairing button, then caches the token.

A bench board keeps whatever was last flashed or pushed to it, from any machine and any branch. Before a
field check, check what it runs ([TEST_PLAN.md](docs/TEST_PLAN.md), **Pending**).

## Checks

```bash
tools/check.sh --changed
```

runs every check your change can affect; `tools/check.sh` runs all of them, and `--list` says which
would run and why. CI runs the same script. A selected check whose tool is missing (Node for the web
checks, `idf.py` for the firmware builds) stops the run with exit 2 and names what to install; accepting
the gap takes `--allow-skip <check>`, and the result is still reported as not verified. What each check covers, and what no check can see:
[docs/TEST_PLAN.md](docs/TEST_PLAN.md).

## Commits and pull requests

- Work on a branch. One change per pull request; a feature and an unrelated fix are two.
- Every pull request targets `main`, never another branch. Work that builds on an open pull request waits for it to merge, then branches from the new `main`. CI fails any other base.
- A commit's subject is one sentence of at most 72 characters saying what changed, then a blank line
  and the why in the body. CI checks the shape.
- A squash merge makes the pull request's title the commit's subject, or its one commit's subject
  when it has just one, and adds ` (#N)`. Keep that within 72 too; CI checks it.
- A series whose commits each stand alone (one area moved per commit) may be rebase-merged instead,
  the maintainer's call. CI checks only a pull request's last commit, so each commit passes
  `tools/check.sh` on its own before it is pushed.
- The pull request template asks what the change is, how it was verified, which checks ran, the field
  checks, the doc audits, the decisions it rests on and what it hands off, each with the doc or row that
  now holds it, and the one to three places most worth a reviewer's eyes. The maintainer
  reviews and merges.
- C and C++ follow [docs/STYLE.md](docs/STYLE.md). Where a fact or a doc goes:
  [docs/README.md](docs/README.md).

## Field checks

Some things only the hardware can show: USB audio and CAT, TX timing, the sidekick link, WiFi. A change
that touches one gives its check in the pull request, as numbered steps with what each should show. If you
have a PoE-P4, a QMX and a sidekick, run it and put each step's result there, with the build it ran on. A
check that an evening's operating would not run and show (setup, a reset, an update, a fault that has to be
provoked) is also a row in **Pending** in [docs/TEST_PLAN.md](docs/TEST_PLAN.md), holding the steps still
owed. Without the hardware, start with work a host test proves: the logic in `components/`,
the web app's tested functions, the docs.

## Working with an AI agent

Most coding agents read [AGENTS.md](AGENTS.md) on their own; Claude Code reads it through `CLAUDE.md`.
It treats you as the person it works for: it designs in chat before building, asks before it commits or
pushes, says which checks it ran, and never reports a field check as passed — that result is yours.

## Licence

MIT ([LICENSE](LICENSE)). A contribution is under the same licence.
