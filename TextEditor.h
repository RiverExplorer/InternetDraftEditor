// Copyright (c) 2026 RiverExplorer LLC
// RiverExplorer is a registered trademark of Douglas Mark Royer.
//
// This software is released under the MIT License.
// See LICENSE.md for the full license text.

/**
 * @file TextEditor.h
 * @brief Two-tab text editor for section bodies and the abstract
 *        (Bugs 322, 382-387, 393, 395-402).
 *
 * The Text tab is a rich-text edit: tags show as formatting, never
 * as markup. The XML tab shows the raw <t> and list XML of the
 * same paragraphs, read-only, regenerated as the text changes. A
 * right-click menu offers the 16 inline tags of <t> in the
 * xml2rfc words, always alphabetical: with text selected it
 * wraps the selection, without a selection it starts or ends a
 * tag at the cursor, and it removes tags already present. The
 * List entry opens a submenu (Bulleted list, Definition list,
 * Numbered list) that turns paragraphs into a section-level
 * list, or starts one at the cursor; a Remove action naming the
 * kind turns a list back into paragraphs. spanx is not offered:
 * the reader converts it to em, strong, or tt on import. Empty
 * tags (Line Break, Vertical Space, Index Entry) show as marker
 * symbols; links and comments show link-styled with hover
 * tooltips. Tags are offered only where the schema allows them
 * to nest.
 *
 * Each character carries the stack of tags around it, as a custom
 * character-format property, so the editor converts between the
 * rich text and the structured paragraphs without losing nesting
 * or attributes. Lists live as whole paragraphs: a paragraph
 * holding a list shows its items as list blocks, and a paragraph
 * mixing a list with other text stays a preserved block. A
 * definition list shows its terms bold on a tinted background,
 * each term followed by its indented definition; a term and its
 * definition paragraphs are marked by role, never by position.
 * Lists follow the Word keys: Enter starts the next item (or the
 * next part of a definition entry), Shift+Enter adds a paragraph
 * to the same item, and Enter on an empty item leaves the list.
 * Three buttons above the text (Bulleted list, Numbered list,
 * Definition list) apply or remove a list kind, and show which
 * kind the cursor is in. A Blocks button starts and stops a
 * block: its menu picks the kind of block (ASCII art, Figure,
 * Source code, or Table), its label names the picked kind, and
 * pressing it again stops the block. A table is a one-shot
 * insert from the menu: it asks for rows, columns, and whether
 * a header row is wanted, and leaves the cursor in its caption.
 * Code shows monospace and indented; Enter adds a line and
 * never leaves the block, and the Tab key inserts spaces.
 * ASCII art shows the same way: literal text, one block per
 * line. A figure shows a bold caption block over its artwork
 * lines. A figure holding several artwork versions shows one
 * version at a time, with a picker above the text to switch
 * versions; an SVG version shows as one placeholder line and
 * cannot be typed in, since SVG is preserved, never edited.
 * A table shows a bold caption block over a grid: header cells
 * show bold, Tab moves between cells, Enter in a cell inserts
 * a line break, and the right-click menu offers row and column
 * operations, merging and splitting, and removal. A sourcecode
 * block shows a gear marker at the start of its first line:
 * hovering shows the block's options, right-clicking the gear
 * opens a menu for them, and a "Show option markers" checkbox
 * above the text turns the markers on and off (Bug 420).
 */

#ifndef DOCEDITOR_TEXTEDITOR_H
#define DOCEDITOR_TEXTEDITOR_H

#include <QWidget>
#include <QStringList>

#include <functional>

#include <libxml/tree.h>

#include "DocModel.h"
#include "DocValidator.h"

class QEvent;
class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTextCursor;
class QTextEdit;
class QToolButton;

class BibCache;
class SpellChecker;
class SpellHighlighter;

/**
 * @brief One tag in the stack around a character: its name and attributes.
 *
 * The stack is stored outermost first. Attributes stay in file
 * order. A contact contributes two entries, the contact and its
 * organization, because a contact holds an organization element
 * rather than text.
 */
struct DocTagEntry
{
    QString Name;
    QVector<QPair<QString, QString>> Attributes;

    /**
     * @brief True when two entries name the same tag with the same attributes.
     * @param Other The entry to compare with.
     * @return True when the name and attributes match.
     */
    bool operator==(const DocTagEntry& Other) const;
};

/**
 * @brief The text editor: two tabs, Text and XML.
 */
class TextEditor : public QWidget
{
    Q_OBJECT

public:
    /**
     * @brief What the References menu asks the document to do.
     *
     * NewReferenceAction creates a reference entry for the anchor
     * in the named list; InternalReferenceAction points the
     * cross-reference at the given target element;
     * InternalSectionXrefAction does the same for a section
     * picked in the Reference menu, then asks which form the
     * cross-reference takes; CiteExternalByAnchorAction cites an
     * external reference named by its anchor, looking it up at
     * bib.ietf.org when the document does not provide it yet
     * (Bug 428).
     */
    enum ReferenceAction
    {
        NewReferenceAction = 0,
        InternalReferenceAction = 1,
        InternalSectionXrefAction = 2,
        CiteExternalByAnchorAction = 3
    };

    /**
     * @brief How a cross-reference is shown: the form of the <xref>.
     *
     * These are the forms published RFCs actually use (RFC 8933,
     * RFC 8773, RFC 8792). LinkText wraps the highlighted words
     * as the link's content; Bracket leaves the words plain and
     * puts an empty xref after them, which renders as the
     * bracketed anchor; SectionOf and SectionBare point at a
     * section of the target, rendering as "Section N of [X]" and
     * "Section N"; Counter shows only the target's number. The
     * forms the spec defines but no published RFC uses
     * (format="title", format="none", sectionFormat "comma" and
     * "parens", pageno, relative) are deliberately not offered.
     */
    enum class XrefForm
    {
        LinkText = 0,
        Bracket = 1,
        SectionOf = 2,
        SectionBare = 3,
        Counter = 4
    };

    /**
     * @brief Asks which form a cross-reference should take.
     *
     * Shows the forms published RFCs use, with the anchor in
     * each label so the choice is concrete. A section form
     * asks for the section number afterwards. Returns false
     * when the user cancels either prompt, in which case the
     * form and section are left alone and nothing is cited.
     * @param Parent The dialog parent.
     * @param Anchor The cross-reference target.
     * @param Highlight The highlighted words, or empty.
     * @param Form Set to the picked form.
     * @param Section Set to the section number, for a section form.
     * @param InitialForm The form to offer first; an edit
     *        passes the reference's current form so the choice
     *        starts where it is, while an insert passes the
     *        default (Bracket).
     * @param InitialSection The section number to offer first;
     *        an edit passes the reference's current section,
     *        while an insert passes an empty string.
     * @return False when the user cancelled.
     */
    static bool PickXrefForm(QWidget* Parent, const QString& Anchor,
                             const QString& Highlight, XrefForm& Form,
                             QString& Section,
                             XrefForm InitialForm = XrefForm::Bracket,
                             const QString& InitialSection = QString());

    /**
     * @brief Edits one inline element's runs in a small pop-up dialog.
     *
     * The element's children show as formatted text: bold, italic,
     * teletype, subscript, superscript, and BCP 14 each have a
     * toggle button, and the other tags the element may hold
     * (links, references, comments) are kept as they are, with
     * their attributes, rather than offered as buttons. Enter
     * adds a soft line break instead of a new paragraph, since
     * the element holds inline content only. The dialog writes
     * the edited runs back into the element when the user
     * accepts; cancelling leaves the element untouched.
     * @param Parent The dialog parent.
     * @param Title The dialog window title.
     * @param Element The live element to edit; must be non-null.
     * @param ContainerName The element name: "annotation",
     *        "refcontent", or "name". It decides which tags the
     *        toggle buttons may add, and whether an element left
     *        empty is removed.
     * @param Document The document, for display names; may be
     *        null, in which case no display names are shown.
     * @param Placeholder The greyed-out hint shown in the edit
     *        when it is empty.
     * @return True when the user accepted: the element was
     *         updated in place, and an annotation or refcontent
     *         left empty was removed. False when cancelled.
     * @note A BCP 14 button wraps the text in the tag; the
     *       keyword itself is just the typed text, and the tag
     *       does not check the word.
     */
    static bool EditInlineElement(QWidget* Parent, const QString& Title,
                                  xmlNodePtr Element,
                                  const QString& ContainerName,
                                  const DocDocument* Document,
                                  const QString& Placeholder);

    /**
     * @brief Creates the text editor.
     * @param Parent The parent widget, or nullptr.
     */
    explicit TextEditor(QWidget* Parent = nullptr);

    /**
     * @brief Frees the editor-owned node copies.
     */
    ~TextEditor();

    /**
     * @brief Shows the given body nodes in the Text tab.
     *
     * The nodes are deep-copied: the editor owns its copies
     * and frees them in Clear and in the destructor. The XML
     * tab refreshes to match. No TextChanged signal is sent
     * for this fill.
     * @param Nodes The body nodes to show; borrowed.
     */
    void SetBodyNodes(const QVector<xmlNodePtr>& Nodes);

