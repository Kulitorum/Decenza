---
name: merge-pr
description: Squash-merge a GitHub PR and delete the branch. Use when the user says "merge", "merge the PR", "squash merge", or otherwise asks to land an open PR. This is the project-standard merge for Decenza.
---

# merge-pr

An explicit merge request authorizes the identified PR subject to the [review gates](../../../CONTRIBUTING.md#review-and-merge) and checks below, regardless of when it was opened. Ask only when the target is ambiguous or something unexpected needs a decision. The default is a squash into `main` with branch deletion. Follow any explicit strategy override.

## Steps

1. **Resolve the target PR.**
   - For a named PR use the command below. For the current branch omit the number and repository, then verify the result belongs to `Kulitorum/Decenza`. Stop if there is no matching PR.
     ```bash
     gh pr view <num> --repo Kulitorum/Decenza --json number,url,headRepositoryOwner,headRepository,headRefName,headRefOid,baseRefName,state,isDraft,mergeable,mergeStateStatus
     ```
   - Before any write, require an open, non-draft, mergeable PR. Confirm an unexpected base with the user. For archiving or fixes, use a clean checkout of the exact head repository, branch and SHA with an authorized push destination. Use a separate worktree if needed. Stop on any unresolved mismatch. Recheck the PR after each push.

2. **Pre-flight checks.**
   - Check the PR's associated OpenSpec change before every merge. Verify implementation and validation readiness, reconcile tasks with the evidence, and ensure the archive is committed. Use `openspec archive <change-name> --yes` rather than the archive skill, retaining normal spec updates and validation. Whenever possible, the archive must be the PR's final commit. Push it and check CI for that new head before merging. Record any user-authorized hold and where outstanding work will be tracked; never mark held validation as passed. Do not create an artificial change for a PR that has none.
   - Complete the [audit gate](../../../CONTRIBUTING.md#audit-gate). Check existing reports with `gh pr view <num> --repo Kulitorum/Decenza --json comments` and check commit coverage against the current head. Ignore incidental SHA mentions.
   - Apply the [Codex gate](../../../CONTRIBUTING.md#codex-gate) using the latest push time. Inspect the bot's summary for this head. A commit timestamp can predate the push. If the summary is missing, check the PR timeline before concluding the bot skipped this revision.
     ```bash
     gh api graphql --paginate -F num=<num> -f query='query($num:Int!,$endCursor:String){repository(owner:"Kulitorum",name:"Decenza"){pullRequest(number:$num){headRefOid comments(first:100,after:$endCursor){pageInfo{hasNextPage endCursor} nodes{author{login} body}}}}}' --jq '.data.repository.pullRequest | .headRefOid as $h | .comments.nodes[] | select(.author.login=="chatgpt-codex-connector") | .body | capture("codex-review-state:v1 (?<j>\\{.*\\}) -->").j | fromjson.code_review | select(.commit_sha == $h) | .status'
     ```
     Inspect unresolved threads below. The filter includes unbadged findings for manual assessment. Check other reviewers’ outstanding threads separately and address them before merging. Follow the resolution procedure in the review gates and rerun the query to verify.
     ```bash
     gh api graphql --paginate -F num=<num> -f query='query($num:Int!,$endCursor:String){repository(owner:"Kulitorum",name:"Decenza"){pullRequest(number:$num){reviewThreads(first:100,after:$endCursor){pageInfo{hasNextPage endCursor} nodes{isResolved comments(first:1){nodes{author{login} url body}}}}}}}' --jq '.data.repository.pullRequest.reviewThreads.nodes[] | select(.isResolved|not) | .comments.nodes[0] | select(.author.login=="chatgpt-codex-connector" and (.body|startswith("**<sub><sub>![P3 Badge]")|not)) | .url'
     ```
   - Check `gh pr checks <num> --repo Kulitorum/Decenza` on the final commit. Wait for pending checks and investigate failures. Read the checks even if `block-red-merge.sh` is installed. Its registration is local. If the user authorizes an exception for an irrelevant failure, document the reason on the command with `# merge-red-ok: <why>`.
   - Immediately before merging, recheck the PR state, base and reviewed head SHA. Reapply the gates if the head moved.

3. **Merge.**
   ```bash
   gh pr merge <num> --repo Kulitorum/Decenza --squash --delete-branch --match-head-commit <verified-sha>
   ```

4. **Verify and report.**
   ```bash
   gh pr view <num> --repo Kulitorum/Decenza --json state,mergedAt,mergeCommit
   ```
   Report the merge commit SHA as a clickable link: `[<short-sha>](https://github.com/Kulitorum/Decenza/commit/<full-sha>)`. Mention any auto-closed issues from the PR description.

5. **Local cleanup.** Leave unrelated checkouts and uncommitted work alone. For a standard merge, only switch to `main` and fast-forward if this clean checkout was on the merged PR branch. Check what `gh` already did. Delete a remaining local branch only if it matches the merged PR head exactly and contains no unpublished commits.
