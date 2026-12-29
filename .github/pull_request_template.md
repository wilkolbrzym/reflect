> [!IMPORTANT]
> Pull requests from non-maintainers are closed automatically, except
> Dependabot pull requests. Issues and Discussions are open to everyone. Read
> `CONTRIBUTING.md` before contributing.

## Summary

<!-- What changed and why. Link the issue with "Closes #123" when applicable. -->

## Scope

- [ ] Labels applied: at least one `type:` and one `area:` label

- [ ] Engine
- [ ] Lexer
- [ ] Parser
- [ ] Serializer
- [ ] Reflection
- [ ] Tests
- [ ] CI
- [ ] Documentation
- [ ] Other

## Verification

- [ ] Builds with GCC 16
- [ ] Builds with Clang 23
- [ ] Selected CTest labels pass
- [ ] Label plan guidance reviewed (benchmarks, fuzzing, docs, compiler, platform)
- [ ] New behavior has named tests
- [ ] Style and architecture checks pass
- [ ] Test code stays at least 2x library LOC
- [ ] No emoji in text or commit messages
- [ ] Documentation matches the engine/format boundary

## Merge policy

The maintainer applies `merge when green` when the pull request is approved and
all required checks pass. The default merge strategy is squash. The
`do not merge` label overrides `merge when green`. The `Automerge` workflow
squash-merges only a current, conflict-free branch whose latest `CI gate`
completed successfully on the exact head commit, then deletes the branch. See
`docs/automerge.md` for the operating contract and recovery steps.