    /**
     * @brief Sets the anchor on a list or sourcecode element.
     *
     * Called by the owner after it has checked the old anchor
     * is not cited and updated the cross-references. An empty
     * anchor clears it. The change syncs to the model through
     * the usual TextChanged path.
     * @param FirstBlockPos The first block of the element.
     * @param IsSourceCode True for sourcecode, false for a list.
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetElementAnchor(int FirstBlockPos, bool IsSourceCode,
                          const QString& Anchor);

    /**
     * @brief Sets the anchor on one list item (<dt>, <dd>, or <li>) (Bug 580).
     *
     * Called by the owner after it has checked the old anchor
     * is not cited and updated the cross-references. An empty
     * anchor clears it. The anchor is written into the item's
     * attributes on every block of the item, so the read-back
     * picks it up: the head block for a <dt> or <li>, the first
     * definition block for a <dd>. The change syncs to the model
     * through the usual TextChanged path.
     * @param FirstBlockPos The item's first block, in the editor.
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetListItemAnchor(int FirstBlockPos, const QString& Anchor);

    /**
     * @brief Sets the anchor on one plain paragraph (<t>).
     *
     * Called by the owner after it has checked the old anchor
     * is not cited and updated the cross-references. An empty
     * anchor clears it. The change syncs to the model through
     * the usual TextChanged path.
     * @param FirstBlockPos The paragraph's first block, in the editor.
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetTAnchor(int FirstBlockPos, const QString& Anchor);

    /**
     * @brief Sets the anchor on one contact (Bug 367).
     *
     * Called by the owner after it has checked the old anchor
     * is not cited and updated the cross-references. An empty
     * anchor clears it. The anchor is written into the
     * contact's entry attributes over the contact's range, so
     * the read-back picks it up. The change syncs to the model
     * through the usual TextChanged path.
     * @param ContactPos A position inside the contact, in the editor.
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetContactAnchor(int ContactPos, const QString& Anchor);

    /**
     * @brief Sets the anchor on one aside or blockquote (Bugs 360/361).
     *
     * Called by the owner after it has checked the old anchor
     * is not cited and updated the cross-references. An empty
     * anchor clears it. The anchor is written into the
     * element's attributes on every block of the region, so the
     * read-back picks it up. The change syncs to the model
     * through the usual TextChanged path.
     * @param FirstBlockPos The region's first block, in the editor.
     * @param Kind The region kind: "aside" or "blockquote".
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetContainerAnchor(int FirstBlockPos, const QString& Kind,
                            const QString& Anchor);

    /**
     * @brief Sets one attribute on one aside or blockquote (Bugs 360/361).
     *
     * The attribute is written into the element's attributes on
     * every block of the region, so the read-back picks it up.
     * An empty value clears it. For the anchor, the owner calls
     * SetContainerAnchor instead, after checking the old anchor
     * is not cited and updating the cross-references.
     * @param FirstBlockPos The region's first block, in the editor.
     * @param Kind The region kind: "aside" or "blockquote".
     * @param Name The attribute name, e.g. "cite".
     * @param Value The value to set, empty to clear it.
     */
    void SetContainerAttribute(int FirstBlockPos, const QString& Kind,
                               const QString& Name, const QString& Value);

    /**
     * @brief Sets one attribute on one list item (<dt>, <dd>, or <li>).
     *
     * The attribute is written into the item's attributes on
     * every block of the item, so the read-back picks it up. An
     * empty value clears it. For the anchor, the owner calls
     * SetListItemAnchor instead, after checking the old anchor
     * is not cited and updating the cross-references.
     * @param FirstBlockPos The item's first block, in the editor.
     * @param Name The attribute name, e.g. "xml:base".
     * @param Value The value to set, empty to clear it.
     */
    void SetListItemAttribute(int FirstBlockPos, const QString& Name,
                              const QString& Value);

    /**
     * @brief Writes an attribute list onto one list item (<dt>, <dd>,
     *        or <li>).
     *
     * The list is stamped onto every block of the item, so the
     * read-back picks it up. One edit block, so the change is a
     * single undo.
     * @param FirstBlockPos The item's first block, in the editor.
     * @param Attributes The item's attributes, in file order.
     */
    void ApplyListItemAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Sets one attribute on one plain paragraph (<t>).
     *
     * The attribute is written into the paragraph's attributes
     * on its block, so the read-back picks it up. An empty value
     * clears it. For the anchor, the owner calls SetTAnchor
     * instead, after checking the old anchor is not cited and
     * updating the cross-references. Nothing is done when the
     * block is no plain paragraph.
     * @param FirstBlockPos The paragraph's first block, in the editor.
     * @param Name The attribute name, e.g. "xml:base".
     * @param Value The value to set, empty to clear it.
     */
    void SetTAttribute(int FirstBlockPos, const QString& Name,
                       const QString& Value);

    /**
     * @brief Writes an attribute list onto one plain paragraph (<t>).
     *
     * The list is stamped onto the paragraph's block, so the
     * read-back picks it up. One edit block, so the change is a
     * single undo. Nothing is done when the block is no plain
     * paragraph.
     * @param FirstBlockPos The paragraph's first block, in the editor.
     * @param Attributes The <t> element's attributes, in file order.
     */
    void ApplyTAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Sets the anchor on one part of a table (Bug 448).
     *
     * The owner calls this after checking the old anchor is not
     * cited and updating the cross-references. An empty anchor
     * clears it. The change syncs to the model through the usual
     * TextChanged path.
     * @param FirstBlockPos A block of the table: the caption block
     *        for the table itself, the first cell's first block
     *        of the first row of a section for a section, the
     *        first cell's first block of a row for a row, or a
     *        cell's first block for a cell.
     * @param PartKind The part: "table", "thead", "tbody",
     *        "tfoot", "tr", "td", or "th".
     * @param Anchor The anchor to set, empty to clear it.
     */
    void SetTablePartAnchor(int FirstBlockPos, const QString& PartKind,
                            const QString& Anchor);

    /**
     * @brief Sets the anchor of the figure at a block position
     *        (Bug 504).
     *
     * Called by the owner in answer to
     * FigureAnchorChangeRequested. The anchor is written into
     * the figure node's attribute and into every block of the
     * figure's payload, so the model picks it up on sync-back.
     * An empty value removes the anchor.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Value The anchor to set, empty to clear it.
     */
    void SetFigureAnchor(int FirstBlockPos, const QString& Value);

    /**
     * @brief Sets one attribute of the <figure> element itself.
     *
     * Only the figure's editable attributes are accepted
     * ("align", "alt", "height", "src", "suppress-title",
     * "title", "width", "xml:base", "xml:lang"); the anchor goes
     * through the owner (FigureAnchorChangeRequested), and pn
     * and originalSrc have no editing UI. An empty value removes
     * the attribute. With no <figure> node there is nothing to
     * set. The payload is rewritten into the region blocks, like
     * SetFigureAnchor, so the model picks it up on sync-back.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Name The attribute name.
     * @param Value The value to set, empty to clear it.
     */
    void SetFigureAttribute(int FirstBlockPos, const QString& Name,
                            const QString& Value);

    /**
     * @brief Sets the <artset> anchor of the figure at a block
     *        (Bug 445).
     *
     * The artset is the <artset> child of a <figure>, or the
     * node itself when the figure's kind is "artset". An empty
     * value removes the anchor. The payload is rewritten into
     * the region blocks, like SetFigureAnchor, so the model
     * picks it up on sync-back.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Value The anchor to set, empty to clear it.
     */
    void SetArtsetAnchor(int FirstBlockPos, const QString& Value);

    /**
     * @brief Sets one attribute of the figure's <artset> element.
     *
     * Only the artset's editable attributes are accepted
     * ("xml:base", "xml:lang"); the anchor goes through the
     * owner (ArtsetAnchorChangeRequested), and pn has no editing
     * UI. An empty value removes the attribute. With no artset
     * there is nothing to set. The payload is rewritten into
     * the region blocks, like SetArtsetAnchor, so the model
     * picks it up on sync-back.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Name The attribute name.
     * @param Value The value to set, empty to clear it.
     */
    void SetArtsetAttribute(int FirstBlockPos, const QString& Name,
                            const QString& Value);

    /**
     * @brief Sets one attribute of the figure's visible artwork
     *        version (Bug 445).
     *
     * The attribute is one of "anchor", "name", "type", "src",
     * "align", "alt", "height", "width", "xml:base", "xml:lang",
     * or "xml:space" (the editable artwork attributes; pn and
     * originalSrc have no editing UI). An empty value removes
     * the attribute. The payload is rewritten into the region
     * blocks, like SetFigureAnchor, so the model picks it up on
     * sync-back.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Name The attribute name.
     * @param Value The value to set, empty to clear it.
     */
    void SetArtworkAttribute(int FirstBlockPos, const QString& Name,
                             const QString& Value);

    /**
     * @brief Generates an SVG version of the figure's ASCII-art
     *        version with aasvg (Bug 419).
     *
     * The ASCII text showing is saved into its version first, so
     * the generator reads the text as edited. aasvg is run as a
     * subprocess (found on the PATH); its SVG output becomes a
     * new <artwork type="svg"> version in the artset, or replaces
     * the SVG version already there. The output's <style> element
     * is flattened into presentation attributes first, because
     * the SVG-1.2-RFC grammar in v3.rng does not allow <style>
     * inside <svg>. A figure holding one ASCII version is wrapped
     * in an <artset> holding the ASCII version and the new SVG
     * version. After generating, the picker shows the SVG version and a status message confirms it. When
     * aasvg is not found, fails, or produces no SVG, the user is
     * told and nothing is added. Nothing happens when the version
     * showing is already SVG, or the ASCII artwork is empty.
     * @param FirstBlockPos The figure's first block, in the editor.
     */
    void GenerateSvgForFigure(int FirstBlockPos);

    /**
     * @brief Generates an SVG version for every figure holding
     *        ASCII art, in one run (Bug 419).
     *
     * The run first lists what it is about to do, so the list can
     * be checked before anything is converted: a confirmation
     * dialog shows the figures found, split into the ones that
     * will gain a new SVG version and the ones whose existing SVG
     * version will be regenerated, with a Generate button to
     * proceed and a Cancel button to abort. Only after Generate
     * does it convert anything. Each figure is generated from
     * its ASCII version, whichever version is showing; a figure
     * with no ASCII version is skipped, and a figure whose
     * generation fails is recorded and the run continues with
     * the rest. A summary dialog at the end reports how many
     * figures gained a new SVG version, how many were
     * regenerated, how many were skipped, and the figures that
     * failed with the reason for each. Nothing is converted when
     * aasvg is not found (the install message is shown instead).
     * The document's figures are updated in the model; the
     * caller refreshes the visible section afterwards.
     * @param ShownKeys Receives the keys (the anchor, else the
     *        title) of the figures that gained a new SVG version,
     *        in document order, so the caller can show those
     *        versions in the visible section.
     * @return True when at least one figure gained or replaced
     *         an SVG version.
     */
    bool GenerateSvgForAllFigures(QStringList& ShownKeys);

    /**
     * @brief Shows the SVG version of the figures named by key
     *        (Bug 419).
     *
     * Each key is a figure's anchor, else its title, as returned
     * by GenerateSvgForAllFigures. A figure whose key matches is
     * switched to show its SVG version (the same rebuild as
     * switching versions with the picker). A figure with no SVG
     * version, or no key match, is left alone.
     * @param Keys The figure keys to show as SVG.
     */
    void ShowSvgVersionsForFigures(const QStringList& Keys);

    /**
     * @brief Shows the figure's SVG version in a view-only pop-up
     *        (Bug 419).
     *
     * The SVG is rendered from the model (the preserved SVG of
     * the version showing) with QtSvg. The dialog is view-only:
     * it has no editing and nothing writes back. It fits the
     * SVG, with scrollbars when the SVG is large, and closes
     * with Escape or its Close button. Nothing happens when the
     * version showing is not SVG.
     * @param FirstBlockPos The figure's first block, in the editor.
     */
    void ViewSvgForFigure(int FirstBlockPos);

