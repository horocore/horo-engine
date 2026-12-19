# Scripts

Exactly three implementation files own repository tooling: `dev.py` (build/setup, cache, CI, release and PR),
`analyze.py` (quality, owned Sonar sessions, secrets, Codacy and coverage), and
`project.py` (Android, extensions and deterministic code generation). Use each file's `--help`; commands take explicit subcommands. The SDK installs standalone `bin/project.py`.

Developer and reusable tooling scripts belong here. GitHub workflow helpers belong
under `.github/scripts/`; shared action setup belongs under `.github/actions/`.
Legacy scripts are under `deprecated/scripts/` until migrated.

For [headless XR qualification](../docs/guides/xr-foundation-qualification.md),
`dev.py qualify-xr-foundation` and `dev.py qualify-xr-input` compare the respective
CTest discovery manifests with the executed JUnit cases.

Device and artifact qualification use separate evidence validators.
`qualify_console_artifact.py` verifies console artifacts.
`qualify_xr_device.py` checks XR smoke records against a declared device tuple.
`qualify_xr_release.py` checks the release capability matrix against its declared evidence.

## Pull request annotations

`dev.py pr-annotations` checks a PR against its development issue. It validates the
milestone, a GitHub closing reference, labels, projects, and assignee. It finds
the issue from the PR's closing references/body/title, or searches for the Jira
key in the head branch. Use `--issue` when that lookup is ambiguous. If the
issue has no assignee, the PR author is the default assignee. Use `--project` to
also require a project on the PR. Set `GH_TOKEN` or `GITHUB_TOKEN`, or authenticate
the `gh` CLI for `github.com`; project edits need the `project` token scope.
API requests use fixed-host HTTPS and JSON payloads. The CLI is used only to
read credentials with fixed arguments, never to execute PR-supplied values.
Repository names must be ASCII `OWNER/REPO` identifiers. Requests and credential
lookup have a 30-second timeout; responses and pagination are bounded.

```bash
python3 scripts/dev.py pr-annotations 3067              # read-only check
python3 scripts/dev.py pr-annotations 3079 --project 1 --fix
python3 scripts/dev.py pr-annotations --all --project 1 --state all
python3 scripts/dev.py pr-annotations --all --project 1 --state all --fix
```

The `--all` run paginates through every PR, including historical merged PRs,
using up to eight parallel workers by default (`--workers N` adjusts this).
Use `--state open`, `closed`, or `merged` to narrow it, or `--limit N` to cap
the run. A missing issue milestone is reported but never cleared from a PR.
Existing PR-only labels and projects are preserved. `--fix` creates a manual
Development link through GitHub's GraphQL API, which also works for stacked PRs
targeting a non-default branch. Any unresolved issue link or API failure exits
nonzero.

## Local editor runner

Run the editor with local diagnostics:

```bash
python3 scripts/dev.py run editor
python3 scripts/dev.py run editor -- --project /path/to/project
```

Engine logs, metrics and profiler data use local storage. The runner does not
configure external telemetry exporters or probe collectors/dashboard services.
`.env.local` remains available for optional developer tools such as Sonar token
resolution; launching the editor does not require it.

## Focused local tests

Reuse an existing CMake build directory configured for this checkout with
`BUILD_TESTING=ON`. Repeat `--target` to rebuild multiple test targets, then
select their CTest cases with `-R`.

```bash
python3 scripts/dev.py test -B build/windows-msvc -j 4 --target HoroMcpEditorTestTests --target HoroEditorAgentTurnTests -R '^(HoroMcpEditorTestTests|HoroEditorAgentTurnTests)::'
```

The command keeps the cached configuration and lets CMake regenerate when
its inputs change. CTest fails if the filter matches zero tests.

## Local quality preflight

Run Sonar IDE, CLI secrets and Codacy against one worktree change selection:

```bash
python3 scripts/analyze.py check --base origin/main
python3 scripts/analyze.py check --dirty
python3 scripts/analyze.py doctor
python3 scripts/analyze.py stop
```

Use `--worktree` for another checkout and the actual PR target for stacked
branches. Exit 1 means findings; exit 2 means incomplete or stale analysis.
Reports and managed profiles live outside the source tree. See the
[local-analysis guide](../docs/guides/sonarqube-mcp-local-analysis.md) for setup,
compiler context, advisory metrics, measured timings and CI limitations.

## Sonar line coverage collection

The Sonar workflow calls `.github/scripts/collect_sonar_coverage.sh`, which uses
pinned fastcov 1.17 with GCC/gcov 13.3.0. It collects all existing `build/sonar` inputs,
including unexecuted units with `--process-gcno`; test and source filters are
unchanged. Collection failure fails the job. `analyze.py coverage-convert` merges
counters across tests and template instantiations and emits generic Sonar line coverage. It excludes only
zero-hit comments, standalone braces and `else`, matching the former gcovr
noncode heuristic. Real uncovered code remains in the report. Paths must resolve
inside the repository, counters must be nonnegative integers, and source line
numbers must exist. The seven-day artifact retains the XML and raw JSON reports.

On PR #3260, run 37140325812 (Ubuntu 24.04, GCC 13.3.0), gcovr 8.6 took
309 seconds and fastcov collection plus conversion took 36 seconds. Installation
was excluded; gcovr ran first. This is one ordered trial, rather than an isolated
benchmark. The normalized fastcov report retains every gcovr line, adds 218
lines and changes one covered flag. A local forced-text-parser template fixture
reproduces gcovr dropping executed lambda lines, consistent with GCC 13 using
gcovr's text parser; it does not prove the exact engine discrepancy from raw
GCC 13 counters. Collector adoption changes these line accounting details.
Branch and function coverage parity is not claimed.

`analyze.py coverage-compare` remains an offline audit utility for the original
experiment artifacts. It compares source/line identities and any-instance-covered
flags, with complete differences in JSON and a printed Markdown summary.

## CI runner grouping and closed PR cleanup

See [the CI layout](../.github/README.md) for workflow stages and build profiles.
`ci.yml` uses four runner jobs: tooling and one native job per platform. Native
Debug includes audio Debug; the same runner builds the smaller audio Release
group. Windows ABI, MCP, save, input and foundation checks share one headless
Debug build. Test groups are owned by CMake, and CTest retains case names in
JUnit artifacts. Hosted timings remain the performance acceptance evidence.

`cancel-closed-pr.yml` runs on `pull_request: closed` for same-repository PRs.
Only the cleanup job receives `actions: write`. It uses the event payload and
the GitHub API without checking out source or downloading artifacts. Fork PRs
skip cleanup because their tokens cannot cancel runs. The job excludes itself,
completed runs, runs created after closure and all push events. It matches the
PR number when available, otherwise the exact repository, branch and head SHA.
The helper becomes active after landing on the base branch and may itself queue
while runner capacity is exhausted; it does not instantly release slots at merge.
