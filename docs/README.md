# docs/

Human- and tool-readable project memory. Prefer this tree over editor-specific rule files, vendor instruction stubs, or chat transcripts.

| File | Role |
|---|---|
| [../AGENTS.md](../AGENTS.md) | The working agreement: how any agent works in this repo, whoever it works for. |
| [../CONTRIBUTING.md](../CONTRIBUTING.md) | How a change gets from a branch onto `main`: setup, checks, the pull request, field checks. |
| [../CODE_OF_CONDUCT.md](../CODE_OF_CONDUCT.md) | How people treat each other here, and how to report a problem. |
| [../SECURITY.md](../SECURITY.md) | How to report a vulnerability privately, and what is in scope. |
| [ROADMAP.md](ROADMAP.md) | Plan, as an index: Now / Backlog / Blocked / Epics / Next groom. Chat and issues are intake; this file is truth. Shipped work is dropped, not archived — git history is the record. |
| `roadmap/` | One file per epic, named in plain words, holding its plan and unbuilt design, deleted when the epic is done; [ideas.md](roadmap/ideas.md), the ideas not yet scheduled; and [declined.md](roadmap/declined.md), the ideas turned down. How: [maintainer/roadmap.md](maintainer/roadmap.md). |
| [../README.md](../README.md) | Contributor landing: what it is, status, hardware, layout, build and test, contributing, acknowledgements. Operators go to the site. What it holds and when to audit it: [AGENTS.md](../AGENTS.md), **README and site stay current**. |
| [STYLE.md](STYLE.md) | Coding standard for our C/C++ (not vendored `M5*` / `ft8_lib`). |
| [TEST_PLAN.md](TEST_PLAN.md) | Ledger: what automation checks, what it cannot see, and the field checks still owed (**Pending**), with how one is asked for and closed. |
| [RELEASE_PROCESS.md](RELEASE_PROCESS.md) | How a build becomes a download: the dev channel on the mirror, versioned `v*` releases, what a version tag does **not** set, and what a rename/de-fork would break. |
| `architecture/` | How it works now, and why, one doc per area. Start at [system.md](architecture/system.md); it links the rest. Doc type: **Doc types** below. |
| `maintainer/` | What only the maintainer does: how the roadmap is kept and groomed, the upstream watches, how agents are run here. Start at [maintainer/README.md](maintainer/README.md). |

Git history is the changelog. Do not keep a narrative log in these files.

## Doc types

Each document answers one question. Put content where its question is answered.

| Question | Where | Kind |
|---|---|---|
| What next? | `ROADMAP.md` | Plan rows, in order |
| Should we, and how? (undecided) | A GitHub issue | Discussion; its outcome lands in an epic |
| What is planned for this area, and how? (decided, not built) | `docs/roadmap/<name>.md` | Epic file |
| How does this work now, and why? | `docs/architecture/<area>.md` | Architecture doc |
| What is this project, and how do I start contributing? | `README.md` | Contributor landing |
| How do I build, flash, or use this part? | That directory's `README.md` | How-to |
| What must two codebases agree on? | The code | One source of truth, plus a test holding the other side to it |
| What can an operator do with it? | `webapp/` → `micro-ft8.kalikstein.com` | Public site |
| What did we measure, and how? | `webapp/experiments/` → the site's `/experiments/` | Public site: each experiment's page and its dated runs |
| How does an operator set up a station? | `webapp/getting-started.md` (a QMX) → the site's Getting started page and the printed sheet in the box; `webapp/getting-started-hl2.md` (a Hermes-Lite 2) → its page and sheet | One source for each page and its sheet; `webapp/tools/getting_started.mjs` builds it and fails when a label it quotes leaves the UI |

**One fact, one home.** A fact lives in the doc of the component that implements it. Other docs link to it and restate at most the one sentence needed to follow the link — the trust argument for the firmware download is in `system.md`, its mechanism in `sidekick.md`.

**No prose specs.** A contract that crosses a language or repo boundary (C ↔ webapp JS, our encoder ↔ WSJT-X) gets one side as the source of truth in code and a test that holds the other side to it — not a document restating it.

**The site describes what ships, and what we measured.** Nothing unbuilt or upstream-only goes on it. Its **Experiments** section (`/experiments/`) holds bench and on-air measurements as they ran, each dated, linked to its corpus and method, and labelled an experiment, not a feature: a result there claims nothing about what the radio does until it ships. Amateur radio is for tinkerers, so anyone using the app is its audience (operator decision 2026-11-05).