    /**
     * @brief Shows a figure's SVG version in a view-only pop-up
     *        (Bug 419 v4).
     *
     * The inline "[View SVG]" control in the text pane calls
     * this: it shows the figure's SVG version even when the
     * ASCII version is showing, so the reader need not switch
     * versions first. The visible version is used when it is
     * SVG, else the first SVG version. Nothing happens when
     * the figure has no SVG version: the marker only appears
     * when there is one.
     * @param FirstBlockPos The figure's first block, in the editor.
     */
    void ViewSvgVersionForFigure(int FirstBlockPos);

    /**
     * @brief Moves the cursor to a range, clamped to the document.
     * @param Start The first character of the range.
     * @param End The character after the range.
     */
    void RestoreSelection(int Start, int End);

    /**
     * @brief Which body this editor is showing (Bug 447).
     *
     * The full-document XML view needs to know which section,
     * abstract, or note the text pane belongs to, so the live
     * body nodes can be folded into the full document in place
     * of that parent's stored body.
     */
    enum class BodyParentKind
    {
        None,
        Section,
        Abstract,
        Note,
        Boilerplate
    };

    /**
     * @brief Sets which body this editor is showing (Bug 447).
     *
     * The owner calls this on every fill, next to SetBodyNodes:
     * the section path for a section, the boilerplate section
     * index for a boilerplate section, the note index for a
     * note, and empty for the abstract. Clear forgets it. The
     * kind and path are resolved afresh against the document
     * on every refresh, so no stored tree pointer can go stale
     * when another document is opened.
     * @param Kind Which body this editor shows.
     * @param Path The section path, the boilerplate section
     *        index, or the note index; empty for the abstract.
     */
    void SetBodyParent(BodyParentKind Kind, const QString& Path);

    /**
     * @brief True when the XML tab is showing the full document (Bug 447).
     *
     * The choice is shared by every text editor pane: switching
     * sections, or switching between the section, abstract,
     * note, and boilerplate editors, does not reset it.
     * @return True when the full-document view is on.
     */
    bool IsFullDocumentView() const;

    /**
     * @brief Resets the shared full-document view to off (Bug 447).
     *
     * The owner calls this when a different document is opened,
     * so a new document starts in the per-section view. Each
     * pane's checkbox follows on its next refresh.
     */
    static void ResetFullDocumentView();

    /**
     * @brief Brings this pane's checkboxes in line with the shared view (Bugs 447, 449).
     *
     * The "View full document" box follows the shared state.
     * The Edit XML box is no longer forced by the full view:
     * the full document can be edited, so the box stays live in
     * both views and is disabled only while the draft is locked
     * read-only (Bug 436). The pane follows the Edit XML box.
     */
    void SyncFullDocumentCheck();

    /**
     * @brief Sets the preserved nodes the XML tab shows.
     *
     * The nodes are deep-copied: the editor owns its copies
     * and frees them in Clear and in the destructor. The items
     * are display only: they appear in the XML tab
     * interleaved with the body nodes at their anchors, and
     * editing the Text tab never changes them. Call this on
     * every fill, before or after SetBodyNodes; Clear forgets
     * them.
     * @param Items The preserved items to show; borrowed.
     */
    void SetPreservedNodes(const QVector<DocPreservedItem>& Items);

    /**
     * @brief Returns the body nodes as currently edited.
     *
     * Blank paragraphs (no text and no elements) are dropped,
     * matching how the old plain-text edit treated blank lines;
     * a list node is blank only when none of its items holds
     * content. The caller owns the returned nodes and must
     * free each with xmlFreeNode, except when passing them to
     * DocDocument::RebuildBodyChildren, which adopts them.
     * @param KeepFigureIndex Bug 553: the 0-based index, among
     *        the document's figure regions, of the figure to
     *        keep even when its visible artwork is still empty.
     *        The figure editor applies the dialog's artwork to
     *        that version right after this read, so dropping it
     *        here would lose the figure. -1 keeps nothing, and
     *        is the Bug 534 behaviour everywhere else.
     * @return The body nodes.
     */
    QVector<xmlNodePtr> BodyNodes(int KeepFigureIndex = -1) const;

    /**
     * @brief Whether pasted <section> nodes may become
     *        subsections (Bug 520).
     *
     * True for the section body editor, false for the abstract
     * and the settings note, which hold no sections. When false
     * and the XML tab's edited XML holds a <section>,
     * ApplyXmlEdits refuses it instead of applying anything.
     * @param Allow True to allow subsections.
     */
    void SetAllowSubsections(bool Allow);

    /**
     * @brief Sets the owner hook that validates edited XML text (Bug 449).
     *
     * The editor never validates itself: the owner owns the
     * schema path and the Validate dialog, so validation runs
     * there, synchronously. The hook takes the candidate text
     * and whether it is the whole document (its line numbers
     * are the pane's own) or a per-section splice (its line
     * numbers are for the whole document). May be empty, in
     * which case the edit applies parse-only, as before.
     * @param Validate The hook, or empty.
     */
    void SetXmlValidateText(
        std::function<DocValidationResult(const QString&, bool)> Validate);

    /**
     * @brief Sets the owner hook that reloads the whole document (Bug 449).
     *
     * The editor never replaces the document itself: the owner
     * owns the document, the outline, and the other editors, so
     * a full-document edit reloads there, synchronously. The
     * hook takes the edited whole-document text and receives the
     * parse reason on failure; an empty reason means the
     * Validate dialog already showed the schema errors. May be
     * empty, in which case a full-document edit is refused.
     * @param Apply The hook, or empty.
     */
    void SetXmlApplyFullDocument(
        std::function<bool(const QString&, QString&)> Apply);

    /**
     * @brief Applies the XML tab's edited XML, if any (Bugs 520, 449).
     *
     * When the Edit XML box is checked and the pane text has
     * changed, the text is re-parsed and validated against the
     * v3 schema before anything is applied. In the per-section
     * view the section's body nodes are rebuilt from it (a
     * splice of the edited body into the whole document is
     * validated first); pasted <section> nodes go to the owner
     * through SubsectionsPasted. In the full-document view the
     * whole document is reloaded from the edited text. When the
     * box is unchecked, or the text is unchanged, there is
     * nothing to apply and this returns true. On a parse or
     * validation error the error is shown, the box stays
     * checked, the edited text stays in the pane, and the model
     * is untouched, so a bad paste cannot corrupt the document
     * or silently drop edits.
     * @return True when there was nothing to apply or the
     *         edits applied; false on a parse or validation
     *         error (or when sections were pasted where they
     *         are not allowed).
     */
    bool ApplyXmlEdits();

    /**
     * @brief True when the XML tab holds edits that have not
     *        been applied yet (Bugs 520, 449).
     *
     * The Edit XML box is checked and the pane text has
     * changed since it was last applied or refreshed.
     * @return True when edits are pending.
     */
    bool XmlEditsPending() const;

    /**
     * @brief Clears both tabs, freeing the editor-owned node copies.
     */
    void Clear();

    /**
     * @brief Locks or unlocks the editor for a published draft (Bugs 436, 449).
     *
     * Locking sets the Text tab read-only, disables the list and
     * Blocks buttons, and forces the XML tab read-only with its
     * Edit XML box unchecked and disabled, so the XML cannot be
     * opened for editing while the draft is locked. The figure
     * version picker and the markers checkbox stay live:
     * switching the artwork version shown and showing the
     * markers are viewing, not editing. The context menu drops
     * its editing actions while locked, and the key filter lets
     * the read-only edit handle keys itself.
     * @param ReadOnly True to lock, false to unlock.
     */
    void SetReadOnly(bool ReadOnly);

    /**
     * @brief The number of text blocks currently in the Text tab.
     * @return The block count of the text document.
     */
    int BlockCount() const;

    /**
     * @brief Gives the editor the document to read references from.
     *
     * The pointer is borrowed, never owned, and only read: the
     * References menu lists the document's entries and internal
     * targets from it. Document writes go back through the
     * MakeReferenceRequested signal. May be nullptr, in which
     * case the References menu is not offered.
     * @param Document The document, borrowed, or nullptr.
     */
    void SetDocument(const DocDocument* Document);

    /**
     * @brief Sets the bibliography cache the References menu reads anchors from.
     *
     * The pointer is borrowed, never owned, and only read: an
     * included reference's anchor comes from its cached file
     * (BCP14, not BCP.14 from the file name) when it is
     * cached, and from the file name otherwise. May be
     * nullptr, in which case the file name is used.
     * @param Cache The cache, borrowed, or nullptr.
     */
    void SetBibCache(const BibCache* Cache);

    /**
     * @brief Inserts a cross-reference to the anchor, in the given form.
     *
     * LinkText wraps the given range in the cross-reference, so
     * the highlighted text stays as its content:
     * <xref target="RFC4324">[iCal]</xref> shows as [iCal] and
     * points at RFC4324. The other forms are empty xrefs (no
     * content): Bracket puts a bare marker after the range,
     * which renders as the bracketed anchor, so the words stay
     * plain and the reference follows them; SectionOf and
     * SectionBare put a bare marker carrying the section after
     * the range; Counter puts a bare marker carrying
     * format="counter" after the range. With no selection (both
     * ends -1, or an empty range) a bare marker is dropped at
     * the cursor instead, for every form. The range is passed
     * in rather than read from the live cursor: the outline
     * rebuild reloads the section body and drops the live
     * selection, so a range read after the rebuild lands at
     * the start of the section instead of the highlight.
     * @param Anchor The cross-reference target.
     * @param Section The section number, for a section form.
     * @param Form Which form the cross-reference takes.
     * @param SelectionStart The first character of the range, or -1.
     * @param SelectionEnd The character after the range, or -1.
     */
    void InsertXref(const QString& Anchor, const QString& Section,
                    XrefForm Form, int SelectionStart, int SelectionEnd);

    /**
     * @brief Wraps the given range in a cross-reference to the anchor.
     *
     * The highlighted text stays as the cross-reference's
     * content: <xref target="RFC4324">[iCal]</xref> shows as
     * [iCal] and points at RFC4324. The range is passed in
     * rather than read from the live cursor: the outline
     * rebuild reloads the section body and drops the live
     * selection, so a range read after the rebuild lands at
     * the start of the section instead of the highlight. With
     * no selection (both ends -1, or an empty range) a bare
     * marker is dropped at the cursor instead. The References
     * menu only offers itself with a selection, so the bare
     * marker is a fallback only.
     * @param Anchor The cross-reference target.
     * @param SelectionStart The first character of the range, or -1.
     * @param SelectionEnd The character after the range, or -1.
     */
    void InsertXrefMarker(const QString& Anchor, int SelectionStart,
                          int SelectionEnd);

