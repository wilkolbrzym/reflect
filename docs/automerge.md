# Automerge controller

`main` accepts changes only through pull requests whose required checks pass on
the exact head commit. `.github/workflows/automerge.yml` runs
`scripts/ci/automerge.py` to reconcile pull requests labeled `merge when green`
and merge at most one eligible pull request per invocation. The controller is
stateless, deterministic, and fail-closed: every action is derived from fresh
GitHub API state, and any missing, stale, pending, failed, cancelled, or
unexpected evidence blocks the merge.

## Eligibility

A pull request is considered for automerge only when all of these conditions
hold:

- it is open, targets `main`, and is not a draft;
- it carries `merge when green` and does not carry `do not merge`;
- it carries at least one `type:*` and one `area:*` label;
- its merge policy is squash: no `merge: rebase` or `merge: merge commit`
  label, no conflicting `merge:*` labels, and no unsupported `merge:*` label;
- conflict preflight reports `mergeable == MERGEABLE` and a merge state that is
  not `DIRTY` or `CONFLICTING`;
- GitHub reports `mergeStateStatus == CLEAN`;
- the pull request branch is current with the resolved `main` SHA
  (`compare.merge_base...head` reports `behind_by == 0` and status `ahead` or
  `identical`);
- every required check context listed in `.github/ci_manifest.json` under
  `automerge.required_checks` has its latest check run completed with
  conclusion `success` on the exact head SHA; the `CI gate` check run must
  belong to GitHub Actions app `15368`;
- the latest `ci.yml` workflow run for the pull request head and pull request
  number is completed with conclusion `success`, and its `CI gate` job is
  completed with conclusion `success`.

The `CI gate` check is the fail-closed aggregate defined by
`scripts/ci/ci_gate.py`. It validates the trusted manifest, executed test
selection, coverage (all changed paths and labels), adaptive budgets, job
results, mandatory labels, policy labels, external requirements, exact head,
and superseded runs. Automerge does not replace or weaken those checks: it
requires the gate to have completed successfully on the exact head commit.

Documentation-only pull requests use the same gate. The selector may schedule
zero build minutes for a docs-only plan, but the `CI gate` job must still run
and succeed on the exact head. There is no docs-only bypass.

## Queue ordering and serialization

Open pull requests with `merge when green` are ordered oldest first by
`created_at`, with the pull request number as the deterministic tie-breaker.
The order does not depend on API ordering or `updated_at`, so repeated runs
produce the same queue.

For each candidate the controller records a state and reasons:

- `blocked`: static policy failure, conflict, failed checks, or a merge state
  other than `CLEAN` (for example `BLOCKED`, `UNSTABLE`, or `HAS_HOOKS`);
- `waiting`: checks are missing or pending, the merge state is `UNKNOWN`, or
  the branch is behind `main`;
- `updated`: the candidate branch was updated with `main` and must complete a
  fresh CI gate on the new head;
- `merged`: the squash merge completed and branch deletion succeeded or was
  skipped for a fork;
- `queued`: the candidate is behind an earlier waiting, updated, or merged
  candidate in the same run;
- `would-merge` and `would-update`: dry-run classifications.

The controller performs at most one branch update or one merge per invocation
(`automerge.max_merges_per_run` is fixed at `1`). Blocked candidates are skipped
and surfaced; the first non-blocked candidate decides the run. A waiting
candidate stops the queue so later candidates do not merge and invalidate its
checks. After an update or merge, remaining non-blocked candidates are marked
`queued`.

The workflow uses a single `automerge` concurrency group with
`cancel-in-progress: false`, which serializes runs. The merge API call pins the
exact head SHA (`sha`) and uses `merge_method: squash`; GitHub rejects the
merge with HTTP 409 if the head changed. The controller never uses admin
bypass, force merge, or an unpinned head.

## Keeping branches current

A candidate that is behind `main` is never merged. When it reaches the front
of the queue without a conflict, the controller requests a branch update using
the update-branch API with `expected_head_sha` pinned to the observed head.
The current invocation ends after accepting the update and does not merge. The
next invocation resolves the new head SHA, requires current base state and
conflict preflight again, and requires the complete required CI gate to finish
successfully on that exact new head before merging. If the update conflicts or
the head changes during the update, the candidate is blocked or retried with
backoff; stale evidence is discarded.

Updating only the front of the queue minimizes invalidated CI runs and avoids
starting branch CI for candidates that would be invalidated again by an earlier
merge.

Branch updates use a dedicated credential. The controller creates a separate
GitHub API client authenticated with the `AUTOMERGE_UPDATE_TOKEN` repository
secret (or `--update-token` for explicit local runs) and uses that client only
for the `update-branch` call. The update commit is authored by the collaborator
account, so GitHub starts the pull request workflow normally instead of
creating a bot-actor run that ends in `action_required`. All reads, check and
workflow verification, squash merges, and branch deletions continue to use
`GITHUB_TOKEN` (`github.token`); normal merges therefore remain bot-token
operations and do not start duplicate push-triggered CI runs.

