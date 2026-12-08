# Definition-list paste + Definition button fix (Bug 478)

TextEditor.cpp only. Drop it over the TextEditor.cpp from the
spell-checker build (or any recent DocEditor build — it includes
all the earlier TextEditor fixes) and rebuild. No .pro change,
no new files.

## What was wrong

Two faults, both in the same workflow: rearranging items in a
Definition list.

1. **The paste lost the list.** Copy a term and its definition,
   paste at a new location, and it landed as plain paragraphs,
   not as a definition list. Cause: a definition list has no
   QTextList object — it is marked by block properties only —
   so Qt's clipboard HTML for it is just two `<p>` elements,
   with no `<dl>` anywhere. The paste had nothing to rebuild
   the list from.

2. **The Definition button made the wrong structure.** Select
   a term and its definition and press the Definition button,
   and each selected block became a *term* with a new empty
   definition after it — two terms with two empty definitions,
   and the original definition text turned into a term. That
   is the structure Doug saw right before the program hung
   and crashed.

## What changed

- **Copy carries the list structure.** `createMimeDataFromSelection`
  now adds a clipboard type `application/x-doceditor-list-structure`
  when the selection lies wholly in one definition list: the
  first line is `dl`, then one line per selected block naming
  its role (`term` or `definition`), in order. A blank line
  between entries travels as an empty role, so it stays a
  blank line. A selection spanning two lists, or touching a
  block of another kind, carries nothing and pastes as before.
  This follows the same pattern as the sourcecode options
  carry (Bug 420).

- **Paste rebuilds the list.** `insertFromMimeData` checks for
  that type before the rich-text branch. The paste starts in a
  fresh empty block (so the first entry does not merge into the
  paragraph before it), the HTML lands as paragraphs with
  their runs, and the pasted blocks are then marked as a
  definition list with the carried roles, in a new group, and
  styled (bold terms, indented definitions). If the pasted
  block count does not match the carried roles, it leaves them
  as plain paragraphs — the old behaviour, never worse.

- **The button pairs term and definition.** In `InsertBlockList`,
  a multi-block selection for a definition list now pairs the
  blocks up: first a term, second its definition, third the
  next term, and so on. A lone trailing term still gets a new
  empty definition after it, as a single block does. Bulleted
  and numbered lists are unchanged.

## The hang and crash

I could not reproduce the hang itself: the button's operations
terminate in every replication I ran (Qt harness, 5/5 checks
on the new behaviour, plus the earlier 3/3 on the old paths),
and every loop in the paths the button touches advances or
exits. What I did find and fix are the two concrete faults
above — the paste losing the list, and the button building the
wrong structure (two terms with empty definitions) from a
term-and-definition pair. If the hang was caused by that wrong
structure, it is fixed with it. If it still hangs on this
build, tell me the exact steps (which section, whether the
pasted text was selected, and where the cursor was) and I will
chase it from there.

## Harness

`~/workspace/qt-harness/dl-paste-fix-probe.py` — 5/5 pass:
copy carries `dl, term, definition`; paste rebuilds the list
as one entry in a new group; the button pairs a
term-and-definition selection into one entry; one paragraph
still gives term plus an empty definition; three paragraphs
give term, definition, term plus an empty definition.
C++ compile-untested here (no Qt dev on this VM) — Doug's
build is the real test.