    /**
     * @brief Inserts a cross-reference carrying the given text, at the cursor.
     *
     * The text is put in at the cursor and wrapped in the
     * cross-reference, so the reference shows words instead of
     * the bare marker (U+FFFD) a marker with no content shows
     * as. The caret lands just after the reference, with the
     * format the text would have without the link: typing after
     * the reference is plain text, not more of the link. Only
     * the LinkText form inserts the text; the other forms are
     * empty xrefs, so they drop a bare marker at the cursor
     * instead and the text is ignored.
     * @param Anchor The cross-reference target.
     * @param Text The words the reference shows, for LinkText.
     * @param Section The section number, for a section form.
     * @param Form Which form the cross-reference takes.
     */
    void InsertXrefWithText(const QString& Anchor, const QString& Text,
                            const QString& Section, XrefForm Form);

    /**
     * @brief The current selection range, or -1/-1 when there is none.
     * @param Start Set to the first selected character, or -1.
     * @param End Set to the character after the selection, or -1.
     */
    void SelectedRange(int& Start, int& End) const;

    /**
     * @brief The currently selected text, or empty when there is none.
     * @return The selected words.
     */
    QString SelectedText() const;

    /**
     * @brief Finds the next occurrence of text after the cursor (Bug 592).
     *
     * Plain-text, case-insensitive; the match is selected and
     * scrolled into view. From a selection the search starts
     * after the selection, so repeated finds walk forward
     * through the matches.
     * @param Text The text to find; empty finds nothing.
     * @return True when a match was found and selected.
     */
    bool FindNext(const QString& Text);

    /**
     * @brief Finds the previous occurrence of text before the cursor (Bug 592).
     *
     * Plain-text, case-insensitive; the match is selected and
     * scrolled into view. From a selection the search starts
     * before the selection, so repeated finds walk backward
     * through the matches.
     * @param Text The text to find; empty finds nothing.
     * @return True when a match was found and selected.
     */
    bool FindPrevious(const QString& Text);

    /**
     * @brief Finds the first occurrence of text in the document (Bug 592).
     *
     * Plain-text, case-insensitive; the match is selected and
     * scrolled into view. The cursor moves to the start first,
     * so the search covers the whole document.
     * @param Text The text to find; empty finds nothing.
     * @return True when a match was found and selected.
     */
    bool FindFirst(const QString& Text);

    /**
     * @brief Finds the last occurrence of text in the document (Bug 592).
     *
     * Plain-text, case-insensitive; the match is selected and
     * scrolled into view. The cursor moves to the end first,
     * so the search covers the whole document.
     * @param Text The text to find; empty finds nothing.
     * @return True when a match was found and selected.
     */
    bool FindLast(const QString& Text);

    /**
     * @brief The cursor position, as a character offset from the start (Bug 592).
     * @return The cursor position.
     */
    int CursorPosition() const;

    /**
     * @brief Moves the cursor to a position in the document (Bug 428).
     *
     * The position is clamped to the document, so a position
     * saved before a rebuild still lands inside the rebuilt
     * text. The selection is cleared: the cursor is a caret,
     * not a range.
     * @param Position The character offset to move the cursor to.
     */
    void SetCursorPosition(int Position);

    /**
     * @brief Gives keyboard focus to the text pane (Bug 592).
     *
     * Closing the Find bar returns focus here, so typing
     * continues in the text where the user left it.
     */
    void FocusTextEdit();

    /**
     * @brief Sets the display font of the text pane and the XML
     *        tab to the application font (Bug 451).
     *
     * The document default font is a snapshot taken when the
     * document was created: QApplication::setFont does not move
     * it (harness-proven), so the pane's text would stay at the
     * old size without this call. The character formats in the
     * pane carry no point size, so they take their size from
     * this default font; code keeps its Courier New family
     * because its format sets the family explicitly. Setting
     * the default font fires no text signal and does not mark
     * the document modified, so it never dirties the draft
     * (harness-proven).
     * @param Font The application font to display with.
     */
    void SetDisplayFont(const QFont& Font);

    /**
     * @brief Makes the option markers match the document and the
     *        show-markers setting (Bug 420).
     *
     * With markers on, every sourcecode element's first block
     * starts with exactly one gear marker carrying the
     * element's current options as its hover text, and gear
     * characters anywhere else are removed. With markers off,
     * every gear character is removed. The markers are
     * display only: they never reach the paragraphs, the XML
     * tab, or the file.
     */
    void UpdateOptionMarkers();

    /**
     * @brief Removes the cursor's sourcecode element when a
     *        deletion just emptied it (Bug 469).
     *
     * Called after a Backspace, Delete, or Cut key, once the
     * deletion has landed. When the cursor's element holds no
     * real content and no src, its blocks go, so no empty
     * <sourcecode> element survives the deletion. A src-only
     * element stays: it names a file and shows its placeholder.
     * @param HadContent True when the element held real content
     *        before the deletion; a fresh empty block (the Blocks
     *        button) never had any, so it is left alone.
     */
    void RemoveEmptySourceBlocks(bool HadContent);

    /**
     * @brief Keeps an empty plain paragraph after a trailing
     *        sourcecode block.
     *
     * A section ending in a sourcecode block leaves the writer
     * with nowhere to type after it: Enter inside code only
     * adds a code line, and there is no paragraph after the
     * code to click into. When the last block is a sourcecode
     * block, an empty plain paragraph is added after it, so
     * there is always somewhere to type. Nothing happens when
     * the last block is already a plain paragraph. The save
     * step never writes that paragraph (see Paragraphs), so
     * the file does not gain anything.
     */
    void EnsureTrailingPlainParagraph();

    /**
     * @brief Turns spell checking on or off for this editor.
     *
     * With a checker, misspelled words in the Text tab get a
     * red wavy underline, and the right-click menu offers
     * suggestions and adding the word to a dictionary. The
     * checker is shared: one checker serves every text pane.
     * With no checker, the underlines go away and the menu
     * offers nothing. Sourcecode and artwork blocks are never
     * checked: they hold literal text, not prose.
     * @param Checker The spell checker to use, or nullptr.
     */
    void SetSpellChecker(SpellChecker* Checker);

    /**
     * @brief Re-checks the underlines in the Text tab.
     *
     * Called when the spell checker's word lists change (a word
     * added, or the project dictionary swapped), so underlines
     * that no longer apply go away and new ones appear.
     */
    void RefreshSpelling();

signals:
    /**
     * @brief Sent when the text in the Text tab changes by editing.
     */
    void TextChanged();

    /**
     * @brief Sent when the editor has a message for the status bar.
     *
     * The editor never touches the status bar itself; the owner
     * shows the message. Used for confirmations that are not
     * errors, such as a generated SVG version (Bug 419).
     * @param Message The message to show.
     */
    void StatusMessageRequested(const QString& Message);

    /**
     * @brief Sent when Ctrl+click follows a reference (Bug 529).
     *
     * A plain click only places the cursor; Ctrl+click on a
     * link follows it. The owner decides what following means:
     * an internal reference (xref, relref) navigates to the
     * element carrying its anchor, and an external link (eref)
     * asks before opening its URL in the browser. A comment
     * reference (cref) has no target to follow, so it never
     * sends this.
     * @param LinkName The link tag: "xref", "relref", or "eref".
     * @param Target The anchor for an internal reference, or the
     *        URL for an external link.
     */
    void LinkActivated(const QString& LinkName, const QString& Target);

    /**
     * @brief Sent when the References menu asks for a document write.
     *
     * The editor shows the menu, the name prompt, and the internal
     * target picker, but it never writes the document itself. The
     * owner creates the entry or gives the target its anchor, then
     * calls InsertXrefMarker with the anchor to cite, or asks the
     * form and calls InsertXref for an internal section.
     * @param Action NewReferenceAction, InternalReferenceAction,
     *        InternalSectionXrefAction, or CiteExternalByAnchorAction.
     * @param Target The internal target element, for the internal actions.
     * @param Anchor The reference anchor, for NewReferenceAction and
     *        CiteExternalByAnchorAction.
     * @param ListName The nested list name, for NewReferenceAction.
     */
    void MakeReferenceRequested(int Action, xmlNodePtr Target,
                                const QString& Anchor,
                                const QString& ListName);

    /**
     * @brief Sent when the Reference menu asks to add a bibliography entry.
     *
     * The editor shows the menu but never writes the document
     * itself. The owner asks which list the entry goes in, adds
     * it there, and opens the entry form for it, then hands the
     * new anchor back through AnchorOut so the editor can cite
     * it. AnchorOut is left empty when the user cancels, in
     * which case nothing is inserted.
     * @param AnchorOut Set to the new entry's anchor, or left empty.
     */
    void AddReferenceRequested(QString* AnchorOut);

    /**
     * @brief Sent when the gear menu asks to change an anchor.
     *
     * The editor shows the prompt but never writes the document
     * itself. The owner checks whether the old anchor is cited,
     * updates the cross-references when it changes, and calls
     * SetElementAnchor with the value to set.
     * @param OldAnchor The anchor now on the element, empty when none.
     * @param NewAnchor The anchor the user entered, empty to clear it.
     * @param FirstBlockPos The first block of the element, in the editor.
     * @param IsSourceCode True for a sourcecode element, false for a list.
     * @param PartKind The table part for a table gear ("table",
     *        "thead", "tbody", "tfoot", "tr", "td", "th"), "item"
     *        for a list item's anchor (Bug 580), "contact" for a
     *        contact's anchor (Bug 367, where FirstBlockPos is a
     *        position inside the contact), "t" for a plain
     *        paragraph's anchor, empty for a sourcecode or list
     *        gear (Bug 448).
     */
    void AnchorChangeRequested(const QString& OldAnchor,
                               const QString& NewAnchor,
                               int FirstBlockPos, bool IsSourceCode,
                               const QString& PartKind);

    /**
     * @brief Sent when the figures editor asks to change a
     *        figure's anchor (Bug 504).
     *
     * The editor shows the dialog but never writes the
     * document itself. The owner checks whether the old
     * anchor is cited, updates the cross-references when it
     * changes, and calls SetFigureAnchor with the value to
     * set. Accepted is set false when the change is refused
     * (a duplicate anchor, or a cited anchor being deleted);
     * the editor then keeps the old anchor and still applies
     * the dialog's other changes.
     * @param OldAnchor The anchor now on the figure, empty when none.
     * @param NewAnchor The anchor the user entered, empty to clear it.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Accepted Set false when the change is refused.
     */
    void FigureAnchorChangeRequested(const QString& OldAnchor,
                                     const QString& NewAnchor,
                                     int FirstBlockPos, bool* Accepted);

