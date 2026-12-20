# Jot

![Jot with a list of quick notes and the newest one open in the editor](docs/jot.png)

Jot is a keyboard-first quick notes app for Omarchy. Open it and type: every note saves as you go, so there is no Save button and no file to name. Search narrows the list as you type, and a note's first line becomes its title.

Jot follows the desktop's theme, light or dark, its rounding, its text size, and its language, live. It ships in English, Danish, and Arabic.

## Notes

- **Autosave.** Typing pauses for half a second and the note is written atomically through `QSaveFile`. Closing the window flushes anything still pending first.
- **Drafts aren't clutter.** A new empty note is only written once it has text. Ctrl+N on an empty note stays there instead of adding another.
- **Failures are visible.** A save or delete that fails shows what went wrong in the window and keeps the text. If you close while a change still can't be saved, Jot asks before letting it go.
- **Search.** Every word you type must appear in the note, ignoring case and accents. Escape clears the search and returns to the editor.
- **Plain text on disk.** Each note is one UTF-8 file in `~/.local/share/jot/notes/`, with non-breaking spaces and line breaks kept as typed.

## Keyboard

| Key | Action |
| --- | --- |
| Ctrl+N | New note |
| Ctrl+F | Search notes |
| Alt+Up / Alt+Down | Previous / next note |
| Ctrl+S | Save now |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| Ctrl+Shift+Delete | Delete note (asks first) |
| F1 / Ctrl+? | Show or hide the shortcuts |
| Ctrl+W / Ctrl+Q | Close the window |
| Escape | Clear the search while in the search field |

## Command line

The same notes can be read and written without a display, for scripts and agents. Every command takes `--json`, exits 0 on success or 1 on failure, and writes errors to stderr.

```sh
jot new "Call the dentist about Thursday"   # prints the new note's id
jot append <id> "Bring the insurance card"  # adds a line
jot list                                     # newest first
jot search dentist                           # every word must match
jot read <id>                                # prints the text; a unique id prefix works
jot help <command>                           # options for one command
jot skill install                            # install the bundled agent skill
```

`jot new -` and `jot append <id> -` read text from stdin. `jot open` opens the window; bare `jot` prints usage.

## Build

Jot is C++ and Qt Quick, built with CMake.

```sh
bin/build      # build/jot
bin/test       # builds, then runs the tests offscreen
cmake --install build --prefix ~/.local
```

## License

MIT.
