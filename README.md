# OMA Note

![OMA Note with a list of quick notes and the newest one open in the editor](docs/oma-note.png)

OMA Note is a keyboard-first quick notes app for Omarchy. Open it and type: every note saves as you go, so there is no Save button and no file to name. Search narrows the list as you type, and a note's first line becomes its title.

Any note can also be put on the desktop as its own sticky window. Press `Ctrl+D` or click **Put on desktop**, and the note sits on the desktop above the wallpaper and below your other windows: open programs cover it, so it never hides or disturbs what you are working on. Bring your windows out of the way (show the desktop) to bring the note back into view. Drag it by its header, resize it from the corner, and edit it right there; the main window follows along. When several desktop notes overlap, the one you last clicked or dragged sits on top. Its position and size come back next time, and closing the main window leaves it on the desktop until you take it off or quit OMA Note.

![A note pinned to the desktop](docs/oma-note-desktop.png)

OMA Note follows the desktop's theme, light or dark, its rounding, its text size, and its language, live. It ships in English, Danish, and Arabic.

## Notes

- **Autosave.** Typing pauses for half a second and the note is written atomically through `QSaveFile`. Closing a window flushes anything still pending first.
- **Desktop notes.** `Ctrl+D` pins the current note; the same shortcut on a pinned note, its × button, or deleting the note takes it off the desktop without deleting the text. Pinned notes and their places are kept in `~/.local/share/oma-note/desktop.json`. On Wayland they are cards in a full-screen layer-shell surface on the bottom layer, below normal windows and above the wallpaper, so they never cover other programs and don't join the tiling layout. The surface masks its input to the cards and remaps itself when Omarchy's animated (video) background opens its bottom-layer click surface, so dragging and resizing keep working with dynamic backgrounds too.
- **One running copy.** Launching OMA Note again brings the open window forward instead of starting a second writer. With only desktop notes open (the main window hidden), it restores the main window. `Ctrl+W` closes the window; `Ctrl+Q` quits every window.
- **Drafts aren't clutter.** A new empty note is only written once it has text, unless it is pinned to the desktop. Ctrl+N on an empty note stays there instead of adding another.
- **Failures are visible.** A save or delete that fails shows what went wrong in the window and keeps the text. If you close while a change still can't be saved, OMA Note asks before letting it go.
- **Search.** Every word you type must appear in the note, ignoring case and accents. Escape clears the search and returns to the editor.
- **Plain text on disk.** Each note is one UTF-8 file in `~/.local/share/oma-note/notes/`, with non-breaking spaces and line breaks kept as typed. Notes from the earlier Jot name are moved over automatically the first time OMA Note starts.

## Keyboard

| Key | Action |
| --- | --- |
| Ctrl+N | New note |
| Ctrl+F | Search notes |
| Alt+Up / Alt+Down | Previous / next note |
| Ctrl+S | Save now |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| Ctrl+Shift+Delete | Delete note (asks first) |
| Ctrl+D | Put note on the desktop / take it off |
| F1 / Ctrl+? | Show or hide the shortcuts |
| Ctrl+W | Close the main window (desktop notes stay) |
| Ctrl+Q | Quit OMA Note |
| Escape | Clear the search while in the search field |

## Command line

The same notes can be read and written without a display, for scripts and agents. Every command takes `--json`, exits 0 on success or 1 on failure, and writes errors to stderr.

```sh
oma-note new "Call the dentist about Thursday"   # prints the new note's id
oma-note append <id> "Bring the insurance card"  # adds a line
oma-note list                                     # newest first
oma-note search dentist                           # every word must match
oma-note read <id>                                # prints the text; a unique id prefix works
oma-note help <command>                           # options for one command
oma-note skill install                            # install the bundled agent skill
```

`oma-note new -` and `oma-note append <id> -` read text from stdin. `oma-note open` opens the window (or brings it forward); bare `oma-note` prints usage.

## Build

OMA Note is C++ and Qt Quick, built with CMake. It uses Qt 6 and `layer-shell-qt` for desktop notes on Wayland; both are part of Omarchy.

```sh
bin/build      # build/oma-note
bin/test       # builds, then runs the tests offscreen
cmake --install build --prefix ~/.local
```

## License

Apache License 2.0. See [LICENSE](LICENSE).