    /**
     * @brief Sent when the user asks to change the <artset>
     *        anchor from the figure's gear menu (Bug 445).
     *
     * Like FigureAnchorChangeRequested, the owner checks the
     * change (a duplicate anchor, or a cited anchor being
     * deleted) and calls SetArtsetAnchor with the value to
     * set. Accepted is set false when the change is refused.
     * @param OldAnchor The anchor now on the artset, empty when none.
     * @param NewAnchor The anchor the user entered, empty to clear it.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Accepted Set false when the change is refused.
     */
    void ArtsetAnchorChangeRequested(const QString& OldAnchor,
                                     const QString& NewAnchor,
                                     int FirstBlockPos, bool* Accepted);

    /**
     * @brief Sent when the user asks to change the visible
     *        artwork's anchor from the figure's gear menu
     *        (Bug 445).
     *
     * Like FigureAnchorChangeRequested, the owner checks the
     * change (a duplicate anchor, or a cited anchor being
     * deleted) and calls SetArtworkAttribute with "anchor" and
     * the value to set. Accepted is set false when the change
     * is refused.
     * @param OldAnchor The anchor now on the artwork, empty when none.
     * @param NewAnchor The anchor the user entered, empty to clear it.
     * @param FirstBlockPos The figure's first block, in the editor.
     * @param Accepted Set false when the change is refused.
     */
    void ArtworkAnchorChangeRequested(const QString& OldAnchor,
                                      const QString& NewAnchor,
                                      int FirstBlockPos, bool* Accepted);

    /**
     * @brief Sent when the XML tab's edited XML holds new
     *        subsections (Bug 520).
     *
     * The editor parses the XML tab and applies the body nodes
     * itself, but a <section> child is a subsection, not a body
     * node, so the owner adds it to the current section and
     * rebuilds the outline. The nodes are borrowed: the owner
     * must copy them into the document synchronously (the
     * editor frees its copies when the signal returns).
     * @param Sections The pasted <section> nodes; borrowed.
     */
    void SubsectionsPasted(const QVector<xmlNodePtr>& Sections);

    /**
     * @brief Sent when the XML tab's Edit XML box is checked on (Bug 449).
     *
     * The owner saves the draft first, so aborting the edit
     * returns to the saved state and no unsaved model work is
     * at risk when the edit reloads the document. The save is
     * best-effort: the editor enters edit mode either way.
     */
    void EditXmlRequested();

private slots:
    /**
     * @brief Refreshes the XML tab and reports the change.
     */
    void OnTextDocumentChanged();

    /**
     * @brief Refreshes the XML tab when it is shown.
     * @param Index The newly shown tab.
     */
    void OnTabChanged(int Index);

    /**
     * @brief Applies or opens the XML tab for editing (Bugs 520, 449).
     *
     * Checking Edit XML first asks the owner to save the draft
     * (EditXmlRequested), then makes the pane editable: in the
     * per-section view it shows only the body nodes (preserved
     * content is kept but hidden while editing), and in the
     * full-document view the whole document stays showing, with
     * the cursor and scroll kept. Unchecking it applies the
     * edits: the pane text is validated against the v3 schema
     * and the body nodes rebuilt (per-section view) or the whole
     * document reloaded (full-document view). On a parse or
     * validation error the box stays checked so the XML can be
     * fixed.
     * @param Editing True when Edit XML is checked.
     */
    void OnXmlEditToggled(bool Editing);

    /**
     * @brief Switches the XML tab between the section and the full document (Bug 447).
     *
     * Checking the box shows the whole document, from the model
     * with the live body folded in (Bug 449: the full document
     * can be edited, so the Edit XML box stays live in the full
     * view). Pending XML edits are applied first, so they are
     * not lost when the pane is rewritten; on a parse or
     * validation error the box stays as it was and the user
     * stays in the current view to fix the XML. Unchecking it
     * returns to the per-section view.
     * @param Checked True when the full document is to show.
     */
    void OnXmlFullDocumentToggled(bool Checked);

    /**
     * @brief Notes that the editable XML pane text changed (Bug 520).
     */
    void OnXmlTextChanged();

    /**
     * @brief Shows the standard menu plus the smart tag menu.
     * @param Pos The click position, in viewport coordinates.
     */
    void OnContextMenuRequested(const QPoint& Pos);

    /**
     * @brief Switches the figure at the cursor to another artwork version.
     *
     * The text of the version showing is saved into the figure,
     * and the picked version's text (or its placeholder, for an
     * SVG version) takes its place.
     * @param Index The picked picker item.
     */
    void OnVersionPickerChanged(int Index);

    /**
     * @brief Shows or hides the option markers (Bug 420).
     *
     * The choice is remembered across runs, and shared by
     * every text editor pane. Toggling the markers is display
     * only: it never marks the document changed.
     * @param Checked True when the markers are to show.
     */
    void OnShowMarkersToggled(bool Checked);

private:
    /**
     * @brief Rewrites the XML tab from the current paragraphs.
     *
     * Bug 447: when the full-document view is on, the pane shows
     * the whole document, from the model with the live body
     * folded in, instead of only this section or abstract.
     */
    void RefreshXmlTab();

    /**
     * @brief Applies the XML tab's edited whole document, if any (Bug 449).
     *
     * The full-document half of ApplyXmlEdits: the pane text is
     * handed to the owner hook, which parses and validates it
     * and reloads the document from it. A parse error shows the
     * XML error box; a schema failure already showed the
     * Validate dialog, so no second box pops. On success the
     * box is unchecked and the pane is read-only again, showing
     * the reloaded document. The model is untouched on any
     * failure.
     * @return True when the edits applied; false on a parse or
     *         validation error, or when the owner hook is missing.
     */
    bool ApplyFullDocumentEdits();

    /**
     * @brief The section, abstract, or note this editor is showing (Bug 447).
     *
     * The stored kind and path are resolved against the live
     * document on every call, so the returned node is always
     * from the current tree, or nullptr when this editor has
     * not been filled or the parent is gone.
     * @return The parent node, borrowed, or nullptr.
     */
    xmlNodePtr BodyParentNode() const;

    /**
     * @brief Frees the owned body and preserved nodes and clears
     *        the vectors holding them.
     */
    void FreeOwnedNodes();

    /**
     * @brief Adds the smart tag actions and the remove actions to a menu.
     * @param Menu The menu being built.
     */
    void AddTagActions(QMenu* Menu);

    /**
     * @brief Adds the single Reference submenu to a menu.
     *
     * The one place to insert a reference: Internal offers the
     * document's sections by title and its figures and tables
     * by title and kind, External offers the bibliography,
     * adding a new reference, making one from the highlighted
     * text, and a web address. The caller gates it to where a
     * reference may be inserted (not sourcecode, a figure, or
     * a caption, and only where the container holds a
     * cross-reference).
     * @param Menu The menu being built.
     */
    void AddReferenceSubmenu(QMenu* Menu);

    /**
     * @brief Picks a section and asks the owner to cite it.
     *
     * The document's sections in outline order, by title with
     * the outline number in front, as the outline shows them.
     * The picked section goes to the owner through
     * MakeReferenceRequested (InternalSectionXrefAction), which
     * gives it an anchor when it has none and asks the form.
     * Nothing is picked without a document, or when the document
     * has no sections.
     */
    void InsertInternalSectionReference();

    /**
     * @brief Picks a non-section internal target and asks the owner to cite it.
     *
     * The document's figures and tables in document order, by
     * title and kind with the outline number in front when the
     * target has one, exactly the way Section... lists sections:
     * a QInputDialog::getItem picker, not a submenu. Sections
     * stay under Section... and are not listed here. The picked
     * target goes to the owner through MakeReferenceRequested
     * (InternalSectionXrefAction), which gives it an anchor when
     * it has none and asks the form. Nothing is picked without a
     * document, or when the document has no non-section targets.
     */
    void InsertInternalTargetReference();

    /**
     * @brief Cites a bibliography reference, whole or in part.
     *
     * Asks in plain language whether to cite the whole document
     * or a section or page in it: the whole document inserts a
     * cross-reference through PickXrefForm and InsertXref, and a
     * section or page inserts a relative reference to it, asking
     * for the section or page number (required) and the display
     * format. The user never picks an element name: the choice
     * writes the right element.
     * @param Anchor The bibliography reference's anchor.
     * @param Highlight The highlighted words, or empty: the live
     *        selection is gone after the add-reference rebuild,
     *        so the caller captures it before asking.
     * @param SelectionStart The first character of the range, or -1.
     * @param SelectionEnd The character after the range, or -1.
     */
    void CiteBibliographyReference(const QString& Anchor,
                                   const QString& Highlight,
                                   int SelectionStart, int SelectionEnd);

    /**
     * @brief Asks for a web address and inserts an external link to it.
     *
     * The address is typed, with an example in the label, and an
     * empty answer is refused; brackets are offered afterwards
     * (none/angle, default none). A selection is wrapped, and
     * without one a bare marker drops at the cursor.
     */
    void InsertWebAddressReference();

    /**
     * @brief Inserts a relative reference to a bibliography entry.
     *
     * A selection is wrapped in the relative reference, and
     * without one a bare marker drops at the cursor. The section
     * is required by the schema, so the caller asks for it and
     * refuses an empty one; displayFormat is written only when
     * it is not the default "of". The range is passed in rather
     * than read from the live cursor: the outline rebuild in the
     * add-reference flow drops the live selection.
     * @param Anchor The bibliography reference's anchor.
     * @param Section The section or page number in that document.
     * @param DisplayFormat The display format: of, comma, parens, bare.
     * @param SelectionStart The first character of the range, or -1.
     * @param SelectionEnd The character after the range, or -1.
     */
    void InsertRelref(const QString& Anchor, const QString& Section,
                      const QString& DisplayFormat,
                      int SelectionStart, int SelectionEnd);

    /**
     * @brief Inserts an external link to a web address.
     *
     * A selection is wrapped in the external link, and without
     * one a bare marker drops at the cursor. Brackets are
     * written only when they are not the default "none". The
     * range is passed in rather than read from the live cursor,
     * as InsertRelref does.
     * @param Target The web address.
     * @param Brackets The brackets: none or angle.
     * @param SelectionStart The first character of the range, or -1.
     * @param SelectionEnd The character after the range, or -1.
     */
    void InsertEref(const QString& Target, const QString& Brackets,
                    int SelectionStart, int SelectionEnd);

