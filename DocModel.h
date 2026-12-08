// Copyright (c) 2026 RiverExplorer LLC
// RiverExplorer is a registered trademark of Douglas Mark Royer.
//
// This software is released under the MIT License.
// See LICENSE.md for the full license text.

/**
 * @file DocModel.h
 * @brief Document model for the InternetDraftsEditor: the draft as a libxml2 tree.
 *
 * A DocDocument owns one libxml2 document and nothing else mirrors
 * XML anymore. Every accessor hands out borrowed node pointers into
 * that tree; the only exceptions are functions whose docs say
 * "caller owns". The tree holds the file's content, including the
 * parts the editor does not model yet, so loading a file and saving
 * it again keeps them in place. Only markup other than a line
 * break inside a title, markup inside an organization or an
 * email, and stray text outside elements at the <rfc> level
 * cannot be kept; ReadXml notes those in HadSkippedContent and
 * SkippedDetails so the user is warned before saving would drop
 * them. A document type declaration, comments, and processing
 * instructions outside <rfc> are kept (Bug 559), as is markup
 * inside a section or reference-list <name> (Bug 560).
 *
 * WriteXml writes RFCXML version 3, valid against the v3.rng schema
 * from the xml2rfc 3.35.0 distribution, with a custom recursive
 * serializer (see DocModel.cpp): block-level elements are
 * pretty-printed at two spaces per depth, mixed-content elements
 * are written inline, so inline markup inside a paragraph keeps
 * its exact spacing. The date written is always the current date:
 * a draft's date stays current until the draft is submitted, and
 * only then is it frozen.
 *
 * @note COMPILE-UNTESTED: this file was written on a machine
 *       without Qt or the libxml2 headers, and has not been
 *       compiled. The libxml2 symbols used are the stable core
 *       API, verified against the libxml2 2.15.4 headers in
 *       Doug's RelatedProjects/include, which are not on this VM.
 */

#ifndef DOCEDITOR_DOCMODEL_H
#define DOCEDITOR_DOCMODEL_H

#include <QString>
#include <QStringList>
#include <QVector>

#include <libxml/tree.h>

/**
 * @brief One preserved body node, with its anchor.
 *
 * AfterNodes is the number of editable body nodes that precede
 * the item: 0 means before the first editable node. When the
 * editable count changes through editing, the item stays after
 * that many editable nodes, or after all of them when fewer are
 * left. Node is borrowed into the document tree, unless stated
 * otherwise.
 */
struct DocPreservedItem
{
    int AfterNodes = 0;        /**< Editable body nodes before this item. */
    xmlNodePtr Node = nullptr; /**< Borrowed, unless stated otherwise. */
};

/**
 * @brief One comment or processing instruction the document holds.
 *
 * Bugs 564/566: the File > Comments and Processing Instructions dialog lists
 * these, so the author can see, edit, add, and remove them. Node and Parent
 * are borrowed into the document tree; the dialog re-enumerates after every
 * change and never holds them across a save or a body rebuild.
 */
struct DocCommentItem
{
    xmlNodePtr Node = nullptr; /**< The comment or PI node, borrowed. */
    xmlNodePtr Parent = nullptr; /**< Its parent element, borrowed (nullptr at document level). */
    bool IsProcessingInstruction = false; /**< True for a PI, false for a comment. */
    int Line = 0;                /**< File line at load, 0 when unknown. */
    QString ContainerLabel;      /**< Where it sits, e.g. "<middle>" or section "Wire Protocol". */
    QString Target;              /**< PI target; empty for a comment. */
    QString Text;                /**< Comment text, or PI data. */
};

/**
 * @brief The published marker carried by a published draft (Bug 436).
 *
 * A published draft holds one XML comment as the first child of
 * <rfc>, whose text names the authors and editors at publish
 * time, the publish date, and the tool versions. The marker is
 * how the editor knows a draft was published, and what it was
 * published as. Authors are the <author> elements of <front>
 * without role="editor", editors are the ones with role="editor",
 * each in file order.
 */
struct DocPublishedInfo
{
    QStringList Authors;       /**< Fullnames, file order, role != editor. */
    QStringList Editors;       /**< Fullnames, file order, role == editor. */
    QString Date;              /**< ISO 8601 with numeric UTC offset. */
    QString DocEditorVersion;  /**< e.g. "1.2.0". */
    QString Xml2rfcVersion;    /**< e.g. "3.35.0", or "unknown". */
};

/**
 * @brief The whole draft document the editor works with.
 *
 * The document IS a libxml2 tree: the draft name, the front matter
 * (title, series info, authors, date, areas, workgroups, keywords,
 * abstract, notes), the middle sections, and the back matter's
 * reference lists all live as nodes in the one owned xmlDocPtr.
 * Copying a DocDocument deep-copies the tree; moving one transfers
 * ownership.
 */
class DocDocument
{
public:
    /**
     * @brief Builds an empty document: no tree is loaded.
     */
    DocDocument();

    /**
     * @brief Deep-copies the document's tree.
     * @param Other The document to copy.
     */
    DocDocument(const DocDocument& Other);

    /**
     * @brief Takes ownership of another document's tree.
     * @param Other The document to move from; left empty.
     */
    DocDocument(DocDocument&& Other) noexcept;

    /**
     * @brief Deep-copies another document's tree over this one.
     * @param Other The document to copy.
     * @return This document.
     */
    DocDocument& operator=(const DocDocument& Other);

    /**
     * @brief Takes ownership of another document's tree.
     * @param Other The document to move from; left empty.
     * @return This document.
     */
    DocDocument& operator=(DocDocument&& Other) noexcept;

    /**
     * @brief Frees the owned tree.
     */
    ~DocDocument();

    /**
     * @brief True when no document is loaded.
     * @return True when the owned tree is null.
     */
    bool IsEmpty() const;

    /**
     * @brief The owned libxml2 document, borrowed.
     * @return The document, or nullptr when empty.
     */
    xmlDocPtr XmlDocument() const;

    /**
     * @brief The <rfc> root element, borrowed.
     * @return The root, or nullptr when absent.
     */
    xmlNodePtr RfcNode() const;

    /**
     * @brief The <front> element, borrowed.
     * @return The front, or nullptr when absent.
     */
    xmlNodePtr FrontNode() const;

    /**
     * @brief The <middle> element, borrowed.
     * @return The middle, or nullptr when absent.
     */
    xmlNodePtr MiddleNode() const;

    /**
     * @brief The <back> element, borrowed.
     * @return The back, or nullptr when absent.
     */
    xmlNodePtr BackNode() const;

    /**
     * @brief The draft name: the docName attribute of <rfc>.
     * @return The draft name, or empty when absent.
     */
    QString DocName() const;

    /**
     * @brief Sets the draft name.
     * @param Name The draft name; an empty name removes the attribute.
     */
    void SetDocName(const QString& Name);