**Docs point at what exists.** `tools/check_docs.py` (part of `tools/check.sh`) fails on a relative link or a repo path in `code` that no longer resolves, and on a row ID that newly dangles. A file in another repo is written as a link to it.

## Writing an architecture doc

An architecture doc has two readers. The first is a developer reading the repo who knows C++ and JavaScript but not this codebase and not amateur radio. The second is an agent about to change the area. Write for the first, and lose nothing the second needs. This shape was chosen by test (2026-12-27): `logging.md` was rewritten three ways, and three blind readers each ranked this one first, with no fact lost and no drop in an agent's answers from it.

**The opening,** in this order, with no function or file name before the flow paragraph:

1. One paragraph: what the area does for the station and its operator, and what the doc covers.
2. At most three ideas that organise the area, a bold phrase and a sentence or two each.
3. **Terms:** a bulleted list, one sentence each, of every term a newcomer would not know, linked to the doc that owns it. Terms every doc shares are defined in full in [system.md](architecture/system.md), **Terms**.
4. One paragraph telling the flow end to end, then a mermaid diagram of it if it has more than three parts.

The opening is sized to its doc. It stays under about 700 words before the diagram, and its Terms are the ones the whole doc uses: a term only one section uses is defined in that section. A doc under about 3,000 words gets a shorter one, about 400 words: the paragraph, at most six Terms, and the flow, with the ideas and the diagram only where the flow paragraph does not already say them.

**Each section:**

- Opens with a sentence or two on what it covers and why it matters, and names its one main function or type there, so a reader can search from the page.
- Explains in prose, nearly free of identifiers: what happens, in what order, why, and where the limits are.
- Is cut into subsections short enough to find again.
- Ends with an **In the code** table of `What` and `Where`: one row per behaviour, the function or constant, then its file. No line numbers. Fewer than three rows go in a parenthesis at the end of the paragraph instead.

**Paragraphs explain, lists enumerate, tables compare.** A bullet is one to three sentences. Measurements go in a **Measured** block at the end of the section they support, with the date, the tool and the hardware. What is decided but not built goes at the end of its section, under its **not yet built** label ([AGENTS.md](../AGENTS.md), **Architecture docs match the code too**). **Why not** keeps every approach turned down, and the reason.

**Sentences:** whole, subject first, one idea each, present tense. At most one parenthesis in a sentence. A fact is stated once, at its home. A reason sits beside what it justifies. A decision keeps its date and whose it was, at the end of its sentence. A roadmap row is named by what it is, then linked.

**A number the code sets is not restated.** Nothing checks a doc's numbers against the build, so a size, a count or a timeout copied from a constant goes wrong silently when the constant changes. Name the constant and say what it bounds; give a rounded magnitude where a reader needs the scale. Three kinds of number do belong in a doc, each exact: a measurement, with its date; a decision, such as a budget, with its date and reason; and a figure the reasoning turns on, beside that reasoning.

**Appending is how these docs decay.** A change adds its fact where a reader would look for it, in the section's prose and its table, and never as one more parenthesis on an existing sentence. It writes what the code does today, not what changed: no "now", "still", "as before" or "no longer".

**A heading other files cite is kept word for word.** Docs and code comments cite a section as a link to its file and the section's name in bold. Before renaming a heading, search for its name and change every citation in the same commit.

## The app's name

**micro-FT8**: a lowercase m, the mode in capitals, as the wordmark is, at the start of a sentence too. FT8 is a mode's name and is written in capitals everywhere it is used; the lowercase m makes it a name of its own (maintainer, 2026-11-23). **micro-ft8** is the slug, where the name is an address or an identifier: the domain, `micro-ft8.local`, the repo, a directory, the Worker. `MicroFT8` is a code identifier (`MicroFT8Pairing`, `X-MicroFT8-Token`), not the name.

What the station says to others names it from one constant in each language that sends it: `MICROFT8_APP_NAME` (`components/porta_proto/include/app_name.h`, both boards: the mDNS instance name, the default QSO comment, the boot lines), `APP_NAME` in `webapp/worker.js` (what the Worker sends: QRZ's User-Agent) and `APP_NAME` in `webapp/app/app_name.js` (what the app says and sends: its on-screen strings and the client id it gives PSKReporter's MQTT feed, for every page that loads it). Pages' `<title>`s, the wordmark and prose write it out. `tools/check_docs.py` fails on any other spelling in a text file of ours.