    /**
     * @brief Adds a Rename action for the reference under the
     *        click (Bug 514 v2).
     *
     * A reference's visible text is read-only, so it cannot be
     * typed into; this is the way to change it. Nothing is
     * added unless the click lands on a reference.
     * @param Menu The menu being built.
     * @param Pos The click position, in the text edit's coordinates.
     */
    void AddRenameLinkAction(QMenu* Menu, const QPoint& Pos);
    void AddEditIrefAction(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds an "Edit external link..." action for an eref at the click point (Bug 370).
     *
     * Prompts for the target (typed) and brackets (none/angle).
     * Nothing is added unless the click lands on an eref.
     * @param Menu The menu being built.
     * @param Pos The click position, in the text edit's coordinates.
     */
    void AddEditErefAction(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds an "Edit relative reference..." action for a relref at the click point (Bug 373).
     *
     * Prompts for the target (typed), section (required),
     * displayFormat (of/comma/parens/bare), and relative.
     * Nothing is added unless the click lands on a relref.
     * @param Menu The menu being built.
     * @param Pos The click position, in the text edit's coordinates.
     */
    void AddEditRelrefAction(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds an "Edit cross-reference form..." action for an xref at the click point (Bug 381).
     *
     * Reuses PickXrefForm to change only the form
     * (format/sectionFormat/section); the target is left
     * alone. Nothing is added unless the click lands on an xref.
     * @param Menu The menu being built.
     * @param Pos The click position, in the text edit's coordinates.
     */
    void AddEditXrefFormAction(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the "<element> options" submenu for an inline reference at the click point.
     *
     * Inline elements were the one group the attributes menu
     * did not cover. A cross-reference, external link,
     * relative reference, or contact at the click point gains
     * a submenu with Xml:base... and Xml:lang.... A contact
     * gains "Edit contact..." first (Bug 367), opening the
     * contact's name attributes and address editor.
     * @param Menu The menu being built.
     * @param Pos The click position, in the text edit's coordinates.
     */
    void AddInlineAttributeActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Edits one contact's name attributes and address (Bug 367).
     *
     * Opens the "Edit contact" dialog for the contact at the
     * given range: a Contact tab with the anchor, initials,
     * asciiInitials, surname, asciiSurname, fullname, and
     * asciiFullname, and an Address tab with the postal lines,
     * phone, facsimile, email addresses, and uri. Every field
     * is prefilled with its current value; empty clears it. The
     * anchor change goes through AnchorChangeRequested with
     * PartKind "contact", so the owner refuses a cited delete
     * and renames cross-references; it is applied last, after
     * the other changes have synced to the model. xml:base and
     * xml:lang are not in this dialog: the "Contact options"
     * submenu already offers them. Nothing is done when the
     * dialog is cancelled.
     * @param Start The contact's first position, in the editor.
     * @param End The contact's end position, in the editor.
     * @param Entry The contact's entry.
     */
    void EditContact(int Start, int End, const DocTagEntry& Entry);

    /**
     * @brief Adds the sourcecode options submenu when the click
     *        lands on an option marker (Bug 420).
     *
     * The submenu offers the block's settable options, in
     * alphabetical order: the anchor, the markers switch, the
     * name, the src, the type, and the base address and the
     * language. pn is prep-tool assigned and originalSrc is
     * legacy; neither is offered. Nothing is added when the
     * click is not on a marker.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddSourceOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the aside or blockquote options submenu when the
     *        click lands on an option marker (Bugs 360/361).
     *
     * The submenu offers the element's settable options, in
     * alphabetical order: the anchor first, then, for a
     * blockquote, its cite and quotedFrom, then the base address
     * and the language. pn is prep-tool assigned and is never
     * offered. A "Remove aside" or "Remove blockquote" action
     * turns the region back into plain paragraphs. Nothing is
     * added when the click is not on a marker.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddContainerOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the list options submenu when the click lands
     *        on an option marker (Bug 464).
     *
     * The submenu offers the list's settable options: the
     * anchor first, then, for an inline <list>, its style, hang
     * indent, and counter; for a <ul>, its bare and empty
     * switches plus spacing and indent; for an <ol>, its type,
     * start, group, spacing, and indent; for a <dl>, its
     * spacing, newline, and indent. The base address and the
     * language are offered last for a <ul>, <ol>, or <dl>. A
     * deprecated <list> is skipped: its existing menu is left
     * as it stands. pn is prep-tool assigned and is never
     * offered. Nothing is added when the click is not on a
     * marker.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddListOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the "Item options" submenu when the click lands
     *        in a list item (Bug 580).
     *
     * The submenu offers the item's settable attributes, in
     * alphabetical order: the anchor, the base address, and the
     * language. The item under the click is a <dt> (one block),
     * a <dd> (a run of definition blocks), or an <li> (a head
     * block plus its continuations). Each prompt is prefilled
     * with the attribute's current value; empty clears it. The
     * anchor change goes through AnchorChangeRequested with
     * PartKind "item", so the owner refuses a cited delete and
     * renames cross-references. pn is prep-tool assigned, and
     * derivedCounter on an <li> is prep-tool derived; neither
     * is offered. Nothing is added when the click is not in a
     * list item.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddListItemOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the "Text options" submenu when the click lands
     *        in a plain paragraph.
     *
     * The submenu offers the <t> element's settable attributes,
     * in alphabetical order: the anchor, the hang text, the
     * indent, the keep-with-next and keep-with-previous
     * switches, and the base address and the language. Each
     * prompt is prefilled with the attribute's current value,
     * or its schema default when unset (indent "0"); empty
     * clears it, and a value equal to the schema default
     * removes the attribute. The anchor change goes through
     * AnchorChangeRequested with PartKind "t", so the owner
     * refuses a cited delete and renames cross-references. pn
     * is prep-tool assigned and is never offered. Nothing is
     * added when the click is not in a plain paragraph: list,
     * sourcecode, figure, table, and container blocks keep
     * their own menus.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddTextOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the table options submenu when the click lands
     *        on a table option marker (Bug 448).
     *
     * Each part of a table carries its own gear: the table, the
     * head, body, and foot sections, each row, and each cell.
     * The submenu offers the clicked part's settable options:
     * the table offers its anchor, its alignment, its caption,
     * and the base address and language; a section or a row
     * offers its anchor and the base address and language; a
     * cell offers its anchor, its alignment, its span counts,
     * and the base address and language. pn is prep-tool
     * assigned and is never offered. Nothing is added when the
     * click is not on a table marker.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddTableOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds the "Edit figure..." action and the "Figure
     *        options" submenu when the click lands on a figure
     *        (Bug 504).
     *
     * The action opens the figures editor on that figure. The
     * submenu offers the figure's settable attributes, in
     * alphabetical order: the artset anchor and the base address
     * and language (when there is an artset); the visible
     * artwork's align, alt, anchor, height, name, src, type,
     * width, and the base address, language, and space; and,
     * for a <figure>, the figure's own align, alt, anchor,
     * height, src, suppress-title, title, width, and the base
     * address and language. Anchors go through the owner, so a
     * duplicate is refused, a cited delete is refused, and the
     * cross-references move when one changes. pn and
     * originalSrc have no editing UI. Nothing is added when the
     * click is not on a figure.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddFigureOptionsActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Adds one table part's submenu to a gear menu
     *        (Bug 448 v2).
     *
     * One submenu per part: its Anchor... action first, then
     * the part's own options (Align and Caption for a table;
     * Align and the span counts for a cell), then the base
     * address and the language. A combined cell gear calls this
     * once per part it covers, outer part first.
     * @param Menu The menu being built.
     * @param PartKind The part: "table", "thead", "tbody",
     *        "tfoot", "tr", "td", or "th".
     * @param Attributes The part's attributes, for the current
     *        values.
     * @param FirstBlockPos A block of the table.
     */
    void AddTablePartSubmenu(
        QMenu* Menu, const QString& PartKind,
        const QVector<QPair<QString, QString>>& Attributes,
        int FirstBlockPos);

    /**
     * @brief Adds a Spacing submenu to a list options menu
     *        (Bug 464 v2).
     *
     * The spacing values (v3.rng): normal or compact, plus
     * None to remove the attribute. Shared by the <ul>, <ol>,
     * and <dl> menus: all three carry spacing.
     * @param Options The menu to add the submenu to.
     * @param Attributes The list's attributes, for the current
     *        value.
     * @param FirstBlockPos The position of the list's first
     *        block.
     */
    void AddSpacingActions(
        QMenu* Options,
        const QVector<QPair<QString, QString>>& Attributes,
        int FirstBlockPos);

    /**
     * @brief Adds an Align submenu to a table options menu
     *        (Bug 448).
     *
     * The align values (v3.rng): left, center, or right, plus
     * None to remove the attribute. Shared by the table and cell
     * menus: both carry align.
     * @param Options The menu to add the submenu to.
     * @param Attributes The part's attributes, for the current
     *        value.
     * @param FirstBlockPos A block of the table.
     * @param PartKind The part: "table" or "td"/"th".
     */
    void AddTableAlignActions(
        QMenu* Options,
        const QVector<QPair<QString, QString>>& Attributes,
        int FirstBlockPos, const QString& PartKind);

    /**
     * @brief Adds spelling suggestions and dictionary actions
     *        when the click lands on a misspelled word.
     *
     * The suggestions replace the word. "Add to dictionary"
     * offers the personal dictionary (every draft) and the
     * project dictionary (this draft only); "Ignore" accepts
     * the word for this run only. Nothing is added when the
     * click is not on a misspelled word, or when no spell
     * checker is set.
     * @param Menu The menu being built.
     * @param Pos The click position, in viewport coordinates.
     */
    void AddSpellActions(QMenu* Menu, const QPoint& Pos);

    /**
     * @brief Writes one attribute list onto every block of the
     *        sourcecode element starting at a block (Bug 420).
     *
     * Attributes the new list does not carry are dropped from
     * the element, so clearing an option removes its
     * attribute. The markers are refreshed afterwards, so the
     * gear's hover text shows the new options.
     * @param FirstBlockPos The position of the element's first block.
     * @param Attributes The attribute list to write.
     */
    void ApplySourceAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto every block of the
     *        list starting at a block (Bug 464).
     *
     * Attributes the new list does not carry are dropped from
     * the list, so clearing an option removes its attribute.
     * A style change re-labels the list, so the list object's
     * display format is restamped too. The markers are
     * refreshed afterwards, so the gear's hover text shows the
     * new options.
     * @param FirstBlockPos The position of the list's first block.
     * @param Attributes The attribute list to write.
     */
    void ApplyListAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto every block of the
     *        aside or blockquote starting at a block (Bugs 360/361).
     *
     * Attributes the new list does not carry are dropped from
     * the element, so clearing an option removes its
     * attribute. The markers are refreshed afterwards, so the
     * gear's hover text shows the new options.
     * @param FirstBlockPos The position of the element's first block.
     * @param Attributes The attribute list to write.
     */
    void ApplyContainerAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto the table itself
     *        (Bug 448).
     *
     * The table's attributes live in the payload carried by
     * every block of the table, so all of them are restamped.
     * Attributes the new list does not carry are dropped from
     * the table, so clearing an option removes its attribute.
     * The markers are refreshed afterwards, so the gear's hover
     * text shows the new options.
     * @param FirstBlockPos A block of the table.
     * @param Attributes The attribute list to write.
     */
    void ApplyTableAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto one section of a
     *        table (Bug 448).
     *
     * The section's attributes live in the payload carried by
     * every block of the table, so all of them are restamped.
     * Attributes the new list does not carry are dropped from
     * the section, so clearing an option removes its attribute.
     * The markers are refreshed afterwards.
     * @param FirstBlockPos A block of the table.
     * @param Section The section: "thead", "tbody", or "tfoot".
     * @param Attributes The attribute list to write.
     */
    void ApplyTableSectionAttributes(
        int FirstBlockPos, const QString& Section,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto one row of a table
     *        (Bug 448).
     *
     * The row's attributes live in its mark in the payload
     * carried by every block of the table, so all of them are
     * restamped. Attributes the new list does not carry are
     * dropped from the row, so clearing an option removes its
     * attribute. The markers are refreshed afterwards.
     * @param FirstBlockPos The first cell's first block of the row.
     * @param Attributes The attribute list to write.
     */
    void ApplyTableRowAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Writes one attribute list onto one cell of a table
     *        (Bug 448).
     *
     * The cell's attributes live in the cell property on the
     * cell's first block, so only that block is restamped. The
     * cell's alignment is also applied to the cell's blocks, so
     * the alignment shows at once. Attributes the new list does
     * not carry are dropped from the cell, so clearing an option
     * removes its attribute. The markers are refreshed afterwards.
     * @param FirstBlockPos The cell's first block.
     * @param Attributes The attribute list to write.
     */
    void ApplyTableCellAttributes(
        int FirstBlockPos,
        const QVector<QPair<QString, QString>>& Attributes);

    /**
     * @brief Asks for the attributes a tag needs when inserted.
     *
     * Cross-references, external links, and relative links ask for
     * a target; an index entry asks for its item and an optional
     * sub-item; a vertical space asks for its blank-line count.
     * The prompt repeats until an answer is given or the user
     * cancels. Other tags need nothing.
     * @param Name The tag name.
     * @param Entry Filled with the tag name and its attributes.
     * @return False when the user cancelled.
     */
    bool PromptForTag(const QString& Name, DocTagEntry& Entry,
                      const QString& Prefill = QString());

    /**
     * @brief Inserts an empty tag, a list, or a contact at the cursor.
     * @param Name The tag name.
     */
    void InsertTag(const QString& Name);

    /**
     * @brief Turns paragraphs into a section-level list, or starts
     *        one at the cursor.
     *
     * With paragraphs selected, each becomes an item of the new
     * list; without a selection, the paragraph at the cursor
     * becomes the first item. A definition list adds an empty
     * definition block after each term block.
     * @param Kind The list element name: ul, ol, or dl.
     */
    void InsertBlockList(const QString& Kind);

    /**
     * @brief Turns the touched list of one kind back into paragraphs.
     * @param Kind The list element name: list, ul, ol, or dl.
     */
    void RemoveBlockList(const QString& Kind);

    /**
     * @brief Applies a list kind, or removes it when the cursor or
     *        selection already touches that kind.
     *
     * The list buttons above the text use this, so a button works
     * like Word's: click to apply, click again to take it off.
     * @param Kind The list element name: ul, ol, or dl.
     */
    void ToggleBlockList(const QString& Kind);

    /**
     * @brief Turns paragraphs into a sourcecode block, or starts
     *        one at the cursor.
     *
     * With paragraphs selected, each becomes a line of the new
     * block; without a selection, the paragraph at the cursor
     * becomes its first line. Tags and markers are stripped:
     * code holds literal text only. The new block carries no
     * attributes.
     */
    void InsertSourceCode();

    /**
     * @brief Turns the touched sourcecode blocks back into
     *        paragraphs, one paragraph per line.
     */
    void RemoveSourceCode();

    /**
     * @brief Inserts an aside at the cursor (Bug 360).
     *
     * The Blocks menu's Aside action: an empty aside is
     * started, with the cursor in its first paragraph, so the
     * content is typed first. The new aside carries no
     * attributes. Nothing happens where the cursor touches a
     * list, a sourcecode block, a figure, a table, or another
     * aside or blockquote.
     */
    void InsertAside();

    /**
     * @brief Inserts a blockquote at the cursor (Bug 361).
     *
     * The Blocks menu's Blockquote action: an empty blockquote
     * is started, with the cursor in its first paragraph, so
     * the content is typed first. The new blockquote carries no
     * attributes. Nothing happens where the cursor touches a
     * list, a sourcecode block, a figure, a table, or another
     * aside or blockquote.
     */
    void InsertBlockquote();

    /**
     * @brief Turns the touched aside or blockquote back into
     *        plain paragraphs, one paragraph per child <t>.
     */
    void RemoveContainer();

    /**
     * @brief Inserts an XML comment at the cursor.
     *
     * The Blocks menu's Comment action: "<!-- -->" appears in
     * italics at the insertion point, with the cursor at the
     * space in the middle, so the comment can be typed. When
     * the cursor sits in a code or artwork block, the block is
     * stopped first, so the comment lands after it as a real
     * comment instead of literal text inside the block.
     * Nothing happens where the cursor touches a table: a
     * comment inside a cell or a caption keeps the whole table
     * preserved, so no comment is offered there.
     */
    void InsertComment();

    /**
     * @brief Turns paragraphs into an artwork block, or starts
     *        one at the cursor.
     *
     * With paragraphs selected, each becomes a line of the new
     * block; without a selection, the paragraph at the cursor
     * becomes its first line. Tags and markers are stripped:
     * artwork holds literal text only. The new block carries
     * type "ascii-art".
     */
    void InsertArtwork();

    /**
     * @brief Turns paragraphs into a figure, or starts one at
     *        the cursor.
     *
     * A caption block is added before the artwork lines, and
     * the cursor is left in it, so the caption is typed first.
     * The figure starts with one ascii-art version and an
     * empty caption.
     */
    void InsertFigure();

    /**
     * @brief Opens the figures editor on the figure at the
     *        cursor (Bug 504).
     *
     * The dialog edits the figure's artwork, caption, anchor,
     * and tag list as one pop-up. On OK the figure is updated
     * in place and its tag list is written as a <dl> below the
     * figure, grouped by comments carrying the figure's
     * anchor; on Cancel nothing changes. The anchor change
     * goes through FigureAnchorChangeRequested, so the owner
     * refuses a duplicate or a cited delete and renames the
     * cross-references when it changes.
     */
    void EditFigure();

    /**
     * @brief Turns the touched figure regions back into
     *        paragraphs: the caption becomes a plain paragraph
     *        and the artwork lines become plain paragraphs, one
     *        per line.
     *
     * Every version goes with the figure. Removing a figure
     * holding a version kept only in the document asks first:
     * there is no other copy of such a version, and the removal
     * cannot be recovered. A version included from a file needs
     * no question, because the file still holds a copy.
     */
    void RemoveFigure();

    /**
     * @brief Asks for a table's size and inserts one at the cursor.
     *
     * The Blocks menu's Table action, a one-shot insert: it
     * asks for the number of body rows and columns, and whether
     * a header row and a footer row are wanted, then inserts a
     * caption block over a grid, and leaves the cursor in the
     * empty caption, so the caption is typed first. The new
     * table carries no attributes. Nothing happens where the
     * cursor touches a list, a sourcecode block, a figure, or
     * a table.
     */
    void InsertTable();

    /**
     * @brief Inserts a row above the cursor's row, in its section.
     *
     * The new row takes the section of the cursor's row, and
     * its cells take the header flag of that section. The
     * cursor moves to the new row's first cell.
     */
    void InsertTableRowAbove();

    /**
     * @brief Inserts a row below the cursor's row, in its section.
     *
     * The new row takes the section of the cursor's row, and
     * its cells take the header flag of that section. The
     * cursor moves to the new row's first cell.
     */
    void InsertTableRowBelow();

    /**
     * @brief Deletes the cursor's row.
     *
     * The last body row cannot be deleted: a table always keeps
     * a body. Deleting the only header row removes the header
     * section. The cursor moves to the row taking its place.
     */
    void DeleteTableRow();

    /**
     * @brief Inserts a column to the left of the cursor's column.
     *
     * The new cells take the header flag of their row's
     * section. The cursor moves to the new column's cell in
     * the cursor's row.
     */
    void InsertTableColumnLeft();

    /**
     * @brief Inserts a column to the right of the cursor's column.
     *
     * The new cells take the header flag of their row's
     * section. The cursor moves to the new column's cell in
     * the cursor's row.
     */
    void InsertTableColumnRight();

    /**
     * @brief Deletes the cursor's column.
     *
     * The last column cannot be deleted. The cursor moves to
     * the column taking its place.
     */
    void DeleteTableColumn();

    /**
     * @brief Sets the number of body rows, leaving the header
     *        and footer sections untouched.
     *
     * Asks for the count, showing the current one. Growing
     * appends empty rows at the end of the body; shrinking
     * removes rows from the end of the body, one at a time.
     * The count never goes below one body row.
     */
    void SetTableBodyRowCount();

    /**
     * @brief Sets the number of columns of the whole grid.
     *
     * Asks for the count, showing the current one. Growing
     * appends empty columns at the right; shrinking removes
     * columns from the right, one at a time. The count never
     * goes below one column.
     */
    void SetTableColumnCount();

    /**
     * @brief Toggles the header section on or off.
     *
     * Toggling on adds one header row of header cells at the
     * top of the grid; toggling off removes the header rows.
     * No question is asked: the change is one edit-block step,
     * so one Undo restores the section.
     */
    void ToggleTableHeaderRow();

    /**
     * @brief Toggles the footer section on or off.
     *
     * Toggling on adds one footer row of plain cells at the
     * bottom of the grid; toggling off removes the footer
     * rows. No question is asked: the change is one edit-block
     * step, so one Undo restores the section.
     */
    void ToggleTableFooterRow();

    /**
     * @brief Merges the selected cells into one.
     *
     * The selection must span two or more cells of one table.
     * The merged cell keeps the top-left cell's text, header
     * flag, and kept attributes; the other cells' text joins
     * it, and their kept attributes are dropped.
     */
    void MergeTableCells();

    /**
     * @brief Splits the cursor's spanned cell back to single cells.
     *
     * The cell's text stays in the top-left cell, and the other
     * cells start empty. The header flag is copied to every new
     * cell; the kept attributes stay on the top-left cell only.
     */
    void SplitTableCell();

    /**
     * @brief Turns the touched table back into paragraphs: the
     *        caption becomes a plain paragraph, and each cell
     *        becomes a plain paragraph, in row order.
     *
     * Removing a table asks first: the table is kept only in
     * this document, there is no other copy of it, and the
     * removal cannot be recovered.
     */
    void RemoveTable();

    /**
     * @brief Inserts a row above or below the cursor's row, in
     *        its section.
     * @param Above True for above the cursor's row, false for
     *        below it.
     */
    void InsertTableRow(bool Above);

    /**
     * @brief Inserts a column to the left or right of the
     *        cursor's column.
     * @param Left True for left of the cursor's column, false
     *        for right of it.
     */
    void InsertTableColumn(bool Left);

    /**
     * @brief Handles a press of the Blocks button itself.
     *
     * With a kind picked from the menu, the press toggles that
     * kind; with the cursor in a block, it stops that block.
     * With no kind picked, the press opens the menu: the
     * button has no default (Bug 444).
     */
    void OnBlocksButtonClicked();

    /**
     * @brief Starts a sourcecode block, or stops it when the
     *        cursor or selection already touches one.
     *
     * The Blocks menu uses this, so picking a kind starts its
     * block and picking it again stops it. Nothing happens
     * where the cursor touches a list or a figure.
     */
    void ToggleSourceCode();

    /**
     * @brief Starts an artwork block, or stops it when the
     *        cursor or selection already touches a figure.
     *
     * Nothing happens where the cursor touches a list or a
     * sourcecode block.
     */
    void ToggleArtwork();

    /**
     * @brief Starts a figure, or stops it when the cursor or
     *        selection already touches a figure.
     *
     * Nothing happens where the cursor touches a list or a
     * sourcecode block.
     */
    void ToggleFigure();

    /**
     * @brief Stops a sourcecode block: the cursor moves to a new
     *        plain paragraph after the block, which stays code.
     *
     * Stopping never changes the code itself, not even a blank
     * line at its end: code keeps every line it was given. The
     * Remove action is what turns code back into paragraphs.
     * Nothing happens when the cursor itself sits outside a
     * code block.
     */
    void StopSourceCode();

    /**
     * @brief Stops a figure: the cursor moves to a new plain
     *        paragraph after the region, which stays a figure.
     *
     * Stopping never changes the figure itself. The Remove
     * action is what turns a figure back into paragraphs.
     * Nothing happens when the cursor itself sits outside a
     * figure region.
     */
    void StopFigure();

    /**
     * @brief Exits the block the cursor is in: the block stays,
     *        and the cursor moves to a plain paragraph after it.
     *
     * The Blocks menu's Blocks item, and the Blocks button
     * pressed in a table or a list, call this. It finds the
     * last block of the run the cursor is in - a sourcecode
     * element, a figure region, an aside or blockquote, a
     * list, or a table frame - and lands the cursor in the
     * plain paragraph after it, making one when there is none.
     * A selection exits from its end. Nothing happens when
     * the cursor itself sits in plain text.
     */
    void ExitBlock();

    /**
     * @brief Shows on the list and Blocks buttons what the
     *        cursor is in, names the Blocks button for the
     *        kind of block the cursor is in, and fills the version picker
     *        when the cursor sits in a figure holding several
     *        versions.
     */
    void UpdateBlockButtons();

    /**
     * @brief Keeps typing after a link plain: when the caret
     *        lands just after a link, its format loses the link
     *        tag, so the next typed text is plain text and not
     *        more of the link. Inside a link the caret is left
     *        alone, so editing the link text still extends it.
     */
    void OnCaretMoved();

    /**
     * @brief Wraps the selection in a tag.
     * @param Name The tag name.
     */
    void WrapSelection(const QString& Name);

    /**
     * @brief Removes a tag from the selection, or from the run of
     *        text around the cursor when nothing is selected.
     * @param Name The tag name.
     */
    void RemoveTag(const QString& Name);

    /**
     * @brief Removes the marker at the cursor, or every marker in
     *        the selection.
     */
    void RemoveMarker();

    /**
     * @brief Changes the tag stacks over a character range.
     *
     * When Entry is given, its tag is added to every stack in the
     * range that does not already hold it and where the schema
     * allows it to nest; when Entry is null, the tag is removed
     * from every stack in the range. Marker characters keep their
     * markers either way.
     * @param Start The first character position.
     * @param End The position after the last character.
     * @param Name The tag name.
     * @param Entry The tag entry to add, or nullptr to remove.
     */
    void ChangeStacks(int Start, int End, const QString& Name,
                      const DocTagEntry* Entry);

    /**
     * @brief Handles Enter and Shift+Enter in list blocks, the
     *        Word way, the code keys in sourcecode and artwork
     *        blocks, and the read-only placeholder of an SVG
     *        version.
     *
     * Enter starts the next item, or the next part of a
     * definition entry; Shift+Enter adds a paragraph to the
     * same item or definition. A definition list has no list
     * object, so the edit's own Enter handling cannot end it
     * the way it ends a bulleted or numbered list: Enter in an
     * empty term turns the block plain instead. A continuation
     * paragraph of a bulleted or numbered list sits outside
     * the list object (Qt would give it its own bullet), so
     * Enter there rebuilds the list with the new item in it.
     * In a sourcecode or artwork block, Enter and Shift+Enter
     * both add a line — Enter never leaves the block, because
     * code and artwork keep every line they are given — and
     * the Tab key inserts spaces, because tabs are prohibited
     * in sourcecode and artwork. Enter in a figure caption
     * moves to the artwork lines, since a caption is one line.
     * In a table cell, Enter inserts a line break, since a cell
     * holds one paragraph, and Tab moves to the next cell;
     * Enter in a table caption moves to the first cell. A key
     * that would replace a selection crossing a table boundary
     * is swallowed, since Qt would delete the whole table.
     * In an SVG placeholder block, keys that would change the
     * text are swallowed, so the preserved artwork cannot be
     * typed in; navigation and copying still work.
     * @param Watched The object the event is for.
     * @param Event The event.
     * @return True when the event was handled here.
     */
    bool eventFilter(QObject* Watched, QEvent* Event) override;

    /**
     * @brief Shows the read-only source line hint, once per line.
     *
     * The <Src=...> line of a src-only sourcecode block cannot be
     * typed in. When a key is swallowed there, this pop-up tells
     * the writer why and where to type instead. It shows at most
     * once for a line: further keys on the same line are swallowed
     * silently, so holding a key down does not stack dialogs.
     * @param BlockPos The position of the block the hint is about.
     */
    void ShowSrcPlaceholderHint(int BlockPos);

    /**
     * @brief Shows the read-only reference hint once per link
     *        (Bug 514 v2).
     *
     * A reference's visible text is read-only: typing or
     * deleting inside it breaks the reference, so the key is
     * swallowed and this says to right-click and Rename
     * instead. Shown once per link, so holding a key down does
     * not stack dialogs.
     * @param LinkStart The link's first character.
     */
    void ShowLinkReadOnlyHint(int LinkStart);
    void ShowIrefReadOnlyHint(int IrefStart);

    /**
     * @brief The hover text for a cross-reference, resolved to
     *        the section, figure, or table it points at (Bug 515).
     *
     * The anchor is stable and does not change when sections
     * are renumbered, so a hover that only shows the anchor
     * ("S10") goes stale when Section 10 becomes Section 11.
     * This resolves the anchor to the target's current number
     * and title ("Cross-reference to Section 11: Versioning
     * and Compatibility"). An anchor that does not point at a
     * section, figure, or table keeps the fallback text.
     * @param At The cursor at the hovered character.
     * @param Fallback The hover text to keep when the anchor
     *        does not resolve.
     * @return The resolved hover text, or the fallback.
     */
    QString ResolvedXrefTip(const QTextCursor& At,
                            const QString& Fallback) const;

    QTabWidget* _Tabs;
    QTextEdit* _TextEdit;
    QPlainTextEdit* _XmlEdit;
    QWidget* _XmlPage;
    QCheckBox* _XmlEditCheck;
    QCheckBox* _XmlFullDocumentCheck;
    QLabel* _XmlPreservedNote;
    // Bug 449: the owner hooks for the Edit XML box, set by the
    // owner. The editor never validates or reloads itself: the
    // owner owns the schema path, the Validate dialog, the
    // document, and the outline. Both run synchronously.
    std::function<DocValidationResult(const QString&, bool)> _XmlValidateText;
    std::function<bool(const QString&, QString&)> _XmlApplyFullDocument;
    // Bug 447: the full-document view is shared by every text
    // editor pane: switching sections or editors does not reset
    // it, and opening a different document turns it off.
    static bool _FullDocumentView;
    // Bug 447: which body this editor is showing, as a kind and
    // a path resolved afresh on every refresh (never a stored
    // tree pointer, which would go stale on a document open).
    BodyParentKind _BodyParentKind = BodyParentKind::None;
    QString _BodyParentPath;
    // Bug 520: true while the XML pane holds edits that have
    // not been applied yet (the Edit XML box is checked and the
    // pane text changed).
    bool _XmlDirty = false;
    // Bug 436: true while the draft is published and this editor
    // is locked read-only. The key filter, the context menu,
    // the block buttons, and the XML Edit XML box all read it.
    bool _ReadOnly = false;
    // Bug 520: true for the section body editor, which may
    // take pasted <section> nodes as subsections; false for
    // the abstract and the settings note.
    bool _AllowSubsections = false;
    QVector<xmlNodePtr> _BodyNodes;
    QVector<DocPreservedItem> _PreservedNodes;
    QPushButton* _BulletedButton;
    QPushButton* _NumberedButton;
    QPushButton* _DefinitionButton;
    QAction* _ExitBlockAction;
    QToolButton* _BlocksButton;
    QComboBox* _VersionPicker;
    QCheckBox* _ShowMarkersCheck;
    QString _BlockKind;
    bool _SettingParagraphs;
    int _SrcPlaceholderHintBlock;
    int _LinkReadOnlyHintPos;
    int _IrefReadOnlyHintPos;
    SpellChecker* _SpellChecker;
    const DocDocument* _Document;
    const BibCache* _BibCache;
    SpellHighlighter* _SpellHighlighter;
};

#endif // DOCEDITOR_TEXTEDITOR_H