    /**
     * @brief The title text, with <br/> elements removed.
     * @return The title text, trimmed.
     */
    QString Title() const;

    /**
     * @brief The offsets into Title() where a line break sits.
     *
     * A <br/> inside a loaded title is kept as its character
     * offset, so the title stays a single line in the editor
     * and the break writes back in place. Offsets are sorted.
     * @return The break offsets.
     */
    QVector<int> TitleBreaks() const;

    /**
     * @brief Rebuilds the <title> children from text plus breaks.
     * @param Text The title text.
     * @param Breaks The break offsets into Text.
     */
    void SetTitle(const QString& Text, const QVector<int>& Breaks);

    /**
     * @brief The title's abbreviated form: the abbrev attribute of <title>.
     * @return The abbreviated title, or empty when absent.
     */
    QString TitleAbbrev() const;

    /**
     * @brief Sets the title's abbreviated form.
     * @param Abbrev The abbreviated title; empty removes the attribute.
     */
    void SetTitleAbbrev(const QString& Abbrev);

    /**
     * @brief The title's ASCII form: the ascii attribute of <title>.
     * @return The ASCII title, or empty when absent.
     */
    QString TitleAscii() const;

    /**
     * @brief Sets the title's ASCII form.
     * @param Ascii The ASCII title; empty removes the attribute.
     */
    void SetTitleAscii(const QString& Ascii);

    /**
     * @brief The <seriesInfo> children of <front>, borrowed, file order.
     * @return The series info nodes.
     */
    QVector<xmlNodePtr> SeriesInfoNodes() const;

    /**
     * @brief Appends an empty <seriesInfo> to <front>.
     */
    void AddSeriesInfoNode();

    /**
     * @brief Removes one <seriesInfo> node from <front>.
     * @param Index The node to remove; out of range does nothing.
     */
    void RemoveSeriesInfoNode(int Index);

    /**
     * @brief The <link> elements of the document, in file order.
     * @return The <link> children of <rfc>.
     */
    QVector<xmlNodePtr> LinkNodes() const;

    /**
     * @brief Appends an empty <link> to <rfc>, before <front>.
     */
    void AddLinkNode();

    /**
     * @brief Removes one <link> node from <rfc>.
     * @param Index The node to remove; out of range does nothing.
     */
    void RemoveLinkNode(int Index);

    /**
     * @brief The <area> texts of <front>, in file order.
     * @return The areas.
     */
    QStringList Areas() const;

    /**
     * @brief Rebuilds the <area> children of <front>.
     * @param Values The areas, in order.
     */
    void SetAreas(const QStringList& Values);

    /**
     * @brief The <workgroup> texts of <front>, in file order.
     * @return The workgroups.
     */
    QStringList Workgroups() const;

    /**
     * @brief Rebuilds the <workgroup> children of <front>.
     * @param Values The workgroups, in order.
     */
    void SetWorkgroups(const QStringList& Values);

    /**
     * @brief The <keyword> texts of <front>, in file order.
     * @return The keywords.
     */
    QStringList Keywords() const;

    /**
     * @brief Rebuilds the <keyword> children of <front>.
     * @param Values The keywords, in order.
     */
    void SetKeywords(const QStringList& Values);

    /**
     * @brief The <author> children of <front>, borrowed, file order.
     * @return The author nodes.
     */
    QVector<xmlNodePtr> AuthorNodes() const;

    /**
     * @brief Appends a detached <author> node, adopting it.
     * @param Author The detached node to adopt; null does nothing.
     */
    void AddAuthorNode(xmlNodePtr Author);

    /**
     * @brief Removes one <author> node from <front>.
     * @param Index The node to remove; out of range does nothing.
     */
    void RemoveAuthorNode(int Index);

    /**
     * @brief True when text is a published-marker comment (Bug 436).
     *
     * The first line, after trimming leading whitespace, must
     * be exactly "InternetDraftsEditor-Published:". An author's
     * ordinary comment never starts with that line, so it is
     * never mistaken for the marker.
     * @param Text The comment text, without the <!-- --> marks.
     * @return True when the text is a published marker.
     */
    static bool IsPublishedMarkerText(const QString& Text);

    /**
     * @brief Reads a published-marker comment into its fields (Bug 436).
     *
     * The lines after the first are key=value, one per line.
     * Known keys are authors, editors, date, doceditor, and
     * xml2rfc; unknown keys are ignored, so the format stays
     * open-ended. The authors and editors values are the
     * fullnames joined with "; ". On failure Info is left
     * untouched.
     * @param Text The comment text, without the <!-- --> marks.
     * @param Info The parsed fields, on success.
     * @return True when the text is a published marker.
     */
    static bool ParsePublishedMarker(const QString& Text,
                                     DocPublishedInfo& Info);

    /**
     * @brief Builds the text of a published-marker comment (Bug 436).
     *
     * The text is the marker first line followed by one
     * key=value line per field, in the order authors, editors,
     * date, doceditor, xml2rfc. Both name lines are always
     * written; editors is empty when there are no editors. An
     * empty Date takes the current local date-time with its
     * numeric UTC offset, an empty DocEditorVersion takes the
     * application version, and an empty Xml2rfcVersion takes
     * "unknown". A value never contains "--", which XML forbids
     * inside a comment: any "--" in a value is collapsed to a
     * single "-".
     * @param Info The fields to write.
     * @return The comment text, without the <!-- --> marks.
     */
    static QString BuildPublishedMarkerText(const DocPublishedInfo& Info);

    /**
     * @brief True when the document holds a published marker (Bug 436).
     *
     * The marker is a comment child of <rfc> whose text is a
     * published marker; it is normally the first child, and it
     * is found wherever it sits directly under <rfc>.
     * @return True when a published marker is present.
     */
    bool HasPublishedMarker() const;

    /**
     * @brief Reads the document's published marker (Bug 436).
     * @param Info The marker fields, on success.
     * @return True when a marker is present; false leaves Info untouched.
     */
    bool PublishedMarkerInfo(DocPublishedInfo& Info) const;

    /**
     * @brief Adds the published marker as the first child of <rfc> (Bug 436).
     *
     * The comment goes before the first non-whitespace child
     * of <rfc>, so it stays ahead of <front>. Refuses when a
     * marker is already present, so the marker is never
     * duplicated, and when there is no <rfc> element.
     * @param Info The fields to write.
     * @return True when the marker was added.
     */
    bool AddPublishedMarker(const DocPublishedInfo& Info);

    /**
     * @brief Removes the document's published marker (Bug 436).
     * @return True when a marker was removed; false when absent.
     */
    bool RemovePublishedMarker();

    /**
     * @brief The fullnames of the <front> authors who are not editors (Bug 436).
     *
     * Every <author> without role="editor", in file order. An
     * author with no fullname contributes nothing.
     * @return The author fullnames.
     */
    QStringList FrontAuthorFullnames() const;

