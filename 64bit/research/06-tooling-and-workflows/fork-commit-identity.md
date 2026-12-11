# The fork's commit identity guard (D329, ticket 5288)

Ticket 5288, 2026-12-06, account B. Tool `tools/fork/fork_identity.py`, tests `tools/fork/tests/test_fork_identity.py`,
evidence `server/evidence/5288/`. Commands: runbook section 6.4a.

## 1. The problem [C]

D329 (the owner, 2026-11-29): every new commit in the VP64 fork (and anything sent upstream) carries the public handle
identity (`HANDLE_NAME` / `HANDLE_EMAIL` in `tools/fork/fork_identity.py`; also in `C:/c5-64bit-work/keep/fork-author.txt`);
older public commits under the owner's name stay. A git clone takes its commit identity from the global git
configuration unless its own configuration or the environment says otherwise, and the workstation's global identity is
the owner's private one (real name and private e-mail). So every fork clone a worker makes commits privately unless it
sets the identity by hand. Found by the MC on 2026-12-06 (desk 0136 #34326): test build 2's tag commit `a5004b7e0`
(2026-12-05) and the P5/P6 package and wip commits `d627ef1f6`, `8c7dbbf06`, `2d94a6013`, `7961ff4b6`, `8d0e3f956`
(2026-12-06) reached the fork's remote branches that way. They are not rewritten (D329: no rewrite of pushed commits).

## 2. The guard [L] on temporary clones, 2026-12-06

- `fork_identity.py set <clone>` writes `user.name`/`user.email` into the clone's own configuration (git worktrees of
  the clone share it), copies the checker into the clone's hooks folder (`vp64_fork_identity.py`, plus
  `vp64_fork_identity.json` with the canonical clone's path) and writes a `pre-push` hook that runs it with the Python
  that ran `set` (absolute path). The hook therefore does not depend on any worktree of this repository; a Python
  that disappears makes the hook fail, and a failing hook refuses the push (fail closed). `set` refuses this
  repository itself (exit 2), a non-repository (3) and a clone with another pre-push hook (4, file untouched).
- The hook, for each pushed ref: the commits reachable from the pushed commit and not from the pushed-to remote's
  refs (`--remotes=<name>`), not from the remote's old value, and not from the refs of any remote whose URL is on
  github.com. The last rule lets public history pass (upstream's and the fork's commits already published, including
  the owner's older ones, D329); a `--shared` clone's `origin` (a local path) is not public, so what it holds is checked
  (stale remote-tracking refs make more commits "new": fetch first). Refused: any such commit whose author or
  committer has the owner's private e-mail (case-insensitive) or real name (case-insensitive), and a pushed annotated
  tag whose tagger has. Outside authors keep their names (D346): their author field is never the owner's identity, so
  an outside author's commit passes once its committer is the handle (`git commit --amend --no-edit` in a set clone
  makes it so and keeps the author). Deletions pass.
- `status <clone>` (read only): the identity a commit would get (handle / PRIVATE, value not shown / other), the
  clone's own setting, the hook (current / missing / foreign / outdated / broken), the remotes (public or not) and the
  local branch commits not on any remote that carry the private identity. Exit 0 only when all are right.
- `check <clone> [--remote R] [<rev>...]`: the same test by hand, for a push made some other way.
- The private identity is read at run time only, never written to a file, a log, a message or the output (refusals
  say "the owner's private identity"): from `VP64_PRIVATE_EMAIL` / `VP64_PRIVATE_NAME` (';' separates several), the
  global git configuration, and the canonical clone of this repository (the main checkout; `VP64_CANONICAL_CLONE`
  overrides, empty for none). Values equal to the handle are ignored. No private e-mail known: refused (exit 5) unless
  `VP64_PRIVATE_EMAIL=none`.
- Not covered: `git push --no-verify` skips every hook (never use it on a fork clone); a commit made with the
  identity in environment variables (`GIT_COMMITTER_EMAIL` ...) is not prevented, only refused at the push.

