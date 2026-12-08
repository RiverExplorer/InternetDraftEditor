# InternetDraftsEditor 1.2.0

Create and build IETF Internet-Drafts on Windows. This is the first full release (1.1.0 was a pre-release).

## What's new

- **Automatic update check** — the editor checks GitHub for a new release on startup (at most once a week, and on the first run after an update). You can also check any time from Help → Check for Updates.
- **Placeholder hints** — text fields now show a greyed-out hint saying what belongs there, so it is clear what each box is for.
- **Output file lock check** — before running xml2rfc, the editor checks whether an output file is locked (for example, a PDF open in Acrobat) or read-only. If one is, it names the file and does not run, instead of failing partway through.
- **Open Draft dialog names what it found** — when a file holds content this version does not edit yet, the dialog now lists exactly what that content is, instead of giving generic examples. It no longer flags ordinary content (consensus, references fetched by xi:include, display names, section anchors, or appendix sections).
- **Appendix sections are fully editable** — they show in the outline and can be edited, added, removed, and moved, just like any other section.
- **Section options** — you can now set a section's numbering, whether it appears in the table of contents, and whether it is removed before publishing as an RFC, from the section details page.
- **Document settings** — more `<rfc>` options are now editable in Settings, including sort references, symbolic references, table of contents, obsoletes, and updates.
- **Comments and processing instructions** — a new File → Comments and Processing Instructions dialog lists them all, and lets you see, edit, add, and remove them.
- **Boilerplate** — you can now add and edit your own `<boilerplate>`, from the outline and Settings.
- **Reference series info** — a `<seriesInfo>` directly under a `<reference>` (the standard v3 position) is now read and kept in place when you edit the entry.

## Fixes

- File → Open remembers the last folder you used.
- A section's body no longer goes stale after loading a file.
- Pressing Enter in a `<sourcecode>` block no longer scrolls the pane to the top.
- `<refcontent>`, `<referencegroup>`, and `<stream>` are now editable on the reference form.
- Adding subsections, and removing an included reference (xi:include), now work from the outline and reference list.
- The Save warning now names the details that will be dropped, instead of a generic message.
- Long-line warnings now show the correct file line number.
- A margin guide at column 69 is drawn in sourcecode and figure artwork blocks.
- Backspace in a sourcecode block, and deleting the first character of one, behave correctly.
- The Blocks/Figure button now opens the figure editor when the cursor is inside a figure, and its label is correct for plain paragraphs.
- Markup in section and list names now round-trips, and document-level content outside `<rfc>` (DOCTYPE, comments, processing instructions) is preserved on save.
- Many smaller fixes — see the project's bug tracker for the full record.

## Notes

- Windows only. Download `InternetDraftsEditor-1.2.0-setup.exe` below and run it; it installs to `C:\Program Files\RiverExplorer\InternetDraftsEditor`.
- The editor uses xml2rfc to build .txt, .html, and .pdf output, and can install it for you.
- Please report issues on GitHub: https://github.com/RiverExplorer/InternetDraftEditor/issues