    /**
     * @brief The fullnames of the <front> authors who are editors (Bug 436).
     *
     * Every <author> with role="editor", in file order. An
     * editor with no fullname contributes nothing.
     * @return The editor fullnames.
     */
    QStringList FrontEditorFullnames() const;

    /**
     * @brief The <note> children of <front>, borrowed, file order.
     * @return The note nodes.
     */
    QVector<xmlNodePtr> NoteNodes() const;

    /**
     * @brief Appends a <note> holding one empty <t>.
     * @return The new note, borrowed.
     */
    xmlNodePtr AddNoteNode();

    /**
     * @brief Removes one <note> node from <front>.
     * @param Index The node to remove; out of range does nothing.
     */
    void RemoveNoteNode(int Index);

    /**
     * @brief The editable body child elements of <abstract>, borrowed.
     * @return The abstract body nodes.
     */
    QVector<xmlNodePtr> AbstractBodyNodes() const;

    /**
     * @brief The preserved body child nodes of <abstract>, borrowed.
     * @return The abstract preserved nodes, with anchors.
     */
    QVector<DocPreservedItem> AbstractPreservedNodes() const;

    /**
     * @brief Replaces the <abstract> body, adopting the editable nodes.
     * @param Editable The new editable body nodes, adopted.
     * @param Preserved The preserved nodes, borrowed from this tree.
     */
    void SetAbstractBody(const QVector<xmlNodePtr>& Editable,
                         const QVector<DocPreservedItem>& Preserved);

    /**
     * @brief The <section> children of <middle>, borrowed, file order.
     * @return The top sections.
     */
    QVector<xmlNodePtr> TopSectionNodes() const;

    /**
     * @brief The <section> children of <back> (the appendices),
     *        borrowed, file order. Empty when there is no <back>.
     * @return The appendix sections.
     */
    QVector<xmlNodePtr> BackSectionNodes() const;

    /**
     * @brief The <boilerplate> element under <front>, borrowed.
     * @return The boilerplate, or nullptr when there is none (Bug 565).
     */
    xmlNodePtr BoilerplateNode() const;

    /**
     * @brief The <section> children of <boilerplate>, borrowed, file order.
     *        Empty when there is no boilerplate (Bug 565).
     * @return The boilerplate sections.
     */
    QVector<xmlNodePtr> BoilerplateSectionNodes() const;

    /**
     * @brief Creates the <boilerplate> element under <front>,
     *        with one section named Boilerplate, when there
     *        is none. The existing one is returned unchanged.
     * @return The boilerplate, borrowed, or nullptr when
     *         there is no <front> (Bug 565).
     */
    xmlNodePtr AddBoilerplate();

    /**
     * @brief Removes the <boilerplate> element, when there
     *        is one, with its sections (Bug 565).
     */
    void RemoveBoilerplate();

    /**
     * @brief The appendix letter for a zero-based appendix index:
     *        0 is A, 25 is Z, 26 is AA, and so on.
     * @param Index The zero-based appendix index.
     * @return The letter or letters.
     */
    static QString AppendixLetter(int Index);

    /**
     * @brief Finds a section by its dotted path ("0", "1.2", a
     *        back path "back:0", "back:0.1", or a boilerplate path
     *        "boilerplate:0", "boilerplate:0.1").
     *
     * The path indexes into the top sections, then into child
     * sections, the same scheme the outline already uses. A path
     * starting with "back:" indexes into the appendix sections
     * instead, and one starting with "boilerplate:" into the
     * boilerplate sections (Bug 565).
     * @param Path The dotted path.
     * @return The section, borrowed, or nullptr when missing.
     */
    xmlNodePtr FindSectionNode(const QString& Path) const;

    /**
     * @brief The <section> children of a section, borrowed, file order.
     * @param Section The section, borrowed; null gives no children.
     * @return The child sections.
     */
    static QVector<xmlNodePtr> ChildSectionNodes(xmlNodePtr Section);

    /**
     * @brief The text of a section's <name> child.
     * @param Section The section, borrowed; null gives empty text.
     * @return The section title, trimmed.
     */
    static QString SectionTitle(xmlNodePtr Section);

    /**
     * @brief Replaces or creates a section's <name> child, as the
     *        first child element.
     * @param Section The section, borrowed.
     * @param Title The new title.
     */
    static void SetSectionTitle(xmlNodePtr Section, const QString& Title);

    /**
     * @brief Builds a detached <section> holding a <name>.
     * @param Title The section title.
     * @return The section; the caller owns it.
     */
    static xmlNodePtr NewSectionNode(const QString& Title);

    /**
     * @brief The editable body child nodes of a section, abstract,
     *        or note, borrowed, file order.
     *
     * Direct child elements except a leading <name> (sections and
     * notes), excluding preserved nodes; comment nodes are
     * included, since the editor models them. Whitespace-only
     * text children are never returned.
     * @param Parent The section, abstract, or note, borrowed.
     * @return The editable body nodes.
     */
    static QVector<xmlNodePtr> BodyNodes(xmlNodePtr Parent);

    /**
     * @brief The plain text of a section's body, as the section
     *        editor shows it (Bug 592).
     *
     * One block per body node, in file order, joined with
     * newlines: paragraphs and list items as their runs, a
     * table as its caption and cells, a figure as its caption
     * and artwork lines, sourcecode as its literal text, and
     * comments as their marker text. Empty cross-references
     * show as their bracketed targets, the way the editor
     * shows them, so a search over this text agrees with a
     * search over the editor's text on whether a term is
     * present. Section titles are not included: a title is
     * not body text.
     * @param Section The section, borrowed; null gives empty text.
     * @return The body text.
     */
    QString SectionBodyText(xmlNodePtr Section) const;

    /**
     * @brief The preserved body child nodes of a section, abstract,
     *        or note, borrowed, with anchors.
     *
     * Preserved is every child node that is not a leading <name>
     * and not editable: unknown elements, non-whitespace stray
     * text nodes, comments at body level that the editor does not
     * model, and anything BodyNodeIsEditable rejects. Child
     * sections are not listed here; RebuildBodyChildren keeps
     * them in place on its own.
     * @param Parent The section, abstract, or note, borrowed.
     * @return The preserved body nodes, with anchors.
     */
    static QVector<DocPreservedItem> PreservedBodyNodes(xmlNodePtr Parent);

    /**
     * @brief True when a body child node is one the editor models.
     *
     * True for a <t> holding inline-only runs, a <ul>, <ol>, or
     * <dl> with structurable items, a <figure>, <artset>, or
     * <artwork> the reader can structure, a <table> the reader
     * can structure, a <sourcecode>, and a comment node.
     * Everything else is preserved.
     * @param Node The node to test, borrowed.
     * @return True when the node is editable.
     */
    static bool BodyNodeIsEditable(xmlNodePtr Node);

