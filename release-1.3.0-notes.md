# InternetDraftsEditor 1.3.0

Create and build IETF Internet-Drafts on Windows. This release adds the remaining element editors, application settings, and a full-document XML view.

## What's new

- **Full support for the remaining v3 elements** — the editor now handles the elements that were preserved-only before: `<link>` (a Links table on the Document Settings page), `<aside>` and `<blockquote>` as section blocks from the Blocks menu, section `xml:base` and `xml:lang`, a full contact editor (name attributes and address), `<eref>`, `<relref>`, and `<xref>` insert and edit UI from the Reference menu, `<displayreference>` add/edit/delete (a display name table on the References list page), and list options for `<dl>`, `<ol>`, and `<ul>` from the gear menu.
- **Application settings** — Settings → Preferences opens a dialog for the settings that belong to the app, not the document: the xml2rfc location (moved here from the Settings menu), author name, organization, and email, and the font family and size. The font applies to the text pane (code stays in Courier New) and does not affect what xml2rfc produces or the stored XML. The dialog works with no draft open.
- **XML tab: view and edit the full document** — a "View full document" checkbox shows the XML as it is in the editor right now, including things the editor puts in automatically. An "Edit XML" checkbox makes the pane editable (the file is saved first); leaving the pane validates the edit and reloads it when validation passes, or leaves the text intact and the model untouched when it fails.
- **Search** — a Find bar under the section text (Ctrl+F or Edit → Find...), with an "Entire document" checkbox. Unchecked it searches the current section; checked it searches every section in document order.
- **Cite a reference from bib.ietf.org** — an external reference can now be cited by lookup instead of copying the entry: the editor inserts an `xi:include` to bib.ietf.org and fetches the entry for display.
- **Mark a draft as published** — File → Mark as Published writes a structured marker to the draft and locks it read-only. Making a new version from a published draft strips the marker.
- **SVG diagrams** — the editor can generate SVG from ASCII packet diagrams (aasvg) and shows the result inline in the text pane with a [View SVG] control.
- **Source code options** — each source code block has a gear marker at the start of its first line. Right-clicking it opens Source code options: name, type, markers, and source file. The gears cannot be deleted, and copying a block carries its settings.
- **One Reference menu** — the right-click menu had two confusingly similar entries, "Reference" and "References". There is now exactly one, "Reference", with Internal (a section picker, and a Target anchor picker for figures and tables) and External (the bibliography, Add new reference, Web address).
- **Deprecated elements are reported on open** — when a document holds deprecated elements (for example `<postamble>`, `<preamble>`, `<facsimile>`, or the old `<list>`), the editor lists them with their line numbers and offers to save the list to a text file. They cannot be edited in this version, but they are preserved when you save.
- **Comments and processing instructions** — they now live in Settings instead of a separate File-menu dialog.
- **Help → Feedback** — opens the project's GitHub issues page.

## Fixes

- The main window fits the screen again and can be made shorter and narrower. The Settings and Boilerplate pages scroll to reach all their groups, and the dark background on those pages is restored.
- A bare `<relref>` or `<eref>` no longer shows the replacement character in the text pane. It now shows its published form — "Section 4.1 of [RFC8940]" for the default form, and the target URL for a bare `<eref>`.
- `xml:base` and `xml:lang` on figures, artsets, and artwork now read back and clear correctly. The attributes dialog prefills with the values you set, and clearing them removes the attributes from the XML.
- The "Anchor:" prompt when adding a reference now explains what an anchor is: the name you will use to cite the reference (for example, RFC793).
- Validate no longer reports false IDREF errors for references that follow an included reference in a document using `xi:include`.
- The right-click menu no longer shows "Start" / "End" items for Comment, Contact, BCP 14, Emphasis, Strong, Subscript, Superscript, Teletype, and Unicode. With text highlighted, the plain label still wraps the selection.
- Stopping a source code block (pressing the Blocks button again) no longer turns the code back into paragraphs. The code stays code, and the cursor moves to a new plain paragraph after it.
- Many smaller fixes — see the project's bug tracker for the full record.

## Notes

- Windows only. Download `InternetDraftsEditor-1.3.0-setup.exe` below and run it; it installs to `C:\Program Files\RiverExplorer\InternetDraftsEditor`.
- The editor uses xml2rfc to build .txt, .html, and .pdf output, and can install it for you.
- Please report issues on GitHub: https://github.com/RiverExplorer/InternetDraftEditor/issues
