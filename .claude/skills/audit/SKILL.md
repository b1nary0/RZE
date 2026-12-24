---
name: audit
description: Audit code for integrity, security, clarity, structure, architecture, formatting and syntax, performance that matters, and contradictions between the code, its comments, tests, docs and rules. Works on the current change, or on a file, folder or module. Use when the user asks to audit code, to check it against the architecture principles, or to look for contradictions, and offer it at the Report step of an issue that isn't small. For a bug hunt alone, /code-review is enough.
---

# Audit code

This skill is shared between repositories (kept in step with `sync-workflow`). It holds the method. **What the code is checked against is per repository**, in `<main>/.claude/workflow/audit.md` (`<main>` is the main checkout, from `.claude/workflow/repo.md`): where the principles are written, the module layers, the security rules, the formatting, the hot paths and the known exceptions. Read it first, then the sources it names.

**Which copy, in a worktree:** the main checkout's rules and `audit.md`. If the worktree has its own changes to them, use the worktree's, and say so.

**An audit changes nothing.** It reports, and the user picks what to fix.

## 1. Settle the scope

- **No argument:** the current change: `git diff` against the base, uncommitted and untracked files included. If the worktree holds more than one change, name the files that belong to this one.
- **A file, folder or module:** that code as it stands.
- **A commit or range:** that diff.

Say the scope in one line, with the number of files and lines. If it's too large to read in full, say so and propose a split. Never sample it silently.

Read the whole of each changed file, not only the changed lines, plus the callers and the tests. For an issue's change, read the issue too: its Decisions are what was agreed, and its Result is the author's claim, to be checked.

**If this session wrote the change,** it will tend to agree with itself. Give the passes to one fresh subagent: the scope, this file, `audit.md` and the issue's Decisions, but not your opinion of the code. It returns the report of step 4, with a line under each finding on how it tried to disprove it. Then do step 3 on its findings yourself. You may know something it couldn't, such as a measurement that was never written down.

## 2. The passes

Do each one. A pass that finds nothing is a good result: never add findings to fill it.

1. **Integrity:** can it fail?
   - lifetimes and ownership, threads and locks, order of start-up and shutdown
   - error paths, empty and extreme inputs, overflow
   - checks that disappear in some build configurations
   - every platform the repository supports
   - tests: would one fail if this code broke?
2. **Security:** can input from someone else do harm? (See "Security" below.)
3. **Clarity:** can someone new to it follow it?
   - names say what the thing is or does, and one thing has one name
   - comments say why, are true, and read straight through
   - control flow can be followed without running it in your head
4. **Structure:** is it the simplest shape that does the job?
   - it's in the module whose subject it is, with one owner for each piece of state
   - it doesn't repeat something that exists: search before saying so, and name what exists
   - every option, parameter and layer has a user today. Flexibility nothing needs is a finding.
5. **Architecture:** does it follow the written principles?
   - go through the sources in `audit.md` rule by rule
   - quote the rule and where it's written. Without a rule to quote, it's a Structure finding or an opinion: say which.
   - a principle that seems to apply but isn't written anywhere goes under "Rules to write down"
6. **Formatting and syntax:** does it match `audit.md`, and then the code around it?
   - language use: const, includes, casts, types, initialisation, warnings on any compiler
   - group small ones into a single finding per file
7. **Performance:** is there a cost worth fixing? (See "Performance" below.)
8. **Contradictions:** do two sources disagree? (See "Contradictions" below.)

### Security: follow the input

How deep this goes is up to `audit.md`'s Security section. It says who could attack, where their input comes in, and the rules that hold it. Then:

- **Follow each input** the code touches, from where it comes in to where it's used: a program that's started, a path, a query, memory, the screen, a log. Check it against every rule on the way.
- **Look for a way around a rule,** not only at the rule: a new route that skips the check, a check made before something changes, a default that allows.
- **Check that a safeguard fails closed:** on an error, an unknown value or a missing answer, does it refuse?
- **Check that a test holds it,** and would fail if the safeguard were removed.

A security finding names the whole path: who controls the input, how it gets there, and what they gain. If a step can't be shown from the code, mark the finding **unconfirmed**. Something only the user can do to themselves isn't a security finding.

Read the code to show a path. Don't run an attack against anything but a scratch copy made for it.

### Performance: evidence, or leave it out

A performance finding states all three:
- **How often** it runs: per frame, per draw, per item, per load, or once.
- **How much** it handles at a realistic size for this project.
- **What it costs:** a measurement, or a calculation that shows its size against the budget it spends.

And the fix must be worth its complexity. Leave it out when the code runs rarely, the numbers are small, or the claim is only that something is "faster in general". A cost that grows badly with size counts if that size is planned, not just possible.

If only a measurement can settle it, say what to measure. Don't run a performance test unless the user asks.

### Contradictions

Compare each pair that applies:

| Between | For example |
|---|---|
| Code and its comments or names | a comment describes what the code used to do |
| Code and tests | a test's name promises something it doesn't check |
| Code and docs | a page gives an old limit, or a class that's gone |
| Code and the issue's Decisions | the change does something other than what was agreed |
| Code and rules | the rule says one thing, and most of the code does another |
| Rule and rule | two principles can't both be followed here |
| Findings and findings | fixing one would break another |

For each: quote both sides with their locations, say which looks right and why, and what would change. **Never pick a side silently.** The user decides, even when one side is a written rule: the rule may be what's out of date.

Something that is both a finding and a contradiction is listed once, as a contradiction.

## 3. Check every finding

Before reporting, try to prove each finding wrong:
- Reread the code at that line, its callers, and any comment that explains it.
- Look for a guard, a test or a decision that already covers it.
- For Integrity, name the input or sequence that fails.
- Check that the fix would work, and that it breaks no other rule.

Drop what doesn't hold up. If you can't tell, keep it only if it matters, and mark it **unconfirmed** with what would settle it.

**New or old:** in a change's audit, separate what the change adds or makes worse from what was there before. Old code that breaks a rule isn't a precedent, and isn't this change's fault.

## 4. Report

Lead with the verdict in a sentence: is it sound, and what matters most. Then:

1. **Findings**, most important first, numbered so the user can pick:

   | # | Level | Where | Problem and what it causes | Suggested fix |
   |---|---|---|---|---|

   - **Must fix:** wrong results, a crash, a broken build, a security path an attacker can use, or a broken rule with a real consequence
   - **Should fix:** will cost time or cause mistakes later
   - **Consider:** a real improvement, but fine to leave
2. **Contradictions**, lettered, each with a level, both sides quoted, and a recommendation
3. **Already there:** problems from before the change, briefly
4. **Rules to write down:** principles that came up but aren't in any source
5. **Passes with nothing to report**, in one line, and what wasn't checked (another platform, code that wasn't run)

Leave out empty sections. Use `file:line` for every location. Don't praise, and don't list what was considered and dropped.

## 5. Then

- Ask which findings to fix, as a prompt, with your recommendation first. Settle the contradictions first: they can change the fixes.
- Fix only what the user picks, then verify it again (the `verify` skill).
- For what was already there, offer to hand it to the Task Coordinator as issues (the `linear` skill). Don't fix it inside this change.
- For rules to write down, propose the wording and the file. Add nothing until the user agrees.

## Writing a repository's audit.md

`<main>/.claude/workflow/audit.md`, per repository, never synced. It points at the rules and doesn't copy them, so there's one version of each. Start with a line saying the `audit` skill reads it, then:

```markdown
## Principles
## Layers
## Security
## Formatting
## Hot paths
## Known exceptions
```