    /**
     * @brief Rebuilds a parent's body children from editable and
     *        preserved nodes.
     *
     * Unlinks (does not free) the parent's existing non-<name>
     * child nodes; frees the old editable ones; keeps the old
     * preserved ones and any child sections (they are the tree's
     * own nodes, unlinked then re-linked); inserts the passed
     * editable nodes (adopted) and the preserved nodes
     * (re-linked) interleaved by anchor, clamped to the editable
     * count. A leading <name> child element stays in place.
     * @param Parent The section, abstract, or note, borrowed.
     * @param Editable The new editable nodes, adopted.
     * @param Preserved The preserved nodes, borrowed from this tree.
     */
    static void RebuildBodyChildren(xmlNodePtr Parent,
                                    const QVector<xmlNodePtr>& Editable,
                                    const QVector<DocPreservedItem>& Preserved);

    /**
     * @brief Replaces a section's body, adopting the editable nodes.
     * @param Section The section, borrowed.
     * @param Editable The new editable body nodes, adopted.
     * @param Preserved The preserved nodes, borrowed from this tree.
     */
    void SetSectionBody(xmlNodePtr Section,
                        const QVector<xmlNodePtr>& Editable,
                        const QVector<DocPreservedItem>& Preserved);

    /**
     * @brief Replaces a note's body, adopting the editable nodes.
     * @param Note The note, borrowed.
     * @param Editable The new editable body nodes, adopted.
     * @param Preserved The preserved nodes, borrowed from this tree.
     */
    void SetNoteBody(xmlNodePtr Note,
                     const QVector<xmlNodePtr>& Editable,
                     const QVector<DocPreservedItem>& Preserved);

    /**
     * @brief The <references> children of <back>, borrowed, file order.
     * @return The reference groups.
     */
    QVector<xmlNodePtr> ReferenceGroupNodes() const;

    /**
     * @brief The <references> list at a dotted path, borrowed, or nullptr.
     *
     * A path names a list by its position among its siblings at
     * each level: "0" is the first top-level list, "0.1" the
     * second nested list under it. An empty or invalid path
     * returns nullptr.
     * @param Path The dotted path.
     * @return The list node, or nullptr.
     */
    xmlNodePtr ReferenceGroupAtPath(const QString& Path) const;

    /**
     * @brief Every reference list path, in document order.
     *
     * Top-level lists first, each followed by its nested lists
     * depth-first, so every list the editor can edit is named.
     * @return The dotted paths.
     */
    QStringList ReferenceGroupPaths() const;

    /**
     * @brief The <references> children of a list, borrowed, file order.
     * @param Group The <references> node, borrowed.
     * @return The nested lists.
     */
    static QVector<xmlNodePtr> NestedReferenceGroups(xmlNodePtr Group);

    /**
     * @brief True when a list holds nested lists.
     *
     * A list holds either nested lists or reference entries,
     * never both, so a list with nested lists takes no entries.
     * @param Group The <references> node, borrowed.
     * @return True for a container list.
     */
    static bool ReferenceGroupHasNestedLists(xmlNodePtr Group);

    /**
     * @brief True when a list holds reference entries.
     *
     * A list holds either nested lists or reference entries,
     * never both, so a list with entries takes no nested list.
     * A <referencegroup> child counts as an entry here.
     * @param Group The <references> node, borrowed.
     * @return True for a leaf list.
     */
    static bool ReferenceGroupHasEntries(xmlNodePtr Group);

    /**
     * @brief All child nodes of <back>, borrowed, file order.
     *
     * Elements and non-whitespace text, including comments and
     * anything else the back matter holds; whitespace-only text
     * children are skipped.
     * @return The back children.
     */
    QVector<xmlNodePtr> BackChildNodes() const;

    /**
     * @brief The <reference> children of a group, borrowed, file order.
     * @param Group The <references> node, borrowed.
     * @return The reference entries.
     */
    static QVector<xmlNodePtr> ReferenceEntries(xmlNodePtr Group);

    /**
     * @brief The <referencegroup> children of a list, borrowed, file order.
     *
     * A <referencegroup> is a group of references inside a list,
     * not a list itself: in this codebase "ReferenceGroup" names
     * a <references> list, while this returns the <referencegroup>
     * elements that list holds. The entries inside one such group
     * are read with ReferenceEntries, which returns the
     * <reference> children of any node it is given.
     * @param Group The <references> node, borrowed.
     * @return The reference groups.
     */
    static QVector<xmlNodePtr> ReferenceGroupEntries(xmlNodePtr Group);

    /**
     * @brief The outline label for a reference entry.
     *
     * The anchor, plus " - " plus the title when the title is
     * non-empty; the title alone when the anchor is empty. A
     * display name, when given, stands in place of the anchor:
     * an entry mapped by a displayreference lists under the
     * name readers see, not the anchor they never see.
     * @param Entry The <reference> node, borrowed.
     * @param DisplayName The display name for the entry's anchor,
     *        or empty to use the anchor itself.
     * @return The label.
     */
    static QString ReferenceLabel(xmlNodePtr Entry,
                                  const QString& DisplayName = QString());

    /**
     * @brief The display name for one anchor, from its displayreference.
     *
     * The first mapping for the anchor wins; a mapping with an
     * empty display name counts as no mapping. The reference
     * picker reads this, so the bibliography list shows what
     * the reader sees (TCP for RFC793) instead of the anchor.
     * @param Anchor The reference anchor.
     * @return The "to" value, or empty when no mapping exists.
     */
    QString DisplayNameForAnchor(const QString& Anchor) const;

    /**
     * @brief The distinct texts that cite an anchor.
     *
     * The text contents of the <xref> elements under Root whose
     * target is Anchor, in document order: the words the author
     * tagged when they marked something as a reference. Empty
     * contents are skipped, and a text that appears more than
     * once is listed once.
     * @param Root The tree to walk, borrowed.
     * @param Anchor The anchor the xrefs point at.
     * @return The citing texts, distinct, in document order.
     */
    static QStringList CitedTextsForAnchor(xmlNodePtr Root,
                                           const QString& Anchor);

    /**
     * @brief How many cross-references cite an anchor.
     *
     * Counts the <xref> and <relref> elements under Root whose
     * target is Anchor, with content or without: a reference
     * with any count at all is in use and must not be removed
     * while the citations stand.
     * @param Root The tree to walk, borrowed.
     * @param Anchor The anchor the citations point at.
     * @return The number of citations.
     */
    static int CitationCountForAnchor(xmlNodePtr Root,
                                      const QString& Anchor);

