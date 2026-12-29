# Setting up RZE

For a person, or for Claude (`/rz:setup` follows this file).

## The shared workflow

1. Install [Claude Code](https://code.claude.com/docs), Git and Python 3.10 or later.
2. In a terminal: `claude plugin install rz --marketplace b1nary0/rz-workflow`
3. In this repository, start `claude` and run `/rz:setup`. It checks what's missing and asks for your own settings.

## This repository

1. Follow the README's setup for your platform, up to burning the assets: the tools by hand,
   then `rz-workflow setup` with Claude's Bash tool, which generates the projects, builds Development and burns the
   assets. Generating also turns on the repository's git hooks and merge driver.
2. To let Claude drive the Editor, check the prerequisites in `.claude/skills/run-rze/SKILL.md` for your platform.

## Checking it works

From the repository's root, `rz-workflow test` with Claude's Bash tool. It ends with
`=== 1 of 1 runs passed`.
