---
name: jot
description: |
  Capture, search, read, and add to quick notes in Jot, the Omarchy notes app.
  Use when the user asks to jot something down, save a quick note, add to a
  note, or look through and search their notes.
---

# Jot

Jot keeps plain-text quick notes in `~/.local/share/jot/notes/`, one UTF-8 file
per note. The `jot` command reads and writes them without a display; `jot open`
opens the window for the person. Notes autosave in the window as they type.

## Workflow

1. Capture: `jot new "Call the dentist about Thursday"` prints the new note's id.
   Pipe multi-line text with `jot new -` or by piping into `jot new`.
2. Add to a note: `jot append <id> "Bring the insurance card"` adds a line, or
   pass `-` / pipe stdin to append multi-line text.
3. Find: `jot search dentist --json` lists matching notes, newest first.
   `jot list --json` lists every note.
4. Read: `jot read <id> --json` returns the full text. A unique id prefix works
   in place of the full id.

Every command takes `--json`, exits 0 on success and 1 on failure, and writes
errors to stderr. `jot help <command>` lists a command's options.

## Working with the person

- Do not delete or overwrite note files by hand; Jot owns them. There is no
  delete command: ask the person to delete a note in the window.
- A note's title is its first non-empty line, so start a new note with a short
  line that will read well in the list.
- The window loads notes when it opens. Reopen Jot (`Ctrl+Q`, then `jot open`)
  to show notes you added from the command line.
- `jot skill install` copies this skill into `~/.agents/skills/jot` and links
  it into `~/.claude/skills/jot` when `~/.claude` exists.