    /**
     * @brief One internal target a cross-reference can point at.
     *
     * Title is the section, figure, or table title as the author
     * sees it; Number is a section's outline number (1, 1.2),
     * empty for figures and tables; Kind names which it is;
     * Anchor is its anchor, which may be empty when the editor
     * has not given it one yet; Node is the element, borrowed.
     */
    struct InternalTarget
    {
        QString Title;
        QString Number;
        QString Kind;
        QString Anchor;
        xmlNodePtr Node;
    };

    /**
     * @brief The sections, figures, and tables a cross-reference can point at.
     *
     * Sections in outline order, then figures and tables in
     * document order. Every target is listed whether or not it
     * already has an anchor: one without an anchor gets one,
     * derived from its title, when it is picked.
     * @return The targets.
     */
    QVector<InternalTarget> InternalTargets() const;

    /**
     * @brief The <xi:include> children of a reference list, borrowed, file order.
     * @param Group The <references> node, borrowed.
     * @return The included references.
     */
    static QVector<xmlNodePtr> ReferenceIncludeNodes(xmlNodePtr Group);

    /**
     * @brief The <xi:include> nodes under this node, borrowed, file order.
     * @param Root The tree to walk, borrowed.
     * @return The included references.
     */
    static QVector<xmlNodePtr> DocumentIncludeNodes(xmlNodePtr Root);

    /**
     * @brief The anchor an included reference carries, from its href.
     *
     * A bibxml href for an RFC names the anchor: reference.RFC.4324.xml
     * carries RFC4324. A bibxml3 href for a draft names it without
     * the draft- prefix or the version: reference.I-D.draft-ietf-foo-13.xml
     * carries I-D.ietf-foo. Any other href gives its file name without the
     * extension, which is the best the editor can tell.
     * @param Href The xi:include href.
     * @return The anchor, or empty when the href names none.
     */
    static QString ReferenceAnchorFromIncludeHref(const QString& Href);

    /**
     * @brief The XInclude namespace on the root, creating it when missing.
     *
     * Reuses an existing namespace with the XInclude URI whatever its
     * prefix; otherwise declares xmlns:xi for it.
     * @param Rfc The <rfc> node, borrowed.
     * @return The namespace, or nullptr when there is no root.
     */
    static xmlNsPtr EnsureXIncludeNamespace(xmlNodePtr Rfc);

    /**
     * @brief True when any element in the tree carries this anchor.
     * @param Root The tree to walk, borrowed.
     * @param Anchor The anchor to look for.
     * @return True when the anchor is already used.
     */
    static bool DocumentHasAnchor(xmlNodePtr Root, const QString& Anchor);

    /**
     * @brief The first element in the tree carrying this anchor (Bug 529).
     *
     * Ctrl+click on a cross-reference follows it: the editor
     * needs the element the anchor belongs to, so it can select
     * it in the outline. The walk is document order, so the
     * first match wins when an anchor is (wrongly) duplicated.
     * @param Root The tree to walk, borrowed.
     * @param Anchor The anchor to look for.
     * @return The element, borrowed, or null when no element carries it.
     */
    static xmlNodePtr FindNodeByAnchor(xmlNodePtr Root,
                                       const QString& Anchor);

    /**
     * @brief Renames the target on every cross-reference pointing at it.
     *
     * When a reference entry's anchor changes, the cross-references
     * that cited it must follow: the old target is replaced with
     * the new one wherever an <xref> carries it. Other reference
     * tags are left alone.
     * @param Root The tree to walk, borrowed.
     * @param OldTarget The target to replace.
     * @param NewTarget The target to put in its place.
     */
    static void RenameXrefTargets(xmlNodePtr Root, const QString& OldTarget,
                                  const QString& NewTarget);

    /**
     * @brief The <author> children of a reference entry's <front>.
     * @param Entry The <reference> node, borrowed.
     * @return The authors, borrowed, file order.
     */
    static QVector<xmlNodePtr> ReferenceAuthors(xmlNodePtr Entry);

    /**
     * @brief One part of a reference entry's <date> element.
     * @param Entry The <reference> node, borrowed.
     * @param Part The part: "day", "month", or "year".
     * @return The attribute value, or empty when absent.
     */
    static QString ReferenceDatePart(xmlNodePtr Entry, const char* Part);

    /**
     * @brief One attribute of an <author> node.
     * @param Author The <author> node, borrowed.
     * @param Name The attribute name.
     * @return The value, or empty when absent.
     */
    static QString AuthorAttribute(xmlNodePtr Author, const char* Name);

    /**
     * @brief Sets one attribute of an <author> node.
     * @param Author The <author> node, borrowed.
     * @param Name The attribute name.
     * @param Value The value; empty removes the attribute.
     */
    static void SetAuthorAttribute(xmlNodePtr Author, const char* Name,
                                   const QString& Value);

    /**
     * @brief The text of an author's <organization> child.
     * @param Author The <author> node, borrowed.
     * @return The organization text, or empty when absent.
     */
    static QString AuthorOrganization(xmlNodePtr Author);

    /**
     * @brief Sets an author's <organization> child text.
     * @param Author The <author> node, borrowed.
     * @param Organization The organization text; empty removes the element.
     */
    static void SetAuthorOrganization(xmlNodePtr Author,
                                      const QString& Organization);

    /**
     * @brief The text of an author's first <email>, <phone>, or <uri>.
     * @param Author The <author> node, borrowed.
     * @param Field The field: "email", "phone", or "uri".
     * @return The field text, or empty when absent.
     */
    static QString AuthorContactField(xmlNodePtr Author, const char* Field);

    /**
     * @brief Sets an author's first <email>, <phone>, or <uri> text.
     * @param Author The <author> node, borrowed.
     * @param Field The field: "email", "phone", or "uri".
     * @param Value The field text; empty removes the element.
     */
    static void SetAuthorContactField(xmlNodePtr Author, const char* Field,
                                      const QString& Value);

    /**
     * @brief The text of one structured <postal> part of an author.
     * @param Author The <author> node, borrowed.
     * @param Part The part: "street", "cityarea", "extaddr", "pobox",
     *        "city", "region", "code", "country", or "sortingcode".
     * @return The part text, or empty when absent.
     */
    static QString AuthorPostalPart(xmlNodePtr Author, const char* Part);

    /**
     * @brief Sets one structured <postal> part of an author.
     *
     * Setting a structured part switches the postal address to
     * the structured form: any <postalLine> children are removed.
     * @param Author The <author> node, borrowed.
     * @param Part The part to set.
     * @param Value The part text; empty removes the element.
     */
    static void SetAuthorPostalPart(xmlNodePtr Author, const char* Part,
                                    const QString& Value);

    /**
     * @brief True when an author's <postal> holds <postalLine>
     *        children before any structured part.
     * @param Author The <author> node, borrowed.
     * @return True when the postal address is written as lines.
     */
    static bool AuthorPostalUsesLines(xmlNodePtr Author);