Tests (hermetic: a bare repository as the fork, a placeholder private identity in a temporary `GIT_CONFIG_GLOBAL`):
22, written first and run before the tool existed (21 failed, 1 passed by accident: python's own exit 2 for a missing
script equals the expected code; `server/evidence/5288/tests-failing-first.txt`), then all 22 pass in about 50 s
(`tests-pass.txt`). They cover the refused-then-allowed pair, the handle on new commits, outside authors with and
without a private committer, the name alone, the e-mail in another case, a private tagger, new branches, deletion,
public upstream history, a local-path remote, fail-closed, the identity from the environment and from the canonical
clone, `check`, `status`'s count, the three `set` refusals and a worktree of a set clone.

Live check against the workstation's real global identity, 2026-12-06 22:5x EST [L]: `bash
server/evidence/5288/live_check.sh` (a throwaway bare repository and clone under `C:/c5-64bit-work/5288/live`, no
fork, no network, seconds): `check` refuses the commit that inherited the global identity (all four fields flagged),
the hook refuses its push, the push passes after `--amend --reset-author`, `status` is clean, and none of the five
outputs contains the private name or e-mail (`leakcheck.py`, whose positive control on a file holding the e-mail
reported 1 of 1). Output: `server/evidence/5288/live_check-2026-12-06.txt`.

## 3. Which tools make fork clones [C], 2026-12-06 search

`git clone` in `tools/`, `perf/`, `server/*.py`, `docs/briefs` (evidence scripts aside): only
`tools/export/package.py` `make_clone` makes a fork clone, and it sets the push URL of every remote to an unusable
value and makes its commits with an explicit no-reply identity (`--author-file`), so it needs no hook. `perf/speedkit`
(`kitbuild.py`, `defineoff.py`, `build_as_pin.py`) and `tools/x64-dll` take a given clone and only read it (`rev-parse`,
`archive`). Every other fork clone is made by hand from the runbook's recipes (the `--shared` clones of D293 and of
release takes, and the clones of the P5/P6 speed packages): the runbook's two code blocks now run `set` right after the
clone, its section 0 names the trap, and section 6.4a holds the commands. Evidence scripts that commit in a fork
(`server/evidence/51xx/fork_branch.sh`, `perf/evidence/0964/scripts/fork_commit.sh`) already export the
`fork-author.txt` identity as `GIT_AUTHOR_*`/`GIT_COMMITTER_*`.

## 4. The clones on the workstation, 2026-12-06 22:45 EST [L]

`python -I -X utf8 server/evidence/5288/list_clones.py` (read only, about 1 min over `C:`, `D:`, `F:/c5-64bit-work`,
3 levels): 38 fork clones (`server/evidence/5288/clones-2026-12-06.tsv`); none has the hook; 34 have no identity of
their own (they inherit the private one), 4 have the handle set by hand (5286, 5322, 5325, 5327). 22 have a github.com
`origin`, so a push from them goes straight to the fork. Ticket 5288 changed none of them (MC-B's order: hooks only in
clones the project makes from now on; this list is for the MC). The owner's own clone (`Documents/GitHub`) is not
the project's and was not touched.

## 5. COMMON rule 33 (added by the MC 2026-12-06; was the proposed rule)

"**Fork clones commit as the handle (D329, ticket 5288).** Right after any `git clone` of the Community-Patch-DLL fork,
before the first commit in it, run `python -I -X utf8 tools/fork/fork_identity.py set <clone>`: it gives the clone the
public handle identity and a pre-push check that refuses a new commit or tag carrying the owner's private identity.
Never push a fork clone with `--no-verify`, never write the owner's private e-mail or real name into a file, a message
or a log, and never rewrite a commit already pushed. Runbook 6.4a."

## 6. Trap met on the way [L], 2026-12-06

`grep -i -F` (one or several patterns) aborts with a core dump in this machine's Git for Windows grep (exit 134), so a
`grep -c` count assigned to a variable comes back empty instead of a number. The privacy scan of this ticket is a
Python script (`server/evidence/5288/privacy_scan.py <git diff args>`: counts added lines naming the global identity
or a user-profile path, prints counts only). The runbook already noted the `grep -F -f` crash (6.4).