If a branch update is required and `AUTOMERGE_UPDATE_TOKEN` is unset or empty,
the controller fails closed with a `config:missing:update-token` error before
calling the update API and never falls back to `GITHUB_TOKEN`. Dry-run
classification reports `would-update` without requiring the update credential.
Neither token is written to the JSON result, step summary, annotations, or
errors.

## Retry and backoff

Transient API failures (network errors, timeouts, HTTP 429 and 5xx, and rate
limit 403 responses) and stale-head or moved-main races are retried at most
`automerge.retry.max_attempts` times per invocation. The delay starts at
`automerge.retry.backoff_seconds` and doubles after each failed attempt, capped
at `automerge.retry.max_backoff_seconds`. Each retry re-fetches the current
`main`, pull request, merge state, compare status, check runs, workflow runs,
and gate job, so a retry can never merge a stale head or base. Retry exhaustion
fails the workflow with an error result and does not merge or delete branches.
Scheduled runs every `automerge.schedule_minutes` minutes and `workflow_run`
completion events provide the next reconciliation opportunity after backoff.

## Workflow and permissions

`.github/workflows/automerge.yml` runs only from trusted default-branch
context:

- `workflow_run` for the `CI` workflow with `types: [completed]`;
- a scheduled tick matching `automerge.schedule_minutes`;
- manual `workflow_dispatch`, optionally with `dry_run=true`.

Every trigger checks out `main` with `persist-credentials: false` and never
checks out or executes pull request code. There is no `pull_request_target`
trigger. The workflow uses the standard free `ubuntu-latest` GitHub-hosted
runner and least-privilege permissions: `contents: write` for squash merge,
branch update, and branch deletion; `pull-requests: write` for pull request
mutations; and read-only `actions`, `checks`, and `statuses` for verification.

The reconciliation step maps two credentials explicitly:

- `GITHUB_TOKEN: ${{ github.token }}` for reads, check and workflow
  verification, squash merges, and branch deletion;
- `AUTOMERGE_UPDATE_TOKEN: ${{ secrets.AUTOMERGE_UPDATE_TOKEN }}` for
  `update-branch` only.

The repository secret must hold a collaborator token permitted to update pull
request branches (write access to repository contents and pull requests). It
is passed only to the separate update client and is never used for merges or
deletions.

## Configuration

The contract lives in `.github/ci_manifest.json` under `automerge`:

```json
{
  "workflow": "automerge.yml",
  "trigger_workflow": "CI",
  "branch": "main",
  "required_label": "merge when green",
  "hold_label": "do not merge",
  "required_checks": ["CI gate"],
  "merge_method": "squash",
  "delete_branch": true,
  "max_merges_per_run": 1,
  "update_branch": true,
  "update_token_env": "AUTOMERGE_UPDATE_TOKEN",
  "schedule_minutes": 15,
  "retry": {
    "max_attempts": 3,
    "backoff_seconds": 30,
    "max_backoff_seconds": 300
  }
}
```

`ci_gate.py` validates this contract, and `conformance_check.py` checks label
and merge-policy parity with `select_tests.py` plus workflow wiring, runner
labels, triggers, permissions, schedule, and serialization. Changes under
`scripts/ci/`, `.github/workflows/`, or `.github/ci_manifest.json` select the
full CI suite as before.

## Operating and failure recovery

The controller prints a JSON result, writes a Markdown summary to the workflow
step summary, and emits workflow annotations for merged, updated, waiting, and
blocked pull requests. Each queue entry lists its state and deterministic
reasons.

- **Conflict or dirty branch**: resolve the conflict with `main` and push.
  The controller never attempts to repair conflicts or merge a dirty branch.
- **Failed, cancelled, skipped, or missing check**: inspect the CI run and fix
  or rerun the failed workflow. A new run or new head must complete
  successfully before merging; rerun success supersedes older failures because
  the latest check run and workflow run are used.
- **Waiting or behind**: wait for the current CI run to finish or for the next
  scheduled run to update the branch. Do not merge manually with stale checks.
- **Missing update credential**: configure the `AUTOMERGE_UPDATE_TOKEN`
  repository secret with a collaborator token, or pass `--update-token` for a
  local run. The controller fails closed before updating, performs no mutation,
  and never falls back to `GITHUB_TOKEN`; a dry run still classifies the pull
  request as `would-update`.
- **Hold**: add `do not merge` to stop automerge immediately. The pull request
  remains visible as blocked in the summary until the label is removed.
- **Transient API failure**: the controller retries with bounded backoff, then
  fails the workflow without mutating state. Rerun the `Automerge` workflow or
  wait for the next tick; reconciliation is idempotent and stateless.
- **Branch deletion failure after a merge**: the merge remains successful and
  the warning is recorded in the result and summary. Delete the branch
  manually if needed; the pull request is already merged.
- **Manual dry run**: dispatch `Automerge` with `dry_run=true` or run
  `python3 scripts/ci/automerge.py --repository wilkolbrzym/reflect --dry-run`
  with a read-scoped token to inspect classification without mutations. A dry
  run does not require an update token.

To disable automerge for a pull request, remove `merge when green` or add
`do not merge`. Never force-push or merge with admin override; protected-branch
rules and the CI gate remain authoritative.