    /**
     * @brief The <postalLine> texts of an author, in order.
     * @param Author The <author> node, borrowed.
     * @return The line texts.
     */
    static QStringList AuthorPostalLines(xmlNodePtr Author);

    /**
     * @brief Rebuilds an author's <postal> lines.
     *
     * Setting lines switches the postal address to the free-form
     * form: any structured parts are removed.
     * @param Author The <author> node, borrowed.
     * @param Lines The line texts, in order.
     */
    static void SetAuthorPostalLines(xmlNodePtr Author,
                                     const QVector<QString>& Lines);

    /**
     * @brief True when an author holds anything the author form
     *        does not edit.
     *
     * Extra attributes, extra children, extra address children,
     * and extra postal children all count, including a second
     * email, a second street, and kept attributes on the
     * organization, the postal element, and the postal parts.
     * @param Author The <author> node, borrowed.
     * @return True when preserved content exists in the author.
     */
    static bool AuthorHasPreservedContent(xmlNodePtr Author);

    /**
     * @brief Builds a detached <author> from a full name.
     *
     * The surname is the last word; the initials are the first
     * letter of each earlier word, each followed by a dot. A
     * single-word name becomes the surname with no initials.
     * The <organization> and <address>/<email> children are
     * added when non-empty.
     * @param Fullname The author's full name.
     * @param Organization The author's organization.
     * @param Email The author's email address.
     * @return The author; the caller owns it.
     */
    static xmlNodePtr AuthorNodeFromFullname(const QString& Fullname,
                                             const QString& Organization,
                                             const QString& Email);

    /**
     * @brief The surname derived from a full name: its last word.
     * @param Fullname The full name.
     * @return The surname, or empty when the name is empty.
     */
    static QString SurnameFromFullname(const QString& Fullname);

    /**
     * @brief The initials derived from a full name.
     * @param Fullname The full name.
     * @return The initials, or empty for a single-word name.
     */
    static QString InitialsFromFullname(const QString& Fullname);

    /**
     * @brief Builds a detached <t> holding the example abstract text.
     *
     * The text is the abstract from draft-hoffman-rfcexamples,
     * the IETF's RFCXML example document; it says it is an
     * example, so it cannot be mistaken for draft content.
     * @return The <t> element; the caller owns it.
     */
    static xmlNodePtr ExampleAbstractNode();

    /**
     * @brief True when a title is one of the three required section
     *        titles: Introduction, Security Considerations, or IANA
     *        Considerations.
     * @param Title The section title to test.
     * @return True when the title is a required section title.
     */
    static bool IsRequiredSectionTitle(const QString& Title);

    /**
     * @brief True when a title is one of the two recommended
     *        section titles: Privacy Considerations or
     *        Implementation Status.
     * @param Title The section title to test.
     * @return True when the title is a recommended section title.
     */
    static bool IsRecommendedSectionTitle(const QString& Title);

    /**
     * @brief Splits free text into paragraphs on blank lines.
     * @param Text The text to split.
     * @return The paragraphs, with surrounding blank lines removed.
     */
    static QStringList SplitParagraphs(const QString& Text);

    /**
     * @brief Joins paragraphs into free text with blank lines between.
     * @param Paragraphs The paragraphs to join.
     * @return The joined text.
     */
    static QString JoinParagraphs(const QStringList& Paragraphs);

    /**
     * @brief Lists what would keep this document from being a valid
     *        draft: an empty draft name, title, author list, or
     *        section list, or a series info row with no name or
     *        value.
     * @return The problems found, empty when the document is valid.
     */
    QStringList Problems() const;

    /**
     * @brief Lists the literal lines longer than xml2rfc renders
     *        without a warning.
     *
     * xml2rfc never wraps source code or ASCII art, and renders
     * it with a 3-character indent, so a literal line over 69
     * characters draws warning L106 when the draft is rendered.
     * This lists every over-long line in the modeled
     * <sourcecode> blocks and ASCII-art <artwork>, and in the
     * preserved blocks, with its block kind, its section, its
     * file line number (the line number within the block when
     * the block carries no file line), the start of the line's
     * text, and its length. SVG artwork
     * is not listed: it is markup, rendered as an image. Prose
     * is not listed: xml2rfc re-wraps it. This is a warning,
     * not a problem: it does not keep the draft from saving.
     * Bug 547: the file line is read from a fresh parse of the
     * exact text that will be written, not from the model's
     * nodes, whose line numbers are fragment-relative or zero
     * after the text pane rebuilds them. AddAidComment must be
     * the same choice WriteXml will make, so the re-parsed
     * lines match the written file line for line.
     * @param AddAidComment True when the aid comment goes into the
     *        written file, as WriteXml will decide it.
     * @return One description per over-long line, in document
     *         order; empty when no literal line is over-long.
     */
    QStringList LongLiteralLines(bool AddAidComment) const;

    /**
     * @brief True when any part of the document holds preserved content.
     *
     * Derived from PreservedContentDescriptions, so the two can
     * never disagree.
     * @return True when preserved content exists anywhere.
     */
    bool HasPreservedContent() const;

    /**
     * @brief The preserved content in the document, one description per item.
     *
     * This is the single walk behind HasPreservedContent, so the two
     * can never disagree. Each description names the actual content
     * and where it sits, such as "Line 312: comment in <middle>".
     * Bug 561: the Open dialog shows these instead of generic examples.
     * @return The descriptions, in document order; empty when there
     *         is no preserved content.
     */
    QStringList PreservedContentDescriptions() const;

    /**
     * @brief True when the document holds any deprecated element.
     *
     * Derived from DeprecatedItemDescriptions, so the two can
     * never disagree.
     * @return True when a deprecated element exists anywhere.
     */
    bool HasDeprecatedItems() const;

    /**
     * @brief The deprecated elements in the document, one description per item.
     *
     * The set is the editor's own legend list (LegendDialog.cpp:
     * the LegendEntry rows with Deprecated true): facsimile, list,
     * spanx, vspace, postamble, preamble, c, texttable, ttcol,
     * format. Each description names the element and its file line,
     * such as "Line 42: <facsimile> in <address>". The document
     * is freshly loaded when the Open dialog shows these, so a
     * node's line is its file line (as for PreservedContentDescriptions,
     * Bug 561). Doug, 2026-11-29: on open, a document holding
     * deprecated items tells the user and offers to save this list,
     * with line numbers, to a text file; the items cannot be edited
     * but are preserved on save.
     * @return The descriptions, in document order; empty when there
     *         are no deprecated elements.
     */
    QStringList DeprecatedItemDescriptions() const;

