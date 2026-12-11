# The AI footer on GitHub posts under <handle> (D388, ticket 5355)

`<handle>` stands for the owner's GitHub account name throughout this file (it is spelled out in `tools/github/footer.py`; exported notes never name it).

Written 2026-12-07 by impl-5355. Rule: decision D388 (the owner, 2026-12-07 15:5x, wording corrected 16:0x) and
COMMON rule 34. Tool: `tools/github/footer.py` (runbook 6.4b). Everything below was measured on 2026-12-07 between
16:25 and 16:55 EST with `gh` 2.103.3 logged in as <handle>.

## 1. The rule in one place

Every text an AI posts on GitHub under <handle> (comment, issue or PR body, review, review comment; any repository)
ends, after one blank line, with exactly one of these lines (parentheses, no italics, no `@`):

| Who posts | Line |
|---|---|
| The MC, on a VP64-related item (fork items, our own repositories, upstream items about VP64) | `(Reply written by the project's AI coordinator on <handle>'s behalf.)` |
| Any other agent or session (MC subagents, side sessions, account B, the fork watcher), or the MC on an item not about VP64 | `(Written on behalf of <handle> by an AI assistant.)` |

Not covered: the owner's own posts, texts an agent drafted that the owner posted, commit messages, release descriptions.
"Not about VP64" was read in 5355 as: an upstream report or fix of stock VP behaviour (even when a VP64 player found
it), a general upstream tool PR. The fork watcher's `upstream-seen.json` verdicts (`vp64`, `talk64`, `own`, `not`) help
decide; `own` items are not VP64 items by that alone. `[I]`: the owner may still correct this reading.

## 2. The tool

`python -I -X utf8 tools/github/footer.py`:
- `text FILE --who mc|agent` prints the draft with the line appended (unchanged if it already ends with either line).
- `check URL...` reads posted texts (read only) and prints `CONFORMS-MC`, `CONFORMS-AGENT` or `MISSING`; exit 0/1/2.
- `inventory --out FILE [--since DATE]` lists every text by <handle> with its footer state (read only; bodies included,
  so keep the file out of git).
- `edit URL --who mc|agent --originals DIR --log FILE [--dry-run]` keeps the post's JSON in DIR, then writes the body
  back with the line, then logs. Refuses a post by another login (exit 2), exits 3 on any GitHub refusal (stop there).

Append rule `[C]` (unit tests, 19): the body's bytes stay as they are; only newlines are added so exactly one blank line
precedes the footer, in the body's own newline style (`\r\n` bodies keep `\r\n`), and a body that ended with a newline
still does. The line goes after a "Generated with Claude Code" line, so it is the last line. An older free-form AI
signature among the last two non-blank lines (for example `(Filed by <handle>'s AI coordinator on <handle>'s
behalf.)`, `(PR written by the project's AI coordinator ...)`, `(Written by an AI assistant on <handle>'s behalf.)`)
is removed with its blank line, per D388 point 3 ("replaced by the footer, not doubled"); the D388 coordinator line
itself is never touched. URLs understood: `.../issues/N`, `.../pull/N` (body, written through `issues/N`),
`#issuecomment-ID`, `#discussion_rID`, `#pullrequestreview-ID` (PUT).

## 3. The inventory (2026-12-07 16:3x EST) `[L]`

Method: GraphQL `user(login:"<handle>")` connections `issueComments` (275, every issue and PR conversation comment the
account ever wrote), `issues` (20), `pullRequests` (182), and `contributionsCollection(from:2026-11-01)
.pullRequestReviewContributions` (0 reviews); `repositoryDiscussions` and `repositoryDiscussionComments` (0 and 0).
Cross-checks: REST `repos/<r>/pulls/comments?since=2026-11-01` on the fork, upstream, this repository, civ5-headless and
the toolkit: 0 review comments by <handle>; fork commit comments: 0. The search API (`involves:<handle>`, 283 items)
names the same 12 public repositories; this repository (private) has no issues.

477 texts in 13 repositories. Classes:

| Class | Count | Where | Action |
|---|---|---|---|
| SIGNED-MC (coordinator line already) | 220 | fork 214, upstream 6 | none |
| OWNER-PRE-PROJECT (created before the project's first commit, 2026-11-10) | 228 | upstream 93, ELM-Electronic-League-Manager 111, nine other repositories 24 | none |
| OWNER (records show the owner's text) | 2 | upstream 1, fork 1 | none |
| UNKNOWN (no evidence either way) | 11 | upstream 9, fork 2 | none; listed in section 5 |
| AGENT-MC on a VP64 item | 4 | fork | coordinator line added |
| AGENT-MC not about VP64 | 7 | upstream | AI-assistant line added |
| AGENT-OTHER | 5 | fork 3, upstream 2 | AI-assistant line added |

After the edits: 236 texts carry a footer (220 + 16). The three posts the MC signed by hand on 2026-12-07 16:1x-16:2x
(upstream #13776 issuecomment-7494783138, fork #66 issuecomment-7494817838 and -7496454965) are among the 220.

## 4. The 16 edits and their evidence (applied 2026-12-07 16:5x EST, 4 s apart, no refusal) `[L]`

Evidence is the `gh` write call in a session transcript (account A's project folder, its worktree folders, and account
B's), whose result names the post's id or URL, plus repository records where they exist. Upstream results printed
`LoneGazebo/Community-Patch-DLL` before the move (D378): normalise before matching.

| Post | Class, line | Evidence |
|---|---|---|
| fork #65 issuecomment-7491622963 | AGENT-MC, coordinator | MC session 62f67faf, 2026-12-07T18:13:50Z `gh issue comment`; `docs/mc-log/2026-12-07.md` |
| fork PR #1, #2, #3 bodies | AGENT-MC, coordinator | MC session 62f67faf, 2026-11-10T17:06Z, 17:08Z, 21:15Z `gh pr create` |
| upstream issues #13571, #13572 | AGENT-MC not VP64, AI assistant | MC session, 2026-11-13T17:21Z `gh issue create` (stock bugs) |
| upstream PRs #13573, #13574 | AGENT-MC not VP64, AI assistant | MC session, 2026-11-13T18:00Z `gh pr create` (stock fixes) |
| upstream issue #13718 | AGENT-MC not VP64, AI assistant, old signature replaced | MC session, 2026-11-30T02:26Z; watcher cache "filed by the MC" (VP's Religion Overview) |
| upstream PR #13727 | AGENT-MC not VP64, AI assistant, old signature replaced | MC session, 2026-11-30T07:09Z `gh pr create` (build-file script) |
| upstream issue #13773 | AGENT-MC not VP64, AI assistant, old signature replaced | MC session, 2026-12-04T01:29Z; watcher cache "filed by the MC" (VP's farm_types.xml) |
| upstream #13500 issuecomment-6788568190 | AGENT-OTHER | side session 619ba1fe (0081), 2026-11-11T06:12Z; `research/sources/0081-upstream/0081-outcome.md` |
| fork PR #3 issuecomment-6788787659 | AGENT-OTHER | side session 0081, 06:26Z post and PATCH; same outcome file |
| fork PR #4 body | AGENT-OTHER | side session 0081, 06:26Z `gh pr create` and edit |
| fork PR #5 body | AGENT-OTHER | MC subagent a933bd34, 2026-11-11T11:49Z `gh pr create` |
| upstream PR #13614 body | AGENT-OTHER | side session 2ed29bd1, 2026-11-21T01:29Z `gh pr create --draft` |

Before each edit the post's GraphQL `lastEditedAt`/`userContentEdits` were read: none of the 16 had been edited by
anyone after the agent's own writes. Every edited body was re-read: it equals `with_footer(original)` byte for byte.
Originals and the edit log are kept out of git under the ticket's work folder (`5355/originals/`, `5355/edit-log.jsonl`).

## 5. Left alone, for the owner (URLs only)

OWNER, with the record:
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708 (body drafted by an agent, PR opened by the owner:
  `docs/mc-log/2026-11-29.md`; D388 point 4)
- fork #16 issuecomment-7267813889 (the MC posted it 2026-11-30
  03:21Z; the whole text was replaced 03:54Z, no agent write call: the owner's text now)

UNKNOWN (no agent write call in any transcript of accounts A or B, no repository record):
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13574#issuecomment-6889341335
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13614#issuecomment-7056871817
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708#issuecomment-7260395319
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708#issuecomment-7265495099
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708#issuecomment-7284665846
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708#issuecomment-7296975756
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13708#issuecomment-7323597783
- https://github.com/VoxPopuliTeam/Vox-Populi/issues/13718#issuecomment-7270190984
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13748#issuecomment-7336815135
- fork #44 issuecomment-7395367961
- fork #47 issuecomment-7419671299

Before the project, carrying a "Generated with Claude Code" line (an AI of the owner's earlier work, outside this
project's transcripts; not edited):
- https://github.com/ruskyandrei/civ5-headless/pull/1 and https://github.com/ruskyandrei/civ5-headless/pull/2 (2026-10-28)
- https://github.com/VoxPopuliTeam/Vox-Populi/pull/13552 (2026-11-08)

## 6. The fork watcher's ledger

`check.py` (in the fork watcher's ops folder, out of git; backup `check.py.bak-2026-12-07-5355`, SHA-256 of the old
file `ce850df6...a889c`) now keeps in `replies.json` every comment by <handle> that carries the coordinator line (as
before) or ends with the AI-assistant line (`AGENT_FOOTER`, new). Nothing else changed: the `[MC reply]` tag in its
printout still marks only coordinator posts. One run 2026-12-07 16:49 EST (`--write --scan VoxPopuliTeam/Vox-Populi#13500`):
`replies.json` 222 -> 225 (3 new: fork #65 with the coordinator line, upstream #13500 and fork PR #3 comments with the
AI-assistant line; 2 AI-assistant comments in all). The same run wrote 3 AUTO entries to `upstream-seen.json`, which
is that script's normal `--write` behaviour. Issue and PR bodies are not in the ledger (it reads comments only).

## 7. Traps

- A post the MC wrote can be the owner's now: the owner edits posts in place (fork #16 above). Check `lastEditedAt`
  against the agents' write calls before editing.
- A body drafted by an agent is not an agent's post when the owner opened it (upstream #13708).
- The `gh` write call's input rarely names the comment id; the id is in the call's result. Match on results.
- GraphQL `user.issueComments` is the complete list; the search API caps at 1000 and skips private repositories.
