---
name: oma-note
description: |
  Capture, search, read, and add to quick notes in OMA Note, the Omarchy notes
  app. Use when the user asks to jot something down, save a quick note, add to
  a note, or look through and search their notes.
---

# OMA Note

OMA Note keeps plain-text quick notes in `~/.local/share/oma-note/notes/`, one
UTF-8 file per note. The `oma-note` command reads and writes them without a
display; `oma-note open` opens the window for the person. Notes autosave in the
window, and any note can be put on the desktop as its own sticky window.

## Workflow

1. Capture: `oma-note new "Call the dentist about Thursday"` prints the new
   note's id. Pipe multi-line text with `oma-note new -` or by piping into
   `oma-note new`.
2. Add to a note: `oma-note append <id> "Bring the insurance card"` adds a line,
   or pass `-` / pipe stdin to append multi-line text.
3. Find: `oma-note search dentist --json` lists matching notes, newest first.
   `oma-note list --json` lists every note.
4. Read: `oma-note read <id> --json` returns the full text. A unique id prefix
   works in place of the full id.

Every command takes `--json`, exits 0 on success and 1 on failure, and writes
errors to stderr. `oma-note help <command>` lists a command's options.

## Working with the person

- Do not delete or overwrite note files by hand; OMA Note owns them. There is
  no delete command: ask the person to delete a note in the window.
- A note's title is its first non-empty line, so start a new note with a short
  line that will read well in the list.
- Putting a note on the desktop is done in the window (`Ctrl+D`, or the
  desktop button above the note); pinned notes and their positions live in
  `~/.local/share/oma-note/desktop.json`.
- The window loads notes when it opens. Reopen OMA Note after adding notes
  from the command line, or run `oma-note open` to bring the running window
  back.
- `oma-note skill install` copies this skill into `~/.agents/skills/oma-note`
  and links it into `~/.claude/skills/oma-note` when `~/.claude` exists.