    /**
     * @brief The comments and processing instructions in the document.
     *
     * Bugs 564/566: the File > Comments and Processing Instructions dialog
     * lists these, in document order. It covers the same containers the
     * preserved-content walk visits, plus document-level items except the
     * "used as an aid" comment (Bug 505). A comment directly in a section,
     * abstract, or note body is not listed: it is already editable in the
     * text pane. Comments and PIs nested inside a block element are not
     * listed either: the walk never flags them individually.
     * @return The items, in document order; empty when there are none.
     */
    QVector<DocCommentItem> CommentItems() const;

    /**
     * @brief Writes the document as RFCXML version 3.
     *
     * The date written is always the current date. Preserved
     * content is written back in its original position.
     * @param Path The file to write.
     * @param Error Set to the reason when writing fails.
     * @param AddAidComment When true, a comment naming this tool
     *        and its version is written at the top of the file,
     *        before the root element (Bug 505). The caller passes
     *        true only when the tool created or modified the
     *        content, or when the file already carries the
     *        comment (so an unchanged re-save keeps it).
     * @return True when the file was written.
     */
    bool WriteXml(const QString& Path, QString& Error,
                  bool AddAidComment) const;

    /**
     * @brief The full document XML, with one body's live nodes folded in (Bug 447).
     *
     * The whole document is serialised exactly as WriteXml
     * writes it (the XML declaration, the document-level
     * content, the <rfc> element, front, middle, and back), from
     * a deep copy of the tree, so viewing never modifies the
     * document and never marks it changed. The live editable and
     * preserved nodes replace the stored body of Parent in the
     * copy, so the full view shows the current section's
     * unapplied edits the same way the per-section XML tab does:
     * the nodes are built from the text pane as it stands
     * right now, so the full view shows the XML as it is in
     * the editor right now. The live nodes are borrowed and
     * copied, never adopted or freed. No aid
     * comment is added for the view: one already in the file
     * shows as stored, and none is invented. The write defaults
     * are not applied either: the view shows the model as it
     * stands, not what a save would write.
     * @param Parent The section, abstract, or note whose body the
     *        live nodes replace, borrowed from this document;
     *        null gives the stored document as it stands.
     * @param LiveEditable The live editable body nodes, borrowed.
     * @param LivePreserved The live preserved body items, borrowed.
     * @param LiveSections The live pasted <section> nodes, borrowed
     *        (Bug 449): they are appended as children of the copy
     *        parent after the body is rebuilt, the same placement
     *        as pasting subsections into the document, so a
     *        validation of the spliced candidate sees them.
     * @return The full XML text, empty when there is no document.
     */
    QString FullDocumentXml(xmlNodePtr Parent,
                            const QVector<xmlNodePtr>& LiveEditable,
                            const QVector<DocPreservedItem>& LivePreserved,
                            const QVector<xmlNodePtr>& LiveSections = {}) const;

    /**
     * @brief Reads a draft XML file into this document.
     *
     * The modeled subset is carried over as tree nodes, and
     * everything else stays in the tree in its original
     * position, so saving writes it back. Only markup other
     * than a line break inside a title, markup inside an
     * organization or an email, and stray text outside elements
     * at the <rfc> level cannot be kept; those set
     * HadSkippedContent and are named in SkippedDetails.
     * @param Path The file to read.
     * @param Error Set to the reason when reading fails.
     * @return True when the file was read.
     */
    bool ReadXml(const QString& Path, QString& Error);

    /**
     * @brief Reads a draft XML text into this document (Bug 449).
     *
     * The same read as ReadXml, but the document comes from a
     * string in memory instead of a file, so an edited XML tab
     * can be loaded into a throwaway document and checked before
     * it replaces the open one. The text is parsed with
     * xmlReadMemory under the same flags as the file form, and
     * the post-parse body is the shared one: the root must be
     * <rfc>, the aid comment is noted, and the structural pass
     * runs, so HadSkippedContent and SkippedDetails behave
     * exactly as on a file open.
     * @param XmlText The XML text to read.
     * @param Error Set to the reason when reading fails.
     * @return True when the text was read.
     */
    bool ReadXmlText(const QString& XmlText, QString& Error);

    /**
     * @brief Builds the starting document for a new draft.
     *
     * The middle sections are prefilled with Introduction,
     * Terminology, Implementation Status, Privacy
     * Considerations, Security Considerations, IANA
     * Considerations, and Acknowledgements, in that order; the
     * optional ones start with a comment saying what they are
     * for. The abstract is prefilled with the IETF example text.
     * The date is not stored: the writer always writes the
     * current date. The author is built from the given full
     * name, organization, and email, with initials and surname
     * derived from the full name. The category is "std", the
     * intellectual property rights "trust200902", and the
     * submission type "IETF".
     * @param DocName The draft name, used as the file name and the
     *        docName attribute (for example draft-royer-coop-00).
     * @param Title The draft title.
     * @param Fullname The first author's full name.
     * @param Organization The first author's organization.
     * @param Email The first author's email address.
     * @return The starting document.
     */
    static DocDocument NewWithDefaults(const QString& DocName,
                                       const QString& Title,
                                       const QString& Fullname,
                                       const QString& Organization,
                                       const QString& Email);

    /**
     * @brief The first child element of a parent with a given name.
     * @param Parent The parent, borrowed; null gives nullptr.
     * @param Name The element name.
     * @return The child, borrowed, or nullptr when absent.
     */
    static xmlNodePtr ChildElement(xmlNodePtr Parent, const char* Name);

    /**
     * @brief All child elements of a parent with a given name.
     * @param Parent The parent, borrowed; null gives no children.
     * @param Name The element name.
     * @return The children, borrowed, file order.
     */
    static QVector<xmlNodePtr> ChildElements(xmlNodePtr Parent,
                                             const char* Name);

    /**
     * @brief The trimmed text of a parent's first child element.
     * @param Parent The parent, borrowed; null gives empty text.
     * @param Name The element name.
     * @return The text, or empty when the child is absent.
     */
    static QString ChildText(xmlNodePtr Parent, const char* Name);

    /**
     * @brief Sets the text of a parent's first child element.
     *
     * Creates the element, appended last, when missing; an empty
     * text removes the element.
     * @param Parent The parent, borrowed.
     * @param Name The element name.
     * @param Text The new text.
     */
    static void SetChildText(xmlNodePtr Parent, const char* Name,
                             const QString& Text);

    /**
     * @brief The text content of a node (xmlNodeGetContent).
     * @param Node The node, borrowed; null gives empty text.
     * @return The text content.
     */
    static QString NodeText(xmlNodePtr Node);

    /**
     * @brief Sets the text content of a node (xmlNodeSetContent).
     * @param Node The node, borrowed.
     * @param Text The new text.
     */
    static void SetNodeText(xmlNodePtr Node, const QString& Text);

    /**
     * @brief Removes every child of a node, freeing them.
     *
     * The node itself is kept. This is the clearing step for
     * writing runs back into an element: the old children go,
     * and the caller appends the new ones.
     * @param Parent The parent, borrowed; null does nothing.
     */
    static void ClearChildren(xmlNodePtr Parent);

