# Maintainer

Procedures that are the maintainer's, or that an agent runs only when working for the maintainer.
The agreement every agent follows is [AGENTS.md](../../AGENTS.md).

- [roadmap.md](roadmap.md) — how the roadmap is kept: rows, epics, issues, intake, grooming, health.
- [upstream.md](upstream.md) — the upstream watches.
- [../RELEASE_PROCESS.md](../RELEASE_PROCESS.md) — how a build becomes a download.

## Session start

When the person you work for is the maintainer, once per session: `tools/roadmap_rows.sh health`
([roadmap.md](roadmap.md), **Health, not the calendar, decides when**), and the upstream watches that are due
([upstream.md](upstream.md)), the dependency watch (`python3 tools/dep_watch.py`) among them. Then list the issues and discussions awaiting a reply, by number and age ([roadmap.md](roadmap.md), **Issue and discussion triage**), once. A contributor's session runs neither.

## Protecting `main`

`main` is a protected branch on GitHub (maintainer, 2026-11-24): a pull request merges only once CI's **What
changed**, **Host tests**, **Docs and commits**, **Getting-started sheet (PDF)**, **Sidekick (ESP32-S3)** and
**PoE-P4 (ESP32-P4)** have passed, a firmware job skipped by its `if:` counting as passed. A branch need not be
up to date with `main` first, since the push run on `main` catches what a stale base breaks. Admins bypass it, so
the three kinds of change pushed straight to `main` go through ([AGENTS.md](../../AGENTS.md)), and so does a merge
with its checks red, but only by ticking the bypass, which is a decision and never a way past a red check nobody
has read (#140 was merged with its sheet check red, and `main` went red). Renaming, adding or removing one of those
jobs in `ci.yml` changes this list in the same change (`gh api -X PUT
repos/kb2slo/micro-ft8/branches/main/protection`), or every pull request waits on a check that never reports.

## Hosted services

The Worker's routes share one request quota and nothing stands in front of them, by decision ([system.md](../architecture/system.md), **Third-party services**; [release-1-0.md](../roadmap/release-1-0.md), **Decided**). **An alert on the Cloudflare account says when use nears it** (created 2026-12-07): a Billing Usage Alert on Worker requests, "micro-FT8 Worker requests over 100,000 in a billing period", emailing the maintainer. It sends mail and blocks nothing. 100,000 is one exhausted day's worth, so a single bad day trips it, and over four times the busiest month so far (22,520 requests, November 2026). It fires once a billing period, so after it does, read the Worker's analytics for the rest of that period, and raise the plan or the threshold. Not yet seen to fire: whether this alert type counts on the free plan is unconfirmed.

## Running agents

**Slices handed to Sonnet.** A fully specified slice goes to a fresh Sonnet session from a seed prompt; Sonnet builds it, reviews it itself, commits locally, and the maintainer benches it. An Opus review is for firmware, the Port A protocol, and anything that keys or retunes the radio, and only there: a fresh, short session with the diff and the build notes, reporting findings for Sonnet to fix, never fixing in a long session. An app-only slice gets no Opus review unless the bench fails and Sonnet cannot fix it. The seed prompt's self-review: cite `file:line` for every claim about firmware or the main board; say what the code does after every confirmation or message; `git grep` the citations of any epic section the slice moves into an architecture doc; `tools/check.sh --changed` passes. One slice per session, no push, and no bench check recorded that the maintainer has not reported step by step.

**Assume another agent may be in this worktree.** The maintainer sometimes runs a second Claude Code session
on the same checkout. One worktree means one index, so a concurrent `git add -A` can sweep up files another
session wrote seconds earlier and commit them under an unrelated message. Re-check `git log -1` and `git status`
immediately before committing rather than trusting state read earlier in the turn, and stage explicit paths
rather than `-A` unless staging everything is genuinely the intent. If files have already been swept into
someone else's pushed commit, say so and cross-reference that SHA; do not rewrite pushed history to reclaim
them.