    /**
     * @brief Unlinks a node from its tree and frees it.
     * @param Node The node, borrowed; null does nothing.
     */
    static void RemoveNode(xmlNodePtr Node);

    /**
     * @brief One attribute value of a node (xmlGetProp).
     *
     * A name carrying the "xml:" prefix (xml:base, xml:lang)
     * is read through the namespace-aware xmlGetNsProp: the
     * plain call finds nothing for a prefixed name (Bug 582).
     * @param Node The node, borrowed; null gives empty text.
     * @param Name The attribute name.
     * @return The value, or empty when absent.
     */
    static QString NodeAttribute(xmlNodePtr Node, const char* Name);

    /**
     * @brief Sets one attribute of a node (xmlSetProp).
     *
     * A name carrying the "xml:" prefix (xml:base, xml:lang)
     * is written through the namespace-aware xmlSetNsProp and
     * removed through xmlUnsetNsProp: the plain xmlUnsetProp
     * removes nothing for a prefixed name (Bug 582). An empty
     * value removes the attribute, prefixed or not.
     * @param Node The node, borrowed.
     * @param Name The attribute name.
     * @param Value The value; empty removes the attribute.
     */
    static void SetNodeAttribute(xmlNodePtr Node, const char* Name,
                                 const QString& Value);

    /**
     * @brief True when a node carries an attribute (xmlHasProp).
     *
     * A name carrying the "xml:" prefix (xml:base, xml:lang)
     * is checked through the namespace-aware xmlHasNsProp:
     * the plain call finds nothing for a prefixed name
     * (Bug 582).
     * @param Node The node, borrowed.
     * @param Name The attribute name.
     * @return True when the attribute is present.
     */
    static bool HasNodeAttribute(xmlNodePtr Node, const char* Name);

    /**
     * @brief Appends a new child element to a parent (xmlNewChild).
     * @param Parent The parent, borrowed; null gives nullptr.
     * @param Name The element name.
     * @return The new child, borrowed (owned by the tree once added).
     */
    static xmlNodePtr NewChildElement(xmlNodePtr Parent, const char* Name);

    /**
     * @brief Deep-copies a node (xmlCopyNode, recursive).
     * @param Node The node to copy, borrowed; null gives nullptr.
     * @return The copy; the caller owns it.
     */
    static xmlNodePtr CopyNode(xmlNodePtr Node);

    /**
     * @brief Frees each node in a list and clears the list.
     * @param Nodes The nodes to free; cleared on return.
     */
    static void FreeNodes(QVector<xmlNodePtr>& Nodes);

    /**
     * @brief True when a node is an element with a given local name.
     * @param Node The node, borrowed.
     * @param Name The element name.
     * @return True for a matching element.
     */
    static bool NodeNameEquals(xmlNodePtr Node, const char* Name);

    /**
     * @brief True when a node is a text node holding only XML whitespace.
     * @param Node The node, borrowed.
     * @return True for a whitespace-only text node.
     */
    static bool IsWhitespaceText(xmlNodePtr Node);

    /**
     * @brief Serializes one node with the section-4 serializer.
     *
     * The node is written at depth 0 with no base indentation;
     * a blank <t> writes as an empty string, a comments-only <t>
     * as its bare comments. Used by the XML tab and the list
     * clipboard fragment, which share this serializer.
     * @param Node The node to serialize, borrowed.
     * @return The serialized node, or empty when there is nothing to write.
     */
    static QString SerializeNode(xmlNodePtr Node);

    /**
     * @brief Serializes body nodes plus preserved items, interleaved
     *        by anchor, at depth 0 with no base indentation.
     *
     * Display only, for the XML tab of the text editor.
     * @param Editable The editable body nodes, borrowed.
     * @param Preserved The preserved nodes, borrowed, with anchors.
     * @return The serialized nodes, in file order.
     */
    static QString SerializeBodyNodes(const QVector<xmlNodePtr>& Editable,
                                      const QVector<DocPreservedItem>& Preserved);

    /**
     * @brief Serializes a detached list node as a clipboard fragment.
     * @param Run The <dl>, <ul>, or <ol> node, borrowed.
     * @return The list element, or empty when the node is not a list.
     */
    static QString ListRunToXml(xmlNodePtr Run);

    /**
     * @brief Reads one list node from a clipboard fragment.
     *
     * The fragment must hold a single structurable <dl>, <ul>, or
     * <ol> element; anything else fails.
     * @param Xml The fragment to read.
     * @param Run The list node, on success; the caller owns it.
     * @return True when the fragment held one list node.
     */
    static bool ListRunFromXml(const QString& Xml, xmlNodePtr& Run);

    /**
     * @brief True when ReadXml found content that cannot be kept.
     *
     * Only markup other than a line break inside a title, markup
     * inside an organization or an email, and stray text outside
     * elements at the <rfc> level set this. Saving such a
     * document drops that content; preserved content is not
     * affected. SkippedDetails names each item.
     */
    bool HadSkippedContent = false;

    /**
     * @brief The details ReadXml could not keep, one per skipped item.
     *
     * Each entry names what was dropped and where, such as
     * "Line 42: markup <em> inside a <title> (text kept, markup
     * dropped)". The list is empty when nothing was skipped, so
     * it is empty exactly when HadSkippedContent is false. The
     * Save Draft warning shows these entries so the user can find
     * and correct what saving would drop.
     */
    QStringList SkippedDetails;

    /**
     * @brief True when the file already carries the "used as an
     *        aid" comment (Bug 505).
     *
     * ReadXml sets this when the file's top holds the
     * InternetDraftEditor comment. WriteXml re-writes the
     * comment when it is set, so an unchanged re-save does not
     * strip a marker the tool added on an earlier save.
     */
    bool HasAidComment = false;

private:
    /**
     * @brief Replaces the owned tree, freeing the old one.
     * @param Document The tree to take ownership of, or nullptr.
     */
    void ResetDocument(xmlDocPtr Document);

    /**
     * @brief Adopts a parsed tree as this document, after the structural pass (Bug 449).
     *
     * The shared post-parse body of ReadXml and ReadXmlText: the
     * root must be <rfc>, the aid comment at the top is noted,
     * and the structural pass runs, so content the reader cannot
     * keep is named in HadSkippedContent and SkippedDetails.
     * On success this document owns the tree. On failure the
     * caller still owns it and must free it.
     * @param Parsed The parsed tree; borrowed, adopted on success.
     * @param Error Set to the reason when reading fails.
     * @return True when the tree was adopted.
     */
    bool ReadParsedDocument(xmlDocPtr Parsed, QString& Error);

    /** @brief The owned libxml2 document, or nullptr when empty. */
    xmlDocPtr _Document = nullptr;
};

#endif // DOCEDITOR_DOCMODEL_H
