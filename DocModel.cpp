// Copyright (c) 2026 RiverExplorer LLC
// RiverExplorer is a registered trademark of Douglas Mark Royer.
//
// This software is released under the MIT License.
// See LICENSE.md for the full license text.

/**
 * @file DocModel.cpp
 * @brief Implementation of the draft document model: the draft as a
 *        libxml2 tree.
 *
 * @note COMPILE-UNTESTED: this file was written on a machine
 *       without Qt or the libxml2 headers, and has not been
 *       compiled. The libxml2 symbols used are the stable core
 *       API, verified against the libxml2 2.15.4 headers in
 *       Doug's RelatedProjects/include, which are not on this VM.
 *       Three companions of the listed core functions are used
 *       because the listed functions require them: xmlFree frees
 *       the strings xmlNodeGetContent and xmlGetProp return,
 *       xmlBufferCreate and xmlBufferFree create and free the
 *       xmlBuffer the serializer writes into, xmlBufferAdd
 *       appends to it, xmlDocGetRootElement reads the root
 *       element, xmlNewDoc creates a document, xmlDocSetRootElement
 *       sets its root, xmlNewText creates text nodes, and
 *       xmlNewComment creates comment nodes. No other libxml2
 *       symbol outside the design's core list is used.
 */

#include "DocModel.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <functional>

#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlstring.h>

/**
 * @brief Longest literal line xml2rfc renders without warning
 *        L106 (Bug 458): the 72-character render width less the
 *        3-character indent xml2rfc applies to literal content.
 */
const int MaxLiteralLineLength = 69;

/**
 * @brief The text of an xmlChar string, or empty when null.
 * @param Text The libxml2 string.
 * @return The text as a QString.
 */
static QString TextFromXmlChars(const xmlChar* Text)
{
    if (Text == nullptr) {
        return QString();
    }
    return QString::fromUtf8(reinterpret_cast<const char*>(Text));
}

/**
 * @brief A QString as UTF-8 bytes for a libxml2 call.
 * @param Text The text.
 * @return The UTF-8 bytes.
 */
static QByteArray Utf8Bytes(const QString& Text)
{
    return Text.toUtf8();
}

/**
 * @brief True when a node is an element node.
 * @param Node The node.
 * @return True for an element.
 */
static bool IsElementKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_ELEMENT_NODE;
}

/**
 * @brief True when a node is a text node.
 * @param Node The node.
 * @return True for a text node.
 */
static bool IsTextKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_TEXT_NODE;
}

/**
 * @brief True when a node is a CDATA section node.
 * @param Node The node.
 * @return True for a CDATA section.
 */
static bool IsCdataKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_CDATA_SECTION_NODE;
}

/**
 * @brief True when a node is a comment node.
 * @param Node The node.
 * @return True for a comment.
 */
static bool IsCommentKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_COMMENT_NODE;
}

/**
 * @brief True when a node is a processing instruction node.
 * @param Node The node.
 * @return True for a processing instruction.
 */
static bool IsPiKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_PI_NODE;
}

/**
 * @brief True when a node is an entity reference node.
 * @param Node The node.
 * @return True for an entity reference.
 */
static bool IsEntityRefKind(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_ENTITY_REF_NODE;
}

/**
 * @brief True when an element carries no namespace declarations.
 * @param Node The element.
 * @return True when the element declares no namespaces.
 */
static bool ElementHasNoNsDecls(xmlNodePtr Node)
{
    return Node == nullptr || Node->nsDef == nullptr;
}

/**
 * @brief The child nodes of a parent, in order.
 * @param Parent The parent.
 * @return The children, borrowed.
 */
static QVector<xmlNodePtr> CollectChildren(xmlNodePtr Parent)
{
    QVector<xmlNodePtr> Children;
    if (Parent == nullptr) {
        return Children;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        Children.append(Child);
    }
    return Children;
}

/**
 * @brief Unlinks a node from its tree and frees it.
 * @param Node The node; null does nothing.
 */
static void UnlinkAndFreeNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return;
    }
    xmlUnlinkNode(Node);
    xmlFreeNode(Node);
}

/**
 * @brief Unlinks and frees every child of a node.
 * @param Parent The parent.
 */
static void RemoveAllChildren(xmlNodePtr Parent)
{
    for (xmlNodePtr Child : CollectChildren(Parent)) {
        UnlinkAndFreeNode(Child);
    }
}

/**
 * @brief Tests whether a name is one of the 17 inline elements a <t> holds.
 *
 * The set comes from the <t> content model in v3.rng: bcp14, br,
 * contact, cref, em, eref, iref, list, relref, spanx, strong, sub,
 * sup, tt, u, vspace, xref.
 * @param Name The element name.
 * @return True when the name is one of the 17.
 */
static bool IsInlineElementName(const QString& Name)
{
    static const char* Names[] = {
        "bcp14", "br", "contact", "cref", "em", "eref", "iref", "list",
        "relref", "spanx", "strong", "sub", "sup", "tt", "u", "vspace", "xref"
    };
    for (const char* Known : Names) {
        if (Name == QLatin1String(Known)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tests whether a name is one of the 13 inline elements a
 *        table cell may hold.
 *
 * A cell holds text plus bcp14, br, cref, em, eref, iref,
 * relref, strong, sub, sup, tt, u, and xref. Contact, list,
 * spanx, and vspace are not cell content: a cell holding any
 * of them keeps the whole table preserved.
 * @param Name The element name.
 * @return True for the 13 cell inline names.
 */
static bool IsCellInlineName(const QString& Name)
{
    static const char* Names[] = {
        "bcp14", "br", "cref", "em", "eref", "iref", "relref",
        "strong", "sub", "sup", "tt", "u", "xref"
    };
    for (const char* Known : Names) {
        if (Name == QLatin1String(Known)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tests whether a name is a section-level list element.
 * @param Name The element name.
 * @return True for ul, ol, and dl.
 */
static bool IsBlockListName(const QString& Name)
{
    return Name == QLatin1String("ul") || Name == QLatin1String("ol") ||
           Name == QLatin1String("dl");
}

/**
 * @brief Tests whether a name is any list element.
 * @param Name The element name.
 * @return True for the inline list element and the section-level ones.
 */
static bool IsListElementName(const QString& Name)
{
    return Name == QLatin1String("list") || IsBlockListName(Name);
}

/**
 * @brief Tests whether a name is one of the nine structured postal parts.
 * @param Name The element name.
 * @return True for street, cityarea, extaddr, pobox, city, region,
 *         code, country, and sortingcode.
 */
static bool IsPostalPartName(const QString& Name)
{
    static const char* Names[] = {
        "street", "cityarea", "extaddr", "pobox", "city", "region",
        "code", "country", "sortingcode"
    };
    for (const char* Known : Names) {
        if (Name == QLatin1String(Known)) {
            return true;
        }
    }
    return false;
}

// The acceptance predicates call each other: a list's items hold
// <t> elements, and a <t> may hold an inline list.
static bool TElementConverts(xmlNodePtr Node);
static bool InlineChildrenConvert(xmlNodePtr Node);
static bool RunsHoldListNode(xmlNodePtr Node);
static bool ItemParagraphsConvert(xmlNodePtr Node, bool ForTerm,
                                  int& ParagraphCount);

// LongLiteralLines (Bug 547) serialises exactly as WriteXml does, so
// it calls the write-defaults and serialisation helpers defined near
// WriteXml, below.
static void UpdateWriteDefaults(xmlNodePtr Rfc);
static QString DocumentXmlText(xmlDocPtr Document, bool AddAidComment);

/**
 * @brief Tests whether any descendant element, at any depth, is a list element.
 * @param Node The node to search.
 * @return True when a list element is found below the node.
 */
static bool RunsHoldListNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            if (IsListElementName(TextFromXmlChars(Child->name))) {
                return true;
            }
            if (RunsHoldListNode(Child)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Tests whether any descendant element holds content a
 *        definition term may not hold.
 *
 * A term holds a smaller inline set than a paragraph: no contact,
 * list, spanx, u, or vspace, and no organization or address run.
 * The check is recursive, so forbidden content nested inside an
 * allowed tag is caught too.
 * @param Node The node to search.
 * @return True when forbidden content is found.
 */
static bool RunsHoldTermForbiddenNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("contact") ||
                Name == QLatin1String("list") ||
                Name == QLatin1String("spanx") ||
                Name == QLatin1String("u") ||
                Name == QLatin1String("vspace") ||
                Name == QLatin1String("organization") ||
                Name == QLatin1String("address")) {
                return true;
            }
            if (RunsHoldTermForbiddenNode(Child)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Tests whether the children of an element convert to runs.
 *
 * Text and CDATA children convert as text. Element children
 * holding one of the 17 inline names, or organization/address
 * inside a contact, convert recursively. A list element converts
 * when its items are <t> elements that convert. A comment child
 * converts as a comment run. Processing instructions, entity
 * references, namespace declarations, and any other element name
 * cannot be structured. The empty elements br, vspace, and iref
 * must hold nothing at all. A spanx child is accepted as it
 * stands; the tree keeps it, and no conversion is done here.
 * @param Node The element whose children are tested.
 * @return False when the children cannot be structured.
 */
static bool InlineChildrenConvert(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child) ||
            IsCommentKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child)) {
            return false;
        }
        if (!ElementHasNoNsDecls(Child)) {
            return false;
        }
        QString Name = TextFromXmlChars(Child->name);
        if (Name == QLatin1String("list")) {
            for (xmlNodePtr Item = Child->children; Item != nullptr;
                 Item = Item->next) {
                if ((IsTextKind(Item) || IsCdataKind(Item)) &&
                    DocDocument::IsWhitespaceText(Item)) {
                    continue;
                }
                if (!IsElementKind(Item) ||
                    !DocDocument::NodeNameEquals(Item, "t")) {
                    return false;
                }
                if (!TElementConverts(Item) || RunsHoldListNode(Item)) {
                    return false;
                }
            }
            continue;
        }
        if (IsInlineElementName(Name) ||
            Name == QLatin1String("organization") ||
            Name == QLatin1String("address")) {
            // The empty elements hold nothing: any child at all
            // means the paragraph is kept whole instead.
            if ((Name == QLatin1String("br") ||
                 Name == QLatin1String("vspace") ||
                 Name == QLatin1String("iref")) &&
                Child->children != nullptr) {
                return false;
            }
            if (!InlineChildrenConvert(Child)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

/**
 * @brief Tests whether a <t> element converts to a structured paragraph.
 *
 * The <t> must carry no attributes or namespace declarations: the
 * editor does not edit them, so an attributed paragraph is kept
 * whole as a preserved block, as before. A list stands alone as
 * the whole paragraph: a paragraph mixing a list with other
 * content, or nesting a list inside an element or another list,
 * is kept whole instead. Whitespace-only text around a lone list
 * is layout, not content.
 * @param Node The <t> element.
 * @return False when the paragraph must be kept whole instead.
 */
static bool TElementConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "t") ||
        Node->properties != nullptr || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    if (!InlineChildrenConvert(Node)) {
        return false;
    }
    int ListChildren = 0;
    int SignificantChildren = 0;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child) &&
            DocDocument::NodeNameEquals(Child, "list")) {
            ++ListChildren;
        }
        if (IsElementKind(Child) || IsCommentKind(Child) ||
            ((IsTextKind(Child) || IsCdataKind(Child)) &&
             !DocDocument::IsWhitespaceText(Child))) {
            ++SignificantChildren;
        }
    }
    if (ListChildren > 0) {
        return ListChildren == 1 && SignificantChildren == 1;
    }
    return !RunsHoldListNode(Node);
}

/**
 * @brief True when a <t> element holds no text and no elements.
 *
 * A <t> holding only whitespace text is blank; any element or
 * comment child makes it non-blank.
 * @param Node The <t> element.
 * @return True when the element is blank.
 */
static bool TElementIsBlank(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return true;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child) || IsCommentKind(Child)) {
            return false;
        }
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            !DocDocument::IsWhitespaceText(Child)) {
            return false;
        }
        if (IsPiKind(Child) || IsEntityRefKind(Child)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief True when a <t> element holds only comments, plus blank text.
 *
 * At least one comment child is required, so an empty or blank
 * <t> never counts.
 * @param Node The <t> element.
 * @return True when the element holds only comments.
 */
static bool CommentsOnlyTElement(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    bool HasComment = false;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsCommentKind(Child)) {
            HasComment = true;
            continue;
        }
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        return false;
    }
    return HasComment;
}

/**
 * @brief Tests whether a list item (li, dt, or dd) converts to paragraphs.
 *
 * The item must carry no namespace declarations: the editor does
 * not preserve those. The item MAY carry attributes (a <dt>
 * anchor, for a figure tag list): they ride on the item's blocks
 * through DocListItemProperty and are written back by
 * BuildListNode, so an attributed item converts. An item holding
 * only <t> elements converts to one paragraph per <t> (a term
 * never holds a <t>: the schema allows a term inline content
 * only). Otherwise the item's children convert as inline runs in
 * a single paragraph. Comments, processing instructions, and
 * entity references directly inside an item keep the whole list
 * preserved.
 * @param Node The item element.
 * @param ForTerm True when the item is a definition term, whose
 *        inline set is smaller than a paragraph's.
 * @param ParagraphCount Filled with the paragraph count, on success.
 * @return False when the item cannot be structured.
 */
static bool ItemParagraphsConvert(xmlNodePtr Node, bool ForTerm,
                                  int& ParagraphCount)
{
    ParagraphCount = 0;
    if (!IsElementKind(Node) || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    bool HasT = false;
    bool HasOtherElement = false;
    bool Mixed = false;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            if (DocDocument::NodeNameEquals(Child, "t")) {
                HasT = true;
            } else {
                HasOtherElement = true;
            }
        } else if (IsTextKind(Child) || IsCdataKind(Child)) {
            if (!DocDocument::IsWhitespaceText(Child)) {
                Mixed = true;
            }
        } else {
            return false;
        }
    }
    if (HasT) {
        // <t> children mixed with text or other elements match
        // neither side of the schema's choice: keep preserved.
        if (ForTerm || Mixed || HasOtherElement) {
            return false;
        }
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (!TElementConverts(Child) || RunsHoldListNode(Child)) {
                return false;
            }
            ++ParagraphCount;
        }
        return ParagraphCount > 0;
    }
    if (!InlineChildrenConvert(Node)) {
        return false;
    }
    if (RunsHoldListNode(Node)) {
        return false;
    }
    if (ForTerm && RunsHoldTermForbiddenNode(Node)) {
        return false;
    }
    ParagraphCount = 1;
    return true;
}

/**
 * @brief True when a list item element holds no content.
 *
 * An item holding <t> children is blank when every <t> is blank;
 * an item holding inline content is blank when every child is
 * whitespace text.
 * @param Node The item element.
 * @return True when the item is blank.
 */
static bool ItemNodeIsBlank(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return true;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child) &&
            DocDocument::NodeNameEquals(Child, "t")) {
            if (!TElementIsBlank(Child)) {
                return false;
            }
        } else if (IsElementKind(Child) || IsCommentKind(Child)) {
            return false;
        } else if ((IsTextKind(Child) || IsCdataKind(Child)) &&
                   !DocDocument::IsWhitespaceText(Child)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests whether a <ul>, <ol>, or <dl> element converts to a list.
 *
 * The list element itself may carry attributes: they are kept on
 * the node and written back, since the editor does not edit list
 * options yet. A bulleted or numbered list holds li items; a
 * definition list holds dt/dd pairs. An empty list, a list
 * carrying namespace declarations, a definition term without its
 * definition, and any item the reader cannot structure keep the
 * whole list preserved instead. Comments and processing
 * instructions between items do not block conversion: they stay
 * as children of the list node.
 * @param Node The list element.
 * @return False when the list must be kept whole instead.
 */
static bool ListElementConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (!IsBlockListName(Name)) {
        return false;
    }
    QVector<xmlNodePtr> Children = CollectChildren(Node);
    bool HasContent = false;
    if (Name == QLatin1String("dl")) {
        int At = 0;
        int Pairs = 0;
        while (At < Children.size()) {
            xmlNodePtr Child = Children.at(At);
            if ((IsTextKind(Child) || IsCdataKind(Child)) &&
                DocDocument::IsWhitespaceText(Child)) {
                ++At;
                continue;
            }
            if (IsCommentKind(Child) || IsPiKind(Child)) {
                ++At;
                continue;
            }
            if (!IsElementKind(Child) ||
                !DocDocument::NodeNameEquals(Child, "dt")) {
                return false;
            }
            int TermCount = 0;
            if (!ItemParagraphsConvert(Child, true, TermCount) ||
                TermCount != 1) {
                return false;
            }
            bool TermBlank = ItemNodeIsBlank(Child);
            ++At;
            while (At < Children.size() &&
                   ((IsTextKind(Children.at(At)) ||
                     IsCdataKind(Children.at(At))) &&
                    DocDocument::IsWhitespaceText(Children.at(At)))) {
                ++At;
            }
            while (At < Children.size() &&
                   (IsCommentKind(Children.at(At)) ||
                    IsPiKind(Children.at(At)))) {
                ++At;
                while (At < Children.size() &&
                       ((IsTextKind(Children.at(At)) ||
                         IsCdataKind(Children.at(At))) &&
                        DocDocument::IsWhitespaceText(Children.at(At)))) {
                    ++At;
                }
            }
            if (At >= Children.size()) {
                return false;
            }
            xmlNodePtr Definition = Children.at(At);
            if (!IsElementKind(Definition) ||
                !DocDocument::NodeNameEquals(Definition, "dd")) {
                return false;
            }
            int DefinedCount = 0;
            if (!ItemParagraphsConvert(Definition, false, DefinedCount) ||
                DefinedCount < 1) {
                return false;
            }
            if (!TermBlank || !ItemNodeIsBlank(Definition)) {
                HasContent = true;
            }
            ++Pairs;
            ++At;
        }
        return Pairs > 0 && HasContent;
    }
    for (xmlNodePtr Child : Children) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child) ||
            !DocDocument::NodeNameEquals(Child, "li")) {
            return false;
        }
        int ItemCount = 0;
        if (!ItemParagraphsConvert(Child, false, ItemCount) ||
            ItemCount < 1) {
            return false;
        }
        if (!ItemNodeIsBlank(Child)) {
            HasContent = true;
        }
    }
    return HasContent;
}

/**
 * @brief Tests whether a <name> element converts to caption runs.
 *
 * The caption holds text plus cref, eref, relref, tt, and xref,
 * the inline set the schema allows in a <name>; any other run
 * keeps the whole figure preserved. Attributes and namespace
 * declarations on the <name> keep it preserved too, as for <t>.
 * @param Node The <name> element.
 * @return False when the caption cannot be structured.
 */
static bool CaptionRunsConvert(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "name") ||
        Node->properties != nullptr || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    if (!InlineChildrenConvert(Node)) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child)) {
            return false;
        }
        QString RunName = TextFromXmlChars(Child->name);
        if (RunName == QLatin1String("cref") ||
            RunName == QLatin1String("eref") ||
            RunName == QLatin1String("relref") ||
            RunName == QLatin1String("tt") ||
            RunName == QLatin1String("xref")) {
            continue;
        }
        return false;
    }
    return true;
}

/**
 * @brief Tests whether an <artwork> element converts to one version.
 *
 * An artwork holding an element (an <svg>, in practice) converts
 * as an SVG version: SVG is never edited, only preserved,
 * comments inside included. An artwork holding only text converts
 * as a text version, its text taken exactly as read, line breaks
 * and spacing included, because artwork is literal. A src
 * attribute, a namespace declaration, or an entity reference
 * keeps the whole figure preserved.
 * @param Node The <artwork> element.
 * @return False when the artwork must be kept whole instead.
 */
static bool ArtworkVersionConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "artwork") ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    if (DocDocument::HasNodeAttribute(Node, "src")) {
        return false;
    }
    bool HasElement = false;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            HasElement = true;
        } else if (IsEntityRefKind(Child)) {
            return false;
        } else if (!IsTextKind(Child) && !IsCdataKind(Child) &&
                   !IsCommentKind(Child) && !IsPiKind(Child)) {
            return false;
        }
    }
    if (HasElement) {
        return true;
    }
    return true;
}

/**
 * @brief Tests whether an <artset> element converts to versions.
 *
 * The artset holds artwork elements; whitespace between them is
 * layout, and comments and processing instructions between them
 * are kept as children. An empty artset, a namespace
 * declaration, and anything else keep the whole figure
 * preserved instead.
 * @param Node The <artset> element.
 * @return False when the artset must be kept whole instead.
 */
static bool ArtsetConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "artset") ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    int Versions = 0;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child) ||
            !DocDocument::NodeNameEquals(Child, "artwork") ||
            !ArtworkVersionConverts(Child)) {
            return false;
        }
        ++Versions;
    }
    return Versions > 0;
}

/**
 * @brief Tests whether a <figure>, <artset>, or <artwork> element converts.
 *
 * A figure holds an optional caption, then either one artset or
 * one or more artwork elements; mixing an artset with artwork,
 * a second artset, a caption after the artwork, and a figure
 * with no artwork keep the whole element preserved. Source
 * code, a preamble or postamble, an index entry, a namespace
 * declaration, an entity reference, and any other child keep
 * it preserved too, as does a caption holding runs outside the
 * <name> set.
 * @param Node The element.
 * @return False when the element must be kept whole instead.
 */
static bool FigureElementConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("artwork")) {
        return ArtworkVersionConverts(Node);
    }
    if (Name == QLatin1String("artset")) {
        return ArtsetConverts(Node);
    }
    if (Name != QLatin1String("figure")) {
        return false;
    }
    bool SawName = false;
    bool SawContent = false;
    bool HasArtset = false;
    int Versions = 0;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child)) {
            return false;
        }
        QString ChildName = TextFromXmlChars(Child->name);
        if (ChildName == QLatin1String("name")) {
            if (SawName || SawContent) {
                return false;
            }
            SawName = true;
            if (!CaptionRunsConvert(Child)) {
                return false;
            }
            continue;
        }
        if (ChildName == QLatin1String("artset")) {
            if (HasArtset || SawContent) {
                return false;
            }
            HasArtset = true;
            SawContent = true;
            if (!ArtsetConverts(Child)) {
                return false;
            }
            for (xmlNodePtr Version = Child->children; Version != nullptr;
                 Version = Version->next) {
                if (IsElementKind(Version) &&
                    DocDocument::NodeNameEquals(Version, "artwork")) {
                    ++Versions;
                }
            }
            continue;
        }
        if (ChildName == QLatin1String("artwork")) {
            if (HasArtset) {
                return false;
            }
            SawContent = true;
            if (!ArtworkVersionConverts(Child)) {
                return false;
            }
            ++Versions;
            continue;
        }
        return false;
    }
    return Versions > 0;
}

/**
 * @brief Tests whether the runs under a node hold only cell inline elements.
 *
 * The check recurses through element children, so a nested
 * element outside the cell set rejects the runs too. Comment
 * runs reject them: a comment inside a cell keeps the whole
 * table preserved. List runs reject them: a list is not cell
 * content in this phase.
 * @param Node The node to test.
 * @return True when every run is text or a cell inline element.
 */
static bool CellRunsAreInlineOnlyNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child) ||
            !IsCellInlineName(TextFromXmlChars(Child->name))) {
            return false;
        }
        if (!CellRunsAreInlineOnlyNode(Child)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests whether a <td> or <th> element converts to one table cell.
 *
 * A cell holds inline runs only in this phase: block content is
 * rejected, and content outside the 13-element cell set is
 * rejected by the inline-only check. Comments and processing
 * instructions inside a cell keep the whole table preserved, as
 * do namespace declarations and entity references. The span
 * attributes are modeled as counts, and a span that is not a
 * positive integer keeps the whole table preserved.
 * @param Node The cell element.
 * @return False when the cell must be kept whole instead.
 */
static bool TableCellConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) || !ElementHasNoNsDecls(Node)) {
        return false;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name != QLatin1String("td") && Name != QLatin1String("th")) {
        return false;
    }
    for (xmlAttrPtr Attribute = Node->properties; Attribute != nullptr;
         Attribute = Attribute->next) {
        QString AttributeName = TextFromXmlChars(Attribute->name);
        if (AttributeName == QLatin1String("colspan") ||
            AttributeName == QLatin1String("rowspan")) {
            QByteArray AttributeUtf8 = Utf8Bytes(AttributeName);
            QString Value = DocDocument::NodeAttribute(
                Node, AttributeUtf8.constData());
            bool Ok = false;
            int Span = Value.toInt(&Ok);
            if (!Ok || Span < 1) {
                return false;
            }
        }
    }
    if (!InlineChildrenConvert(Node)) {
        return false;
    }
    return CellRunsAreInlineOnlyNode(Node);
}

/**
 * @brief Tests whether a <tr> element converts to one table row.
 *
 * A row holds one or more <td> or <th> cells, mixed. Whitespace
 * between the cells is layout. Comments and processing
 * instructions between cells keep the whole table preserved.
 * @param Node The row element.
 * @return False when the row must be kept whole instead.
 */
static bool TableRowConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "tr") ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    int Cells = 0;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (!IsElementKind(Child) || !TableCellConverts(Child)) {
            return false;
        }
        ++Cells;
    }
    return Cells > 0;
}

/**
 * @brief Tests whether a <thead>, <tbody>, or <tfoot> element converts.
 * @param Node The section element.
 * @param Expected The section element name.
 * @return False when the section must be kept whole instead.
 */
static bool TableSectionConverts(xmlNodePtr Node, const char* Expected)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, Expected) ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    int Rows = 0;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child) ||
            !DocDocument::NodeNameEquals(Child, "tr") ||
            !TableRowConverts(Child)) {
            return false;
        }
        ++Rows;
    }
    return Rows > 0;
}

/**
 * @brief Reads the span of one table cell: colspan or rowspan, 1 when absent.
 * @param Cell The cell element.
 * @param Name The span attribute name.
 * @return The span.
 */
static int TableCellSpan(xmlNodePtr Cell, const char* Name)
{
    QString Value = DocDocument::NodeAttribute(Cell, Name);
    if (Value.isEmpty()) {
        return 1;
    }
    bool Ok = false;
    int Span = Value.toInt(&Ok);
    return Ok ? Span : 1;
}

/**
 * @brief Tests whether every row of a table spans the same
 *        effective width, counting spans and rowspan continuation.
 *
 * Rows are walked as one grid, header, body, and footer alike:
 * a cell covers its colspan columns for its rowspan rows, and a
 * row's width is the rightmost column any cell or continuation
 * reaches. A table whose rows disagree is ragged, and the grid
 * editor cannot show it, so it stays preserved, whole.
 * @param TableNode The <table> element.
 * @param Width Receives the shared width, when the rows agree.
 * @return False when the rows disagree.
 */
static bool TableGridWidthsAgreeNode(xmlNodePtr TableNode, int& Width)
{
    QVector<int> Remaining;
    Width = -1;
    const char* Sections[] = { "thead", "tbody", "tfoot" };
    for (const char* SectionName : Sections) {
        xmlNodePtr Section = DocDocument::ChildElement(TableNode, SectionName);
        if (Section == nullptr) {
            continue;
        }
        for (xmlNodePtr Row = Section->children; Row != nullptr;
             Row = Row->next) {
            if (!IsElementKind(Row) ||
                !DocDocument::NodeNameEquals(Row, "tr")) {
                continue;
            }
            int Column = 0;
            for (xmlNodePtr Cell = Row->children; Cell != nullptr;
                 Cell = Cell->next) {
                if (!IsElementKind(Cell)) {
                    continue;
                }
                QString CellName = TextFromXmlChars(Cell->name);
                if (CellName != QLatin1String("td") &&
                    CellName != QLatin1String("th")) {
                    continue;
                }
                int Colspan = TableCellSpan(Cell, "colspan");
                int Rowspan = TableCellSpan(Cell, "rowspan");
                while (Column < Remaining.size() && Remaining[Column] > 0) {
                    ++Column;
                }
                while (Remaining.size() < Column + Colspan) {
                    Remaining.append(0);
                }
                for (int c = Column; c < Column + Colspan; ++c) {
                    Remaining[c] = Rowspan;
                }
                Column += Colspan;
            }
            int RowWidth = Column;
            for (int c = 0; c < Remaining.size(); ++c) {
                if (Remaining[c] > 0 && c + 1 > RowWidth) {
                    RowWidth = c + 1;
                }
            }
            if (Width < 0) {
                Width = RowWidth;
            } else if (RowWidth != Width) {
                return false;
            }
            for (int c = 0; c < Remaining.size(); ++c) {
                if (Remaining[c] > 0) {
                    --Remaining[c];
                }
            }
        }
    }
    return Width > 0;
}

/**
 * @brief Tests whether a <table> element converts to a table.
 *
 * A table holds an optional caption, an optional header, one
 * body, and an optional footer, in that order. An index entry
 * keeps the whole table preserved, as for figures, and a second
 * body keeps it preserved too: this phase models one body only.
 * A table with no body, a caption holding runs outside the
 * <name> set, a cell holding block content or content outside
 * the cell set, a comment or processing instruction inside a
 * cell or between cells, a namespace declaration, an entity
 * reference, and a ragged grid keep it preserved too.
 * @param Node The <table> element.
 * @return False when the element must be kept whole instead.
 */
static bool TableElementConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "table") ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    bool SawName = false;
    bool SawHead = false;
    bool SawBody = false;
    bool SawFoot = false;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsElementKind(Child)) {
            return false;
        }
        QString ChildName = TextFromXmlChars(Child->name);
        if (ChildName == QLatin1String("name")) {
            if (SawName || SawHead || SawBody || SawFoot) {
                return false;
            }
            SawName = true;
            if (!CaptionRunsConvert(Child)) {
                return false;
            }
            continue;
        }
        if (ChildName == QLatin1String("iref")) {
            return false;
        }
        if (ChildName == QLatin1String("thead")) {
            if (SawHead || SawBody || SawFoot) {
                return false;
            }
            SawHead = true;
            if (!TableSectionConverts(Child, "thead")) {
                return false;
            }
            continue;
        }
        if (ChildName == QLatin1String("tbody")) {
            if (SawBody || SawFoot) {
                return false;
            }
            SawBody = true;
            if (!TableSectionConverts(Child, "tbody")) {
                return false;
            }
            continue;
        }
        if (ChildName == QLatin1String("tfoot")) {
            if (SawFoot) {
                return false;
            }
            SawFoot = true;
            if (!TableSectionConverts(Child, "tfoot")) {
                return false;
            }
            continue;
        }
        return false;
    }
    if (!SawBody) {
        return false;
    }
    int Width = 0;
    return TableGridWidthsAgreeNode(Node, Width);
}

/**
 * @brief Tests whether a <sourcecode> element converts.
 *
 * A sourcecode element is modeled only when it holds nothing but
 * text: any child element or entity reference keeps the whole
 * element preserved. A src attribute is modeled too, when the
 * element holds no real content: the content lives in a file
 * the editor cannot show, so the editor shows the placeholder
 * for it. Src with real content stays preserved, since src and
 * content cannot go together.
 * @param Node The <sourcecode> element.
 * @return False when the element must be kept whole instead.
 */
static bool SourceCodeElementConverts(xmlNodePtr Node)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, "sourcecode") ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    bool HasSrc = DocDocument::HasNodeAttribute(Node, "src");
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            continue;
        }
        if (!IsTextKind(Child) && !IsCdataKind(Child)) {
            return false;
        }
        if (HasSrc && !DocDocument::IsWhitespaceText(Child)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests whether an <aside> or <blockquote> element converts.
 *
 * A container element is modeled only when it holds nothing but
 * <t> children (and whitespace text): any other block child (a
 * list, figure, table, sourcecode, or a nested blockquote), and
 * any comment or processing instruction child, keeps the whole
 * element preserved. A blockquote in its inline form (bare text
 * and inline runs directly in the blockquote, with no <t>
 * wrapper) also stays preserved. Each <t> child must itself
 * convert, so its runs round-trip through the text pane.
 * @param Node The <aside> or <blockquote> element.
 * @param Name The element name: "aside" or "blockquote".
 * @return False when the element must be kept whole instead.
 */
static bool ContainerElementConverts(xmlNodePtr Node, const char* Name)
{
    if (!IsElementKind(Node) ||
        !DocDocument::NodeNameEquals(Node, Name) ||
        !ElementHasNoNsDecls(Node)) {
        return false;
    }
    // A blockquote holds oneOrMore block children (v3.rng), so
    // one with no <t> child at all is not converted: converting
    // it would show one empty block, and the read-back would
    // drop it as schema-invalid, losing any anchor it carried.
    // An aside holds zeroOrMore, so an empty one converts and
    // reads back as an empty aside when it carries attributes.
    bool HasTChild = false;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            if (!DocDocument::IsWhitespaceText(Child)) {
                return false;
            }
            continue;
        }
        if (!IsElementKind(Child) ||
            !DocDocument::NodeNameEquals(Child, "t") ||
            !TElementConverts(Child)) {
            return false;
        }
        HasTChild = true;
    }
    if (!HasTChild && QString::fromUtf8(Name) == QLatin1String("blockquote")) {
        return false;
    }
    return true;
}

/**
 * @brief Tests whether an <aside> element converts.
 * @param Node The <aside> element.
 * @return False when the element must be kept whole instead.
 */
static bool AsideElementConverts(xmlNodePtr Node)
{
    return ContainerElementConverts(Node, "aside");
}

/**
 * @brief Tests whether a <blockquote> element converts.
 * @param Node The <blockquote> element.
 * @return False when the element must be kept whole instead.
 */
static bool BlockquoteElementConverts(xmlNodePtr Node)
{
    return ContainerElementConverts(Node, "blockquote");
}

bool DocDocument::BodyNodeIsEditable(xmlNodePtr Node)
{
    if (IsCommentKind(Node)) {
        return true;
    }
    if (!IsElementKind(Node)) {
        return false;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("t")) {
        return TElementConverts(Node);
    }
    if (IsBlockListName(Name)) {
        return ListElementConverts(Node);
    }
    if (Name == QLatin1String("figure") ||
        Name == QLatin1String("artset") ||
        Name == QLatin1String("artwork")) {
        return FigureElementConverts(Node);
    }
    if (Name == QLatin1String("table")) {
        return TableElementConverts(Node);
    }
    if (Name == QLatin1String("sourcecode")) {
        return SourceCodeElementConverts(Node);
    }
    if (Name == QLatin1String("aside")) {
        return AsideElementConverts(Node);
    }
    if (Name == QLatin1String("blockquote")) {
        return BlockquoteElementConverts(Node);
    }
    return false;
}

/**
 * @brief The leading <name> child element of a parent, if the first
 *        child element is a <name>.
 * @param Parent The parent.
 * @return The <name> element, or nullptr when the first child
 *         element is not a <name>.
 */
static xmlNodePtr LeadingNameElement(xmlNodePtr Parent)
{
    if (Parent == nullptr) {
        return nullptr;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            return DocDocument::NodeNameEquals(Child, "name") ? Child : nullptr;
        }
    }
    return nullptr;
}

QVector<xmlNodePtr> DocDocument::BodyNodes(xmlNodePtr Parent)
{
    QVector<xmlNodePtr> Nodes;
    if (Parent == nullptr) {
        return Nodes;
    }
    xmlNodePtr KeptName = LeadingNameElement(Parent);
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (Child == KeptName) {
            continue;
        }
        if (BodyNodeIsEditable(Child)) {
            Nodes.append(Child);
        }
    }
    return Nodes;
}

/**
 * @brief True when a node is a list element (Bug 592).
 * @param Node The node; null is not a list.
 * @return True for <dl>, <ul>, and <ol>.
 */
static bool SectionTextIsList(xmlNodePtr Node)
{
    return Node != nullptr && Node->type == XML_ELEMENT_NODE &&
        (DocDocument::NodeNameEquals(Node, "dl") ||
         DocDocument::NodeNameEquals(Node, "ul") ||
         DocDocument::NodeNameEquals(Node, "ol"));
}

/**
 * @brief The text one childless element shows in the editor (Bug 592).
 *
 * Mirrors the editor's marker text: a line break shows its
 * glyph, a vertical space its glyph plus the blank-line
 * count, an empty cross-reference its bracketed target (or
 * its display name when one is mapped), a relative reference
 * its section and target, an external link its address, an
 * index entry its glyph, and anything else its item
 * attribute, or the placeholder glyph when it has none.
 * @param Node The childless element, borrowed.
 * @param Document The document, for display names; null shows
 *        the raw target.
 * @return The marker text.
 */
static QString SectionTextMarker(xmlNodePtr Node,
                                 const DocDocument* Document)
{
    if (Node == nullptr || Node->name == nullptr) {
        return QString();
    }
    QString Name = QString::fromUtf8(
        reinterpret_cast<const char*>(Node->name));
    if (Name == QLatin1String("br")) {
        return QString(QChar(0x23CE));
    }
    if (Name == QLatin1String("vspace")) {
        QString Lines = DocDocument::NodeAttribute(Node, "blankLines");
        if (Lines.isEmpty()) {
            Lines = QStringLiteral("0");
        }
        return QString(QChar(0x2195)) + Lines;
    }
    if (Name == QLatin1String("xref")) {
        QString Target = DocDocument::NodeAttribute(Node, "target");
        if (Target.isEmpty()) {
            return QString(QChar(0xFFFD));
        }
        QString Format = DocDocument::NodeAttribute(Node, "format");
        if (Format == QLatin1String("counter")) {
            return QStringLiteral("[") + Target + QStringLiteral("]");
        }
        QString Section = DocDocument::NodeAttribute(Node, "section");
        if (!Section.isEmpty()) {
            QString SectionFormat =
                DocDocument::NodeAttribute(Node, "sectionFormat");
            if (SectionFormat == QLatin1String("bare")) {
                return QStringLiteral("Section ") + Section;
            }
            return QStringLiteral("Section ") + Section +
                QStringLiteral(" of [") + Target + QStringLiteral("]");
        }
        QString Shown = Target;
        if ((Format.isEmpty() || Format == QLatin1String("default")) &&
            Document != nullptr) {
            QString Display = Document->DisplayNameForAnchor(Target);
            if (!Display.isEmpty()) {
                Shown = Display;
            }
        }
        return QStringLiteral("[") + Shown + QStringLiteral("]");
    }
    if (Name == QLatin1String("relref")) {
        QString Target = DocDocument::NodeAttribute(Node, "target");
        QString Section = DocDocument::NodeAttribute(Node, "section");
        if (Target.isEmpty() || Section.isEmpty()) {
            return QString(QChar(0xFFFD));
        }
        QString DisplayFormat =
            DocDocument::NodeAttribute(Node, "displayFormat");
        if (DisplayFormat == QLatin1String("comma")) {
            return QStringLiteral("[") + Target +
                QStringLiteral("], Section ") + Section;
        }
        if (DisplayFormat == QLatin1String("parens")) {
            return QStringLiteral("[") + Target +
                QStringLiteral("] (Section ") + Section +
                QStringLiteral(")");
        }
        if (DisplayFormat == QLatin1String("bare")) {
            return QStringLiteral("Section ") + Section;
        }
        return QStringLiteral("Section ") + Section +
            QStringLiteral(" of [") + Target + QStringLiteral("]");
    }
    if (Name == QLatin1String("eref")) {
        QString Target = DocDocument::NodeAttribute(Node, "target");
        if (Target.isEmpty()) {
            return QString(QChar(0xFFFD));
        }
        if (DocDocument::NodeAttribute(Node, "brackets") ==
            QLatin1String("angle")) {
            return QStringLiteral("<") + Target + QStringLiteral(">");
        }
        return Target;
    }
    if (Name == QLatin1String("iref")) {
        return QString(QChar(0x24D8));
    }
    QString Item = DocDocument::NodeAttribute(Node, "item");
    Item.replace(QLatin1Char('\n'), QLatin1Char(' '));
    Item.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return Item.isEmpty() ? QString(QChar(0xFFFD)) : Item;
}

/**
 * @brief The runs text of a node's children, as the editor shows it (Bug 592).
 *
 * Mirrors how the editor inserts runs: file line wraps
 * collapse to one space, a bare newline stays a soft break
 * (U+2028), comments show as their marker text, childless
 * elements show as their marker text, and a list nested in
 * the runs shows its items inline, one after another with a
 * space between them. Formatting tags add nothing: bold,
 * italic, and the rest change how the words look, not the
 * words themselves.
 * @param Node The node whose children are read, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The runs text.
 */
static QString SectionTextRuns(xmlNodePtr Node,
                               const DocDocument* Document)
{
    QString Text;
    if (Node == nullptr) {
        return Text;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (Child->type == XML_TEXT_NODE ||
            Child->type == XML_CDATA_SECTION_NODE) {
            QString Shown = DocDocument::NodeText(Child);
            Shown.replace(QStringLiteral("\r\n"), QLatin1String("\n"));
            Shown.replace(QLatin1Char('\r'), QLatin1Char('\n'));
            Shown.replace(
                QRegularExpression(QStringLiteral("[ \\t]*\\n[ \\t]+")),
                QStringLiteral(" "));
            Shown.replace(QLatin1Char('\n'), QChar(0x2028));
            Text += Shown;
        } else if (Child->type == XML_COMMENT_NODE) {
            QString Shown = DocDocument::NodeText(Child);
            Shown.replace(QLatin1Char('\n'), QLatin1Char(' '));
            Shown.replace(QLatin1Char('\r'), QLatin1Char(' '));
            Text += QStringLiteral("<!--") + Shown + QStringLiteral("-->");
        } else if (Child->type != XML_ELEMENT_NODE) {
            continue;
        } else if (DocDocument::NodeNameEquals(Child, "br") ||
                   DocDocument::NodeNameEquals(Child, "vspace") ||
                   DocDocument::NodeNameEquals(Child, "iref") ||
                   (Child->children == nullptr &&
                    !SectionTextIsList(Child))) {
            Text += SectionTextMarker(Child, Document);
        } else if (SectionTextIsList(Child)) {
            for (xmlNodePtr Item = Child->children; Item != nullptr;
                 Item = Item->next) {
                if (Item->type != XML_ELEMENT_NODE) {
                    continue;
                }
                bool HasT = false;
                for (xmlNodePtr Part = Item->children; Part != nullptr;
                     Part = Part->next) {
                    if (Part->type == XML_ELEMENT_NODE &&
                        DocDocument::NodeNameEquals(Part, "t")) {
                        HasT = true;
                        Text += SectionTextRuns(Part, Document);
                    }
                }
                if (!HasT) {
                    Text += SectionTextRuns(Item, Document);
                }
                Text += QLatin1Char(' ');
            }
        } else {
            Text += SectionTextRuns(Child, Document);
        }
    }
    return Text;
}

/**
 * @brief The text of a list node, one block per item (Bug 592).
 *
 * Each item is a block: its <t> children in order, or its
 * runs when it holds none. Blank lines between items stay
 * blank blocks, the way the editor shows them.
 * @param ListNode The <dl>, <ul>, or <ol>, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The list text, blocks joined with newlines.
 */
static QString SectionTextList(xmlNodePtr ListNode,
                               const DocDocument* Document)
{
    QStringList Blocks;
    for (xmlNodePtr Child = ListNode->children; Child != nullptr;
         Child = Child->next) {
        if (Child->type == XML_TEXT_NODE ||
            Child->type == XML_CDATA_SECTION_NODE) {
            QString Text = DocDocument::NodeText(Child);
            if (!Text.trimmed().isEmpty()) {
                continue;
            }
            int Newlines = Text.count(QLatin1Char('\n'));
            int Blanks = Newlines > 1 ? Newlines - 1 : 0;
            for (int i = 0; i < Blanks; ++i) {
                Blocks.append(QString());
            }
            continue;
        }
        if (Child->type != XML_ELEMENT_NODE) {
            continue;
        }
        bool IsItem = DocDocument::NodeNameEquals(Child, "dt") ||
                      DocDocument::NodeNameEquals(Child, "dd") ||
                      DocDocument::NodeNameEquals(Child, "li");
        if (!IsItem) {
            continue;
        }
        bool HasT = false;
        for (xmlNodePtr Part = Child->children; Part != nullptr;
             Part = Part->next) {
            if (Part->type == XML_ELEMENT_NODE &&
                DocDocument::NodeNameEquals(Part, "t")) {
                HasT = true;
                Blocks.append(SectionTextRuns(Part, Document));
            }
        }
        if (!HasT) {
            Blocks.append(SectionTextRuns(Child, Document));
        }
    }
    return Blocks.join(QLatin1Char('\n'));
}

/**
 * @brief The tab-joined text of one table row (Bug 592).
 * @param Row The <tr>, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The row text, cells joined with tabs.
 */
static QString SectionTextTableRow(xmlNodePtr Row,
                                   const DocDocument* Document)
{
    QStringList Cells;
    for (xmlNodePtr Cell = Row->children; Cell != nullptr;
         Cell = Cell->next) {
        if (Cell->type != XML_ELEMENT_NODE ||
            (!DocDocument::NodeNameEquals(Cell, "td") &&
             !DocDocument::NodeNameEquals(Cell, "th"))) {
            continue;
        }
        Cells.append(SectionTextRuns(Cell, Document));
    }
    return Cells.join(QLatin1Char('\t'));
}

/**
 * @brief The text of a table node: caption, then rows (Bug 592).
 *
 * The caption is the first block, then one block per row,
 * cells joined with tabs, the way the editor's plain text
 * lays the table out. Row groups are walked in file order.
 * @param TableNode The <table>, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The table text, blocks joined with newlines.
 */
static QString SectionTextTable(xmlNodePtr TableNode,
                                const DocDocument* Document)
{
    QStringList Blocks;
    xmlNodePtr NameNode = DocDocument::ChildElement(TableNode, "name");
    if (NameNode != nullptr) {
        Blocks.append(SectionTextRuns(NameNode, Document));
    }
    for (xmlNodePtr Part = TableNode->children; Part != nullptr;
         Part = Part->next) {
        if (Part->type != XML_ELEMENT_NODE) {
            continue;
        }
        // Rows live in the row groups only, the way the
        // editor lays the table out: a <tr> straight under
        // <table> is not rendered, so it adds no text here.
        if (!DocDocument::NodeNameEquals(Part, "thead") &&
            !DocDocument::NodeNameEquals(Part, "tbody") &&
            !DocDocument::NodeNameEquals(Part, "tfoot")) {
            continue;
        }
        for (xmlNodePtr Row = Part->children; Row != nullptr;
             Row = Row->next) {
            if (Row->type != XML_ELEMENT_NODE ||
                !DocDocument::NodeNameEquals(Row, "tr")) {
                continue;
            }
            Blocks.append(SectionTextTableRow(Row, Document));
        }
    }
    return Blocks.join(QLatin1Char('\n'));
}

/**
 * @brief True when an <artwork> holds SVG, not text (Bug 592).
 *
 * An artwork with an element child is SVG: the editor shows
 * a placeholder line for it, never its text.
 * @param Artwork The <artwork>, borrowed; null is not SVG.
 * @return True when the artwork holds an element child.
 */
static bool SectionTextIsSvg(xmlNodePtr Artwork)
{
    if (Artwork == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Artwork->children; Child != nullptr;
         Child = Child->next) {
        if (Child->type == XML_ELEMENT_NODE) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The <artwork> version nodes of a figure node, in order (Bug 592).
 * @param FigureNode The <figure>, <artset>, or <artwork>, borrowed.
 * @return The version nodes, borrowed. One node, itself, for a
 *         bare <artwork>.
 */
static QVector<xmlNodePtr> SectionTextVersions(xmlNodePtr FigureNode)
{
    QVector<xmlNodePtr> Versions;
    if (FigureNode == nullptr) {
        return Versions;
    }
    if (DocDocument::NodeNameEquals(FigureNode, "artwork")) {
        Versions.append(FigureNode);
        return Versions;
    }
    xmlNodePtr Artset = DocDocument::ChildElement(FigureNode, "artset");
    xmlNodePtr Holder = Artset != nullptr ? Artset : FigureNode;
    for (xmlNodePtr Child :
         DocDocument::ChildElements(Holder, "artwork")) {
        Versions.append(Child);
    }
    return Versions;
}

/**
 * @brief The text of a figure node: caption, then artwork lines (Bug 592).
 *
 * A <figure> starts with its caption block. The artwork
 * shown is the first text version, or the first version when
 * every version is SVG; an SVG version shows as one
 * placeholder line. A bare <artwork> or <artset> has no
 * caption block.
 * @param FigureNode The <figure>, <artset>, or <artwork>, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The figure text, blocks joined with newlines.
 */
static QString SectionTextFigure(xmlNodePtr FigureNode,
                                 const DocDocument* Document)
{
    QVector<xmlNodePtr> Versions = SectionTextVersions(FigureNode);
    if (Versions.isEmpty()) {
        return QString();
    }
    QStringList Blocks;
    if (DocDocument::NodeNameEquals(FigureNode, "figure")) {
        xmlNodePtr NameNode = DocDocument::ChildElement(FigureNode, "name");
        if (NameNode != nullptr) {
            Blocks.append(SectionTextRuns(NameNode, Document));
        }
    }
    int Visible = 0;
    for (int i = 0; i < Versions.size(); ++i) {
        if (!SectionTextIsSvg(Versions[i])) {
            Visible = i;
            break;
        }
    }
    xmlNodePtr Shown = Versions[Visible];
    if (SectionTextIsSvg(Shown)) {
        Blocks.append(QStringLiteral("[SVG artwork, preserved]"));
    } else {
        Blocks.append(DocDocument::NodeText(Shown));
    }
    return Blocks.join(QLatin1Char('\n'));
}

/**
 * @brief The text of one body node, as the editor shows it (Bug 592).
 * @param Node The body node, borrowed.
 * @param Document The document, for display names; null shows
 *        raw targets.
 * @return The node text, blocks joined with newlines.
 */
static QString SectionTextNode(xmlNodePtr Node,
                               const DocDocument* Document)
{
    if (Node == nullptr) {
        return QString();
    }
    if (Node->type == XML_COMMENT_NODE) {
        QString CommentText = (Node->content == nullptr)
            ? QString()
            : QString::fromUtf8(
                  reinterpret_cast<const char*>(Node->content));
        CommentText.replace(QLatin1Char('\n'), QLatin1Char(' '));
        return QStringLiteral("<!--") + CommentText +
            QStringLiteral("-->");
    }
    if (Node->type != XML_ELEMENT_NODE) {
        return QString();
    }
    if (DocDocument::NodeNameEquals(Node, "figure") ||
        DocDocument::NodeNameEquals(Node, "artset") ||
        DocDocument::NodeNameEquals(Node, "artwork")) {
        return SectionTextFigure(Node, Document);
    }
    if (DocDocument::NodeNameEquals(Node, "table")) {
        return SectionTextTable(Node, Document);
    }
    if (SectionTextIsList(Node)) {
        return SectionTextList(Node, Document);
    }
    if (DocDocument::NodeNameEquals(Node, "sourcecode")) {
        return DocDocument::NodeText(Node);
    }
    if (DocDocument::NodeNameEquals(Node, "aside") ||
        DocDocument::NodeNameEquals(Node, "blockquote")) {
        QStringList Blocks;
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (Child->type == XML_ELEMENT_NODE &&
                DocDocument::NodeNameEquals(Child, "t")) {
                Blocks.append(SectionTextRuns(Child, Document));
            }
        }
        return Blocks.join(QLatin1Char('\n'));
    }
    return SectionTextRuns(Node, Document);
}

QString DocDocument::SectionBodyText(xmlNodePtr Section) const
{
    QStringList Parts;
    for (xmlNodePtr Node : BodyNodes(Section)) {
        Parts.append(SectionTextNode(Node, this));
    }
    return Parts.join(QLatin1Char('\n'));
}

QVector<DocPreservedItem> DocDocument::PreservedBodyNodes(xmlNodePtr Parent)
{
    QVector<DocPreservedItem> Items;
    if (Parent == nullptr) {
        return Items;
    }
    xmlNodePtr KeptName = LeadingNameElement(Parent);
    int EditableCount = 0;
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (Child == KeptName) {
            continue;
        }
        if (IsWhitespaceText(Child)) {
            continue;
        }
        if (IsElementKind(Child) &&
            NodeNameEquals(Child, "section")) {
            continue;
        }
        if (BodyNodeIsEditable(Child)) {
            ++EditableCount;
            continue;
        }
        DocPreservedItem Item;
        Item.AfterNodes = EditableCount;
        Item.Node = Child;
        Items.append(Item);
    }
    return Items;
}

void DocDocument::RebuildBodyChildren(xmlNodePtr Parent,
                                      const QVector<xmlNodePtr>& Editable,
                                      const QVector<DocPreservedItem>& Preserved)
{
    if (Parent == nullptr) {
        return;
    }
    xmlNodePtr KeptName = LeadingNameElement(Parent);
    // Unlink every non-<name> child. Old editable nodes are
    // freed, unless the caller passed the very same node back
    // in Editable. Old preserved nodes that the caller did not
    // pass back are freed too, except child sections, which the
    // caller never lists: they are kept, anchored after all the
    // editable nodes. The schema requires a section's own body
    // content before its subsections, so a subsection must never
    // sit ahead of a body node; anchoring it after the whole
    // editable list keeps a newly typed paragraph ahead of the
    // subsections instead of behind them (Bug 510).
    QVector<DocPreservedItem> KeptSections;
    for (xmlNodePtr Child : CollectChildren(Parent)) {
        if (Child == KeptName) {
            continue;
        }
        xmlUnlinkNode(Child);
        if (IsWhitespaceText(Child)) {
            xmlFreeNode(Child);
            continue;
        }
        if (BodyNodeIsEditable(Child)) {
            if (!Editable.contains(Child)) {
                xmlFreeNode(Child);
            }
            continue;
        }
        bool PassedBack = false;
        for (const DocPreservedItem& Item : Preserved) {
            if (Item.Node == Child) {
                PassedBack = true;
                break;
            }
        }
        if (PassedBack) {
            continue;
        }
        if (IsElementKind(Child) &&
            NodeNameEquals(Child, "section")) {
            DocPreservedItem Kept;
            // Bug 510: anchor after the whole editable list,
            // so the subsection lands behind every body node.
            Kept.AfterNodes = static_cast<int>(Editable.size());
            Kept.Node = Child;
            KeptSections.append(Kept);
            continue;
        }
        xmlFreeNode(Child);
    }
    // Merge the passed preserved items with the kept sections,
    // keeping file order among items sharing one anchor.
    QVector<DocPreservedItem> Ordered = Preserved;
    Ordered.append(KeptSections);
    std::stable_sort(Ordered.begin(), Ordered.end(),
                     [](const DocPreservedItem& Left,
                        const DocPreservedItem& Right) {
                         return Left.AfterNodes < Right.AfterNodes;
                     });
    int Emitted = 0;
    for (const DocPreservedItem& Item : Ordered) {
        int At = Item.AfterNodes;
        if (At < 0) {
            At = 0;
        }
        if (At > Editable.size()) {
            At = Editable.size();
        }
        while (Emitted < At) {
            xmlAddChild(Parent, Editable.at(Emitted));
            ++Emitted;
        }
        if (Item.Node != nullptr) {
            xmlAddChild(Parent, Item.Node);
        }
    }
    while (Emitted < Editable.size()) {
        xmlAddChild(Parent, Editable.at(Emitted));
        ++Emitted;
    }
}

void DocDocument::SetSectionBody(xmlNodePtr Section,
                                 const QVector<xmlNodePtr>& Editable,
                                 const QVector<DocPreservedItem>& Preserved)
{
    if (Section == nullptr) {
        return;
    }
    RebuildBodyChildren(Section, Editable, Preserved);
}

void DocDocument::SetNoteBody(xmlNodePtr Note,
                              const QVector<xmlNodePtr>& Editable,
                              const QVector<DocPreservedItem>& Preserved)
{
    if (Note == nullptr) {
        return;
    }
    RebuildBodyChildren(Note, Editable, Preserved);
}

/**
 * @brief The last child element of a parent with a given name.
 * @param Parent The parent.
 * @param Name The element name.
 * @return The child, borrowed, or nullptr when absent.
 */
static xmlNodePtr LastChildElementNamed(xmlNodePtr Parent, const char* Name)
{
    xmlNodePtr Found = nullptr;
    if (Parent == nullptr) {
        return Found;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (DocDocument::NodeNameEquals(Child, Name)) {
            Found = Child;
        }
    }
    return Found;
}

/**
 * @brief Inserts a detached node after the last of several
 *        predecessor elements, or at the front when none exists.
 *
 * The predecessors are tried in preference order: the first
 * predecessor name that has a child element wins, and the node
 * goes after that element's last occurrence, so a new element
 * lands in its canonical spot in the parent.
 * @param Parent The parent.
 * @param Node The detached node to insert.
 * @param Predecessors The predecessor names, best first.
 */
static void InsertAfterPredecessor(xmlNodePtr Parent, xmlNodePtr Node,
                                   const QVector<const char*>& Predecessors)
{
    if (Parent == nullptr || Node == nullptr) {
        return;
    }
    for (const char* Predecessor : Predecessors) {
        xmlNodePtr Anchor = LastChildElementNamed(Parent, Predecessor);
        if (Anchor != nullptr) {
            xmlAddNextSibling(Anchor, Node);
            return;
        }
    }
    xmlNodePtr First = Parent->children;
    if (First != nullptr) {
        xmlAddPrevSibling(First, Node);
    } else {
        xmlAddChild(Parent, Node);
    }
}

/**
 * @brief Removes every child element of a parent with a given name.
 * @param Parent The parent.
 * @param Name The element name.
 */
static void RemoveChildElements(xmlNodePtr Parent, const char* Name)
{
    if (Parent == nullptr) {
        return;
    }
    for (xmlNodePtr Child : CollectChildren(Parent)) {
        if (DocDocument::NodeNameEquals(Child, Name)) {
            UnlinkAndFreeNode(Child);
        }
    }
}

/**
 * @brief Rebuilds the simple text children of a parent.
 *
 * The old children with the name are removed, and one element
 * per value is inserted after the latest canonical predecessor,
 * so areas, workgroups, and keywords land in file order in
 * their usual spot.
 * @param Parent The parent.
 * @param Name The element name.
 * @param Values The texts, in order.
 * @param Predecessors The predecessor names, best first.
 */
static void RebuildTextChildren(xmlNodePtr Parent, const char* Name,
                                const QStringList& Values,
                                const QVector<const char*>& Predecessors)
{
    if (Parent == nullptr) {
        return;
    }
    RemoveChildElements(Parent, Name);
    xmlNodePtr Anchor = nullptr;
    for (const char* Predecessor : Predecessors) {
        Anchor = LastChildElementNamed(Parent, Predecessor);
        if (Anchor != nullptr) {
            break;
        }
    }
    for (const QString& Value : Values) {
        QByteArray TextUtf8 = Utf8Bytes(Value.trimmed());
        xmlNodePtr Element = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>(Name));
        if (Element == nullptr) {
            continue;
        }
        if (!TextUtf8.isEmpty()) {
            xmlNodePtr TextNode = xmlNewText(reinterpret_cast<const xmlChar*>(TextUtf8.constData()));
            if (TextNode != nullptr) {
                xmlAddChild(Element, TextNode);
            }
        }
        if (Anchor != nullptr) {
            xmlAddNextSibling(Anchor, Element);
            Anchor = Element;
        } else {
            xmlNodePtr First = Parent->children;
            if (First != nullptr) {
                xmlAddPrevSibling(First, Element);
            } else {
                xmlAddChild(Parent, Element);
            }
            Anchor = Element;
        }
    }
}

DocDocument::DocDocument()
    : HadSkippedContent(false)
    , HasAidComment(false)
    , _Document(nullptr)
{
}

DocDocument::DocDocument(const DocDocument& Other)
    : HadSkippedContent(Other.HadSkippedContent)
    , SkippedDetails(Other.SkippedDetails)
    , HasAidComment(Other.HasAidComment)
    , _Document(Other._Document != nullptr
                ? xmlCopyDoc(Other._Document, 1) : nullptr)
{
}

DocDocument::DocDocument(DocDocument&& Other) noexcept
    : HadSkippedContent(Other.HadSkippedContent)
    , SkippedDetails(Other.SkippedDetails)
    , HasAidComment(Other.HasAidComment)
    , _Document(Other._Document)
{
    Other._Document = nullptr;
    Other.HadSkippedContent = false;
    Other.SkippedDetails.clear();
    Other.HasAidComment = false;
}

DocDocument& DocDocument::operator=(const DocDocument& Other)
{
    if (this != &Other) {
        xmlDocPtr Copied = Other._Document != nullptr
            ? xmlCopyDoc(Other._Document, 1) : nullptr;
        if (Copied != nullptr || Other._Document == nullptr) {
            ResetDocument(Copied);
            HadSkippedContent = Other.HadSkippedContent;
            SkippedDetails = Other.SkippedDetails;
            HasAidComment = Other.HasAidComment;
        }
    }
    return *this;
}

DocDocument& DocDocument::operator=(DocDocument&& Other) noexcept
{
    if (this != &Other) {
        ResetDocument(Other._Document);
        HadSkippedContent = Other.HadSkippedContent;
        SkippedDetails = Other.SkippedDetails;
        HasAidComment = Other.HasAidComment;
        Other._Document = nullptr;
        Other.HadSkippedContent = false;
        Other.SkippedDetails.clear();
        Other.HasAidComment = false;
    }
    return *this;
}

DocDocument::~DocDocument()
{
    if (_Document != nullptr) {
        xmlFreeDoc(_Document);
        _Document = nullptr;
    }
}

void DocDocument::ResetDocument(xmlDocPtr Document)
{
    if (_Document != nullptr) {
        xmlFreeDoc(_Document);
    }
    _Document = Document;
}

bool DocDocument::IsEmpty() const
{
    return _Document == nullptr;
}

xmlDocPtr DocDocument::XmlDocument() const
{
    return _Document;
}

xmlNodePtr DocDocument::RfcNode() const
{
    if (_Document == nullptr) {
        return nullptr;
    }
    return xmlDocGetRootElement(_Document);
}

xmlNodePtr DocDocument::FrontNode() const
{
    return ChildElement(RfcNode(), "front");
}

xmlNodePtr DocDocument::MiddleNode() const
{
    return ChildElement(RfcNode(), "middle");
}

xmlNodePtr DocDocument::BackNode() const
{
    return ChildElement(RfcNode(), "back");
}

xmlNodePtr DocDocument::ChildElement(xmlNodePtr Parent, const char* Name)
{
    if (Parent == nullptr || Name == nullptr) {
        return nullptr;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (NodeNameEquals(Child, Name)) {
            return Child;
        }
    }
    return nullptr;
}

QVector<xmlNodePtr> DocDocument::ChildElements(xmlNodePtr Parent,
                                              const char* Name)
{
    QVector<xmlNodePtr> Found;
    if (Parent == nullptr || Name == nullptr) {
        return Found;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (NodeNameEquals(Child, Name)) {
            Found.append(Child);
        }
    }
    return Found;
}

QString DocDocument::ChildText(xmlNodePtr Parent, const char* Name)
{
    xmlNodePtr Child = ChildElement(Parent, Name);
    if (Child == nullptr) {
        return QString();
    }
    return NodeText(Child).trimmed();
}

void DocDocument::SetChildText(xmlNodePtr Parent, const char* Name,
                               const QString& Text)
{
    if (Parent == nullptr || Name == nullptr) {
        return;
    }
    xmlNodePtr Child = ChildElement(Parent, Name);
    if (Text.trimmed().isEmpty()) {
        if (Child != nullptr) {
            UnlinkAndFreeNode(Child);
        }
        return;
    }
    if (Child == nullptr) {
        Child = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>(Name));
        if (Child == nullptr) {
            return;
        }
        xmlAddChild(Parent, Child);
    }
    SetNodeText(Child, Text);
}

QString DocDocument::NodeText(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return QString();
    }
    xmlChar* Content = xmlNodeGetContent(Node);
    if (Content == nullptr) {
        return QString();
    }
    QString Text = TextFromXmlChars(Content);
    xmlFree(Content);
    return Text;
}

void DocDocument::SetNodeText(xmlNodePtr Node, const QString& Text)
{
    if (Node == nullptr) {
        return;
    }
    QByteArray TextUtf8 = Utf8Bytes(Text);
    xmlNodeSetContent(Node, reinterpret_cast<const xmlChar*>(TextUtf8.constData()));
}

void DocDocument::ClearChildren(xmlNodePtr Parent)
{
    RemoveAllChildren(Parent);
}

void DocDocument::RemoveNode(xmlNodePtr Node)
{
    UnlinkAndFreeNode(Node);
}

/**
 * @brief The href of the predefined XML namespace (Bug 582).
 *
 * libxml2 stores xml:base and xml:lang under this namespace,
 * so the plain xmlGetProp/xmlSetProp/xmlUnsetProp calls do
 * not match them by their prefixed names.
 */
static const char* XmlNamespaceHref =
    "http://www.w3.org/XML/1998/namespace";

/**
 * @brief True when a name carries the "xml:" prefix (Bug 582).
 * @param Name The attribute name; null gives false.
 * @return True for a non-empty local part after "xml:".
 */
static bool IsXmlPrefixedName(const char* Name)
{
    return Name != nullptr && Name[0] == 'x' && Name[1] == 'm' &&
           Name[2] == 'l' && Name[3] == ':' && Name[4] != '\0';
}

/**
 * @brief The predefined XML namespace of a node (Bug 582).
 *
 * libxml2 keeps the XML namespace predefined, so the lookup
 * succeeds for a node in a document and for one outside it
 * (verified with a C probe against the system libxml2).
 * @param Node The node, borrowed; null gives nullptr.
 * @return The XML namespace, or nullptr when it cannot be found.
 */
static xmlNsPtr XmlNamespaceOf(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return nullptr;
    }
    return xmlSearchNsByHref(Node->doc, Node,
                             reinterpret_cast<const xmlChar*>(XmlNamespaceHref));
}

/**
 * @brief Removes an xml: attribute by walking the node's
 *        attributes (Bug 582).
 *
 * The fallback when the XML namespace cannot be found: the
 * plain xmlUnsetProp does not remove a namespaced attribute
 * (verified with a C probe), so the attribute is found by
 * its local name and its namespace href and removed
 * directly. The namespace lookup succeeds for a node in a
 * document and for one outside it, so this path is not
 * expected to run.
 * @param Node The node, borrowed; null does nothing.
 * @param LocalName The local part after "xml:".
 */
static void RemoveXmlAttribute(xmlNodePtr Node, const char* LocalName)
{
    if (Node == nullptr || LocalName == nullptr) {
        return;
    }
    for (xmlAttrPtr Prop = Node->properties; Prop != nullptr;
         Prop = Prop->next) {
        if (Prop->name == nullptr || Prop->ns == nullptr ||
            Prop->ns->href == nullptr) {
            continue;
        }
        if (!xmlStrEqual(Prop->name,
                         reinterpret_cast<const xmlChar*>(LocalName))) {
            continue;
        }
        if (!xmlStrEqual(Prop->ns->href,
                         reinterpret_cast<const xmlChar*>(XmlNamespaceHref))) {
            continue;
        }
        xmlRemoveProp(Prop);
        return;
    }
}

QString DocDocument::NodeAttribute(xmlNodePtr Node, const char* Name)
{
    if (Node == nullptr || Name == nullptr) {
        return QString();
    }
    xmlChar* Value = nullptr;
    if (IsXmlPrefixedName(Name)) {
        // Bug 582: xmlGetProp with the prefixed name finds
        // nothing — the attribute lives under the XML
        // namespace. Read through the namespace-aware call;
        // when the namespace cannot be found, the local name
        // still matches by itself (verified with a C probe).
        const char* LocalName = Name + 4;
        xmlNsPtr Namespace = XmlNamespaceOf(Node);
        if (Namespace != nullptr) {
            Value = xmlGetNsProp(Node,
                                 reinterpret_cast<const xmlChar*>(LocalName),
                                 Namespace->href);
        } else {
            Value = xmlGetProp(Node,
                               reinterpret_cast<const xmlChar*>(LocalName));
        }
    } else {
        Value = xmlGetProp(Node, reinterpret_cast<const xmlChar*>(Name));
    }
    if (Value == nullptr) {
        return QString();
    }
    QString Text = TextFromXmlChars(Value);
    xmlFree(Value);
    return Text;
}

void DocDocument::SetNodeAttribute(xmlNodePtr Node, const char* Name,
                                  const QString& Value)
{
    if (Node == nullptr || Name == nullptr) {
        return;
    }
    if (IsXmlPrefixedName(Name)) {
        // Bug 582: xmlSetProp with the prefixed name sets the
        // attribute, but xmlUnsetProp with it removes nothing,
        // so an empty value would leave a stale attribute
        // behind. Use the namespace-aware calls; when the
        // namespace cannot be found, set through the prefixed
        // name (which the probe showed creates the attribute
        // correctly) and clear by walking the attributes.
        const char* LocalName = Name + 4;
        xmlNsPtr Namespace = XmlNamespaceOf(Node);
        if (Namespace != nullptr) {
            if (Value.isEmpty()) {
                xmlUnsetNsProp(Node, Namespace,
                               reinterpret_cast<const xmlChar*>(LocalName));
                return;
            }
            QByteArray ValueUtf8 = Utf8Bytes(Value);
            xmlSetNsProp(Node, Namespace,
                         reinterpret_cast<const xmlChar*>(LocalName),
                         reinterpret_cast<const xmlChar*>(ValueUtf8.constData()));
            return;
        }
        if (Value.isEmpty()) {
            RemoveXmlAttribute(Node, LocalName);
            return;
        }
        QByteArray ValueUtf8 = Utf8Bytes(Value);
        xmlSetProp(Node, reinterpret_cast<const xmlChar*>(Name),
                   reinterpret_cast<const xmlChar*>(ValueUtf8.constData()));
        return;
    }
    if (Value.isEmpty()) {
        xmlUnsetProp(Node, reinterpret_cast<const xmlChar*>(Name));
        return;
    }
    QByteArray ValueUtf8 = Utf8Bytes(Value);
    xmlSetProp(Node, reinterpret_cast<const xmlChar*>(Name),
               reinterpret_cast<const xmlChar*>(ValueUtf8.constData()));
}

bool DocDocument::HasNodeAttribute(xmlNodePtr Node, const char* Name)
{
    if (Node == nullptr || Name == nullptr) {
        return false;
    }
    if (IsXmlPrefixedName(Name)) {
        // Bug 582: xmlHasProp with the prefixed name finds
        // nothing, for the same namespace reason as the read.
        // Check through the namespace-aware call; when the
        // namespace cannot be found, the local name still
        // matches by itself (verified with a C probe).
        const char* LocalName = Name + 4;
        xmlNsPtr Namespace = XmlNamespaceOf(Node);
        if (Namespace != nullptr) {
            return xmlHasNsProp(Node,
                                reinterpret_cast<const xmlChar*>(LocalName),
                                Namespace->href) != nullptr;
        }
        return xmlHasProp(Node,
                          reinterpret_cast<const xmlChar*>(LocalName)) != nullptr;
    }
    return xmlHasProp(Node, reinterpret_cast<const xmlChar*>(Name)) != nullptr;
}

xmlNodePtr DocDocument::NewChildElement(xmlNodePtr Parent, const char* Name)
{
    if (Parent == nullptr || Name == nullptr) {
        return nullptr;
    }
    return xmlNewChild(Parent, nullptr, reinterpret_cast<const xmlChar*>(Name),
                       nullptr);
}

xmlNodePtr DocDocument::CopyNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return nullptr;
    }
    return xmlCopyNode(Node, 1);
}

void DocDocument::FreeNodes(QVector<xmlNodePtr>& Nodes)
{
    for (xmlNodePtr Node : Nodes) {
        if (Node != nullptr) {
            xmlFreeNode(Node);
        }
    }
    Nodes.clear();
}

bool DocDocument::NodeNameEquals(xmlNodePtr Node, const char* Name)
{
    if (!IsElementKind(Node) || Name == nullptr) {
        return false;
    }
    return xmlStrEqual(Node->name, reinterpret_cast<const xmlChar*>(Name)) != 0;
}

bool DocDocument::IsWhitespaceText(xmlNodePtr Node)
{
    if (!IsTextKind(Node)) {
        return false;
    }
    QString Text = NodeText(Node);
    for (QChar Character : Text) {
        if (Character != QLatin1Char(' ') && Character != QLatin1Char('\t') &&
            Character != QLatin1Char('\n') && Character != QLatin1Char('\r')) {
            return false;
        }
    }
    return true;
}

QString DocDocument::DocName() const
{
    return NodeAttribute(RfcNode(), "docName");
}

void DocDocument::SetDocName(const QString& Name)
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return;
    }
    SetNodeAttribute(Rfc, "docName", Name);
}

QString DocDocument::Title() const
{
    xmlNodePtr TitleNode = ChildElement(FrontNode(), "title");
    if (TitleNode == nullptr) {
        return QString();
    }
    return NodeText(TitleNode).trimmed();
}

QVector<int> DocDocument::TitleBreaks() const
{
    QVector<int> Breaks;
    xmlNodePtr TitleNode = ChildElement(FrontNode(), "title");
    if (TitleNode == nullptr) {
        return Breaks;
    }
    QString Raw;
    QVector<int> Found;
    for (xmlNodePtr Child = TitleNode->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            Raw += NodeText(Child);
        } else if (IsElementKind(Child) &&
                   NodeNameEquals(Child, "br") &&
                   Child->properties == nullptr &&
                   Child->nsDef == nullptr) {
            Found.append(Raw.size());
        } else if (IsElementKind(Child)) {
            Raw += NodeText(Child);
        }
    }
    int First = 0;
    while (First < Raw.size() && Raw.at(First).isSpace()) {
        ++First;
    }
    int Last = Raw.size();
    while (Last > First && Raw.at(Last - 1).isSpace()) {
        --Last;
    }
    QString Text = Raw.mid(First, Last - First);
    for (int Offset : Found) {
        int Adjusted = Offset - First;
        if (Adjusted > 0 && Adjusted < Text.size() &&
            !Breaks.contains(Adjusted)) {
            Breaks.append(Adjusted);
        }
    }
    std::sort(Breaks.begin(), Breaks.end());
    return Breaks;
}

/**
 * @brief The <title> element of a front, creating it first in the
 *        front when missing.
 * @param Front The <front> element.
 * @return The title element, or nullptr when there is no front.
 */
static xmlNodePtr EnsureFrontTitle(xmlNodePtr Front)
{
    if (Front == nullptr) {
        return nullptr;
    }
    xmlNodePtr TitleNode = DocDocument::ChildElement(Front, "title");
    if (TitleNode != nullptr) {
        return TitleNode;
    }
    TitleNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("title"));
    if (TitleNode == nullptr) {
        return nullptr;
    }
    xmlNodePtr First = nullptr;
    for (xmlNodePtr Child = Front->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            First = Child;
            break;
        }
    }
    if (First != nullptr) {
        xmlAddPrevSibling(First, TitleNode);
    } else {
        xmlAddChild(Front, TitleNode);
    }
    return TitleNode;
}

void DocDocument::SetTitle(const QString& Text, const QVector<int>& Breaks)
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return;
    }
    QString Clean = Text.trimmed();
    xmlNodePtr TitleNode = EnsureFrontTitle(Front);
    if (TitleNode == nullptr) {
        return;
    }
    RemoveAllChildren(TitleNode);
    QVector<int> Ordered = Breaks;
    std::sort(Ordered.begin(), Ordered.end());
    int At = 0;
    for (int Offset : Ordered) {
        if (Offset <= At || Offset >= Clean.size()) {
            continue;
        }
        QByteArray Segment = Utf8Bytes(Clean.mid(At, Offset - At));
        if (!Segment.isEmpty()) {
            xmlNodePtr TextNode = xmlNewText(reinterpret_cast<const xmlChar*>(Segment.constData()));
            if (TextNode != nullptr) {
                xmlAddChild(TitleNode, TextNode);
            }
        }
        xmlNewChild(TitleNode, nullptr, reinterpret_cast<const xmlChar*>("br"),
                    nullptr);
        At = Offset;
    }
    QByteArray Tail = Utf8Bytes(Clean.mid(At));
    if (!Tail.isEmpty()) {
        xmlNodePtr TextNode = xmlNewText(reinterpret_cast<const xmlChar*>(Tail.constData()));
        if (TextNode != nullptr) {
            xmlAddChild(TitleNode, TextNode);
        }
    }
}

QString DocDocument::TitleAbbrev() const
{
    return NodeAttribute(ChildElement(FrontNode(), "title"), "abbrev");
}

void DocDocument::SetTitleAbbrev(const QString& Abbrev)
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return;
    }
    if (Abbrev.trimmed().isEmpty()) {
        xmlNodePtr TitleNode = ChildElement(Front, "title");
        if (TitleNode != nullptr) {
            SetNodeAttribute(TitleNode, "abbrev", QString());
        }
        return;
    }
    xmlNodePtr TitleNode = EnsureFrontTitle(Front);
    if (TitleNode != nullptr) {
        SetNodeAttribute(TitleNode, "abbrev", Abbrev.trimmed());
    }
}

QString DocDocument::TitleAscii() const
{
    return NodeAttribute(ChildElement(FrontNode(), "title"), "ascii");
}

void DocDocument::SetTitleAscii(const QString& Ascii)
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return;
    }
    if (Ascii.trimmed().isEmpty()) {
        xmlNodePtr TitleNode = ChildElement(Front, "title");
        if (TitleNode != nullptr) {
            SetNodeAttribute(TitleNode, "ascii", QString());
        }
        return;
    }
    xmlNodePtr TitleNode = EnsureFrontTitle(Front);
    if (TitleNode != nullptr) {
        SetNodeAttribute(TitleNode, "ascii", Ascii.trimmed());
    }
}

QVector<xmlNodePtr> DocDocument::SeriesInfoNodes() const
{
    return ChildElements(FrontNode(), "seriesInfo");
}

void DocDocument::AddSeriesInfoNode()
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return;
    }
    xmlNodePtr Info = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("seriesInfo"));
    if (Info == nullptr) {
        return;
    }
    InsertAfterPredecessor(Front, Info, { "seriesInfo", "title" });
}

void DocDocument::RemoveSeriesInfoNode(int Index)
{
    QVector<xmlNodePtr> Nodes = SeriesInfoNodes();
    if (Index < 0 || Index >= Nodes.size()) {
        return;
    }
    UnlinkAndFreeNode(Nodes.at(Index));
}

/**
 * @brief The <link> elements of the document, in file order.
 * @return The <link> children of <rfc>.
 */
QVector<xmlNodePtr> DocDocument::LinkNodes() const
{
    return ChildElements(RfcNode(), "link");
}

/**
 * @brief Appends an empty <link> to <rfc>, before <front>.
 *
 * A <link> goes in <rfc> before <front>: after the last
 * existing <link>, or at the front of <rfc> when there is
 * none, which lands it ahead of <front>.
 */
void DocDocument::AddLinkNode()
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return;
    }
    xmlNodePtr Link = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("link"));
    if (Link == nullptr) {
        return;
    }
    InsertAfterPredecessor(Rfc, Link, { "link" });
}

/**
 * @brief Removes one <link> node from <rfc>.
 * @param Index The node to remove; out of range does nothing.
 */
void DocDocument::RemoveLinkNode(int Index)
{
    QVector<xmlNodePtr> Nodes = LinkNodes();
    if (Index < 0 || Index >= Nodes.size()) {
        return;
    }
    UnlinkAndFreeNode(Nodes.at(Index));
}

QStringList DocDocument::Areas() const
{
    QStringList Found;
    for (xmlNodePtr Node : ChildElements(FrontNode(), "area")) {
        Found.append(NodeText(Node).trimmed());
    }
    return Found;
}

void DocDocument::SetAreas(const QStringList& Values)
{
    RebuildTextChildren(FrontNode(), "area", Values,
                        { "date", "author", "seriesInfo", "title" });
}

QStringList DocDocument::Workgroups() const
{
    QStringList Found;
    for (xmlNodePtr Node : ChildElements(FrontNode(), "workgroup")) {
        Found.append(NodeText(Node).trimmed());
    }
    return Found;
}

void DocDocument::SetWorkgroups(const QStringList& Values)
{
    RebuildTextChildren(FrontNode(), "workgroup", Values,
                        { "area", "date", "author", "seriesInfo", "title" });
}

QStringList DocDocument::Keywords() const
{
    QStringList Found;
    for (xmlNodePtr Node : ChildElements(FrontNode(), "keyword")) {
        Found.append(NodeText(Node).trimmed());
    }
    return Found;
}

void DocDocument::SetKeywords(const QStringList& Values)
{
    RebuildTextChildren(FrontNode(), "keyword", Values,
                        { "workgroup", "area", "date", "author", "seriesInfo",
                          "title" });
}

QVector<xmlNodePtr> DocDocument::AuthorNodes() const
{
    return ChildElements(FrontNode(), "author");
}

void DocDocument::AddAuthorNode(xmlNodePtr Author)
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr || Author == nullptr) {
        return;
    }
    InsertAfterPredecessor(Front, Author, { "author", "seriesInfo", "title" });
}

void DocDocument::RemoveAuthorNode(int Index)
{
    QVector<xmlNodePtr> Nodes = AuthorNodes();
    if (Index < 0 || Index >= Nodes.size()) {
        return;
    }
    UnlinkAndFreeNode(Nodes.at(Index));
}

/**
 * @brief The first line of a text, with surrounding whitespace removed.
 *
 * The line ends at the first line feed; a carriage return at
 * its end is whitespace too, so a comment written with CRLF
 * line endings still matches.
 * @param Text The text.
 * @return The first line, trimmed.
 */
static QString FirstTextLine(const QString& Text)
{
    QString Line = Text;
    int Newline = Line.indexOf(QLatin1Char('\n'));
    if (Newline >= 0) {
        Line.truncate(Newline);
    }
    return Line.trimmed();
}

/**
 * @brief A marker value with no "--" left in it (Bug 436).
 *
 * XML forbids "--" inside a comment, so every run of two or
 * more hyphens collapses to one hyphen. The replace runs in a
 * loop: one pass over three hyphens leaves two behind, so a
 * single pass is not enough. A name or version carrying "--"
 * therefore writes back with single hyphens, and the marker
 * stays well-formed.
 * @param Value The value to sanitize.
 * @return The value with no "--" in it.
 */
static QString SanitizePublishedMarkerValue(QString Value)
{
    while (Value.contains(QStringLiteral("--"))) {
        Value.replace(QStringLiteral("--"), QStringLiteral("-"));
    }
    return Value;
}

/**
 * @brief The current local date-time with its numeric UTC offset (Bug 436).
 *
 * QDateTime::toString(Qt::ISODate) leaves the offset off local
 * times, so the offset is built from offsetFromUtc and appended
 * by hand, giving "2026-12-04T23:45:12-08:00".
 * @return The date-time with offset.
 */
static QString CurrentLocalDateTimeWithOffset()
{
    QDateTime Now = QDateTime::currentDateTime();
    int OffsetSeconds = Now.offsetFromUtc();
    QChar Sign = OffsetSeconds < 0 ? QLatin1Char('-') : QLatin1Char('+');
    int OffsetMinutes =
        (OffsetSeconds < 0 ? -OffsetSeconds : OffsetSeconds) / 60;
    return Now.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")) +
           QStringLiteral("%1%2:%3")
               .arg(Sign)
               .arg(OffsetMinutes / 60, 2, 10, QLatin1Char('0'))
               .arg(OffsetMinutes % 60, 2, 10, QLatin1Char('0'));
}

/**
 * @brief The published-marker comment child of an <rfc> element (Bug 436).
 *
 * Scans the direct children for a comment whose text is a
 * published marker. The marker is normally the first child,
 * but it is found wherever it sits directly under <rfc>, so a
 * hand-moved marker still counts as published. A marker nested
 * deeper, inside <front> for example, is not one: the marker
 * belongs directly under <rfc>.
 * @param Rfc The <rfc> element, borrowed.
 * @return The marker comment, borrowed, or nullptr when absent.
 */
static xmlNodePtr PublishedMarkerNode(xmlNodePtr Rfc)
{
    if (Rfc == nullptr) {
        return nullptr;
    }
    for (xmlNodePtr Child = Rfc->children; Child != nullptr;
         Child = Child->next) {
        if (!IsCommentKind(Child) || Child->content == nullptr) {
            continue;
        }
        QString Text = TextFromXmlChars(
            reinterpret_cast<const xmlChar*>(Child->content));
        if (DocDocument::IsPublishedMarkerText(Text)) {
            return Child;
        }
    }
    return nullptr;
}

bool DocDocument::IsPublishedMarkerText(const QString& Text)
{
    return FirstTextLine(Text) ==
           QStringLiteral("InternetDraftsEditor-Published:");
}

bool DocDocument::ParsePublishedMarker(const QString& Text,
                                       DocPublishedInfo& Info)
{
    if (!IsPublishedMarkerText(Text)) {
        return false;
    }
    DocPublishedInfo Parsed;
    QStringList Lines = Text.split(QLatin1Char('\n'));
    for (int I = 1; I < Lines.size(); ++I) {
        QString Line = Lines.at(I).trimmed();
        int Equals = Line.indexOf(QLatin1Char('='));
        if (Equals <= 0) {
            continue;
        }
        QString Key = Line.left(Equals).trimmed();
        QString Value = Line.mid(Equals + 1).trimmed();
        if (Key == QLatin1String("authors")) {
            Parsed.Authors.clear();
            for (const QString& Name : Value.split(QLatin1Char(';'))) {
                QString Trimmed = Name.trimmed();
                if (!Trimmed.isEmpty()) {
                    Parsed.Authors.append(Trimmed);
                }
            }
        } else if (Key == QLatin1String("editors")) {
            Parsed.Editors.clear();
            for (const QString& Name : Value.split(QLatin1Char(';'))) {
                QString Trimmed = Name.trimmed();
                if (!Trimmed.isEmpty()) {
                    Parsed.Editors.append(Trimmed);
                }
            }
        } else if (Key == QLatin1String("date")) {
            Parsed.Date = Value;
        } else if (Key == QLatin1String("doceditor")) {
            Parsed.DocEditorVersion = Value;
        } else if (Key == QLatin1String("xml2rfc")) {
            Parsed.Xml2rfcVersion = Value;
        }
        // Any other key is ignored: the format is open-ended,
        // so a marker written by a newer tool still reads.
    }
    Info = Parsed;
    return true;
}

QString DocDocument::BuildPublishedMarkerText(const DocPublishedInfo& Info)
{
    QString Date = Info.Date.trimmed();
    if (Date.isEmpty()) {
        Date = CurrentLocalDateTimeWithOffset();
    }
    QString DocEditorVersion = Info.DocEditorVersion.trimmed();
    if (DocEditorVersion.isEmpty()) {
        DocEditorVersion = QCoreApplication::applicationVersion();
    }
    QString Xml2rfcVersion = Info.Xml2rfcVersion.trimmed();
    if (Xml2rfcVersion.isEmpty()) {
        Xml2rfcVersion = QStringLiteral("unknown");
    }
    // The last line is the xml2rfc version, and the name lines
    // are newline-terminated, so no value can sit directly
    // before the closing "-->": a value ending in one hyphen
    // cannot form "--" there, and "--" inside a value is
    // already collapsed above.
    QStringList Lines;
    Lines.append(QStringLiteral("InternetDraftsEditor-Published:"));
    Lines.append(QStringLiteral("authors=") +
                 SanitizePublishedMarkerValue(
                     Info.Authors.join(QStringLiteral("; "))));
    Lines.append(QStringLiteral("editors=") +
                 SanitizePublishedMarkerValue(
                     Info.Editors.join(QStringLiteral("; "))));
    Lines.append(QStringLiteral("date=") +
                 SanitizePublishedMarkerValue(Date));
    Lines.append(QStringLiteral("doceditor=") +
                 SanitizePublishedMarkerValue(DocEditorVersion));
    Lines.append(QStringLiteral("xml2rfc=") +
                 SanitizePublishedMarkerValue(Xml2rfcVersion));
    return Lines.join(QStringLiteral("\n"));
}

bool DocDocument::HasPublishedMarker() const
{
    return PublishedMarkerNode(RfcNode()) != nullptr;
}

bool DocDocument::PublishedMarkerInfo(DocPublishedInfo& Info) const
{
    xmlNodePtr Marker = PublishedMarkerNode(RfcNode());
    if (Marker == nullptr || Marker->content == nullptr) {
        return false;
    }
    QString Text = TextFromXmlChars(
        reinterpret_cast<const xmlChar*>(Marker->content));
    return ParsePublishedMarker(Text, Info);
}

bool DocDocument::AddPublishedMarker(const DocPublishedInfo& Info)
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr || PublishedMarkerNode(Rfc) != nullptr) {
        return false;
    }
    QByteArray MarkerUtf8 = Utf8Bytes(BuildPublishedMarkerText(Info));
    xmlNodePtr Comment = xmlNewComment(
        reinterpret_cast<const xmlChar*>(MarkerUtf8.constData()));
    if (Comment == nullptr) {
        return false;
    }
    // The comment goes before the first non-whitespace child,
    // so it stays ahead of <front> even in a file whose first
    // child node is the newline indenting <front>.
    xmlNodePtr First = nullptr;
    for (xmlNodePtr Child = Rfc->children; Child != nullptr;
         Child = Child->next) {
        if (!DocDocument::IsWhitespaceText(Child)) {
            First = Child;
            break;
        }
    }
    if (First != nullptr) {
        xmlAddPrevSibling(First, Comment);
    } else {
        xmlAddChild(Rfc, Comment);
    }
    return true;
}

bool DocDocument::RemovePublishedMarker()
{
    xmlNodePtr Marker = PublishedMarkerNode(RfcNode());
    if (Marker == nullptr) {
        return false;
    }
    UnlinkAndFreeNode(Marker);
    return true;
}

QStringList DocDocument::FrontAuthorFullnames() const
{
    QStringList Names;
    for (xmlNodePtr Author : AuthorNodes()) {
        // The role read follows the preserved-content walk: the
        // role attribute is compared to "editor" exactly.
        if (AuthorAttribute(Author, "role") == QLatin1String("editor")) {
            continue;
        }
        QString Fullname = AuthorAttribute(Author, "fullname").trimmed();
        if (!Fullname.isEmpty()) {
            Names.append(Fullname);
        }
    }
    return Names;
}

QStringList DocDocument::FrontEditorFullnames() const
{
    QStringList Names;
    for (xmlNodePtr Author : AuthorNodes()) {
        if (AuthorAttribute(Author, "role") != QLatin1String("editor")) {
            continue;
        }
        QString Fullname = AuthorAttribute(Author, "fullname").trimmed();
        if (!Fullname.isEmpty()) {
            Names.append(Fullname);
        }
    }
    return Names;
}

QVector<xmlNodePtr> DocDocument::NoteNodes() const
{
    return ChildElements(FrontNode(), "note");
}

xmlNodePtr DocDocument::AddNoteNode()
{
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return nullptr;
    }
    xmlNodePtr Note = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("note"));
    if (Note == nullptr) {
        return nullptr;
    }
    xmlNewChild(Note, nullptr, reinterpret_cast<const xmlChar*>("t"), nullptr);
    InsertAfterPredecessor(Front, Note,
                           { "note", "abstract", "keyword", "workgroup",
                             "area", "date", "author", "seriesInfo", "title" });
    return Note;
}

void DocDocument::RemoveNoteNode(int Index)
{
    QVector<xmlNodePtr> Nodes = NoteNodes();
    if (Index < 0 || Index >= Nodes.size()) {
        return;
    }
    UnlinkAndFreeNode(Nodes.at(Index));
}

QVector<xmlNodePtr> DocDocument::AbstractBodyNodes() const
{
    xmlNodePtr Abstract = ChildElement(FrontNode(), "abstract");
    if (Abstract == nullptr) {
        return QVector<xmlNodePtr>();
    }
    return BodyNodes(Abstract);
}

QVector<DocPreservedItem> DocDocument::AbstractPreservedNodes() const
{
    xmlNodePtr Abstract = ChildElement(FrontNode(), "abstract");
    if (Abstract == nullptr) {
        return QVector<DocPreservedItem>();
    }
    return PreservedBodyNodes(Abstract);
}

/**
 * @brief The <abstract> element of a front, creating it when missing.
 * @param Front The <front> element.
 * @return The abstract element, or nullptr when there is no front.
 */
static xmlNodePtr EnsureFrontAbstract(xmlNodePtr Front)
{
    if (Front == nullptr) {
        return nullptr;
    }
    xmlNodePtr Abstract = DocDocument::ChildElement(Front, "abstract");
    if (Abstract != nullptr) {
        return Abstract;
    }
    Abstract = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("abstract"));
    if (Abstract == nullptr) {
        return nullptr;
    }
    InsertAfterPredecessor(Front, Abstract,
                           { "keyword", "workgroup", "area", "date", "author",
                             "seriesInfo", "title" });
    return Abstract;
}

void DocDocument::SetAbstractBody(const QVector<xmlNodePtr>& Editable,
                                  const QVector<DocPreservedItem>& Preserved)
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return;
    }
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        Front = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("front"));
        if (Front == nullptr) {
            return;
        }
        xmlNodePtr First = nullptr;
        for (xmlNodePtr Child = Rfc->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                First = Child;
                break;
            }
        }
        if (First != nullptr) {
            xmlAddPrevSibling(First, Front);
        } else {
            xmlAddChild(Rfc, Front);
        }
    }
    xmlNodePtr Abstract = EnsureFrontAbstract(Front);
    if (Abstract == nullptr) {
        return;
    }
    RebuildBodyChildren(Abstract, Editable, Preserved);
}

QVector<xmlNodePtr> DocDocument::TopSectionNodes() const
{
    return ChildElements(MiddleNode(), "section");
}

QVector<xmlNodePtr> DocDocument::BackSectionNodes() const
{
    return ChildSectionNodes(BackNode());
}

xmlNodePtr DocDocument::BoilerplateNode() const
{
    return ChildElement(FrontNode(), "boilerplate");
}

QVector<xmlNodePtr> DocDocument::BoilerplateSectionNodes() const
{
    return ChildSectionNodes(BoilerplateNode());
}

xmlNodePtr DocDocument::AddBoilerplate()
{
    xmlNodePtr Existing = BoilerplateNode();
    if (Existing != nullptr) {
        return Existing;
    }
    xmlNodePtr Front = FrontNode();
    if (Front == nullptr) {
        return nullptr;
    }
    // Bug 565: the schema requires at least one section,
    // so the element is created with one, named Boilerplate.
    xmlNodePtr Boilerplate = xmlNewNode(nullptr,
        reinterpret_cast<const xmlChar*>("boilerplate"));
    if (Boilerplate == nullptr) {
        return nullptr;
    }
    xmlNodePtr Section = NewSectionNode(QStringLiteral("Boilerplate"));
    if (Section == nullptr) {
        xmlFreeNode(Boilerplate);
        return nullptr;
    }
    xmlAddChild(Boilerplate, Section);
    // <boilerplate> comes after every <note> and before
    // <toc>, so it goes in front of a <toc> when one is
    // present and at the end of <front> otherwise.
    xmlNodePtr Toc = ChildElement(Front, "toc");
    if (Toc != nullptr) {
        xmlAddPrevSibling(Toc, Boilerplate);
    } else {
        xmlAddChild(Front, Boilerplate);
    }
    return Boilerplate;
}

void DocDocument::RemoveBoilerplate()
{
    UnlinkAndFreeNode(BoilerplateNode());
}

QString DocDocument::AppendixLetter(int Index)
{
    if (Index < 0) {
        return QString();
    }
    // Excel-style letters: 0 is A, 25 is Z, 26 is AA, 27 is AB.
    QString Letters;
    int N = Index;
    do {
        Letters.prepend(QChar('A' + (N % 26)));
        N = N / 26 - 1;
    } while (N >= 0);
    return Letters;
}

xmlNodePtr DocDocument::FindSectionNode(const QString& Path) const
{
    if (Path.trimmed().isEmpty()) {
        return nullptr;
    }
    QString Work = Path;
    QVector<xmlNodePtr> Level;
    if (Work.startsWith(QStringLiteral("back:"))) {
        Work = Work.mid(QStringLiteral("back:").size());
        Level = BackSectionNodes();
    } else if (Work.startsWith(QStringLiteral("boilerplate:"))) {
        Work = Work.mid(QStringLiteral("boilerplate:").size());
        Level = BoilerplateSectionNodes();
    } else {
        Level = TopSectionNodes();
    }
    QStringList Parts = Work.split(QLatin1Char('.'));
    xmlNodePtr Found = nullptr;
    for (const QString& Part : Parts) {
        bool Ok = false;
        int Index = Part.toInt(&Ok);
        if (!Ok || Index < 0 || Index >= Level.size()) {
            return nullptr;
        }
        Found = Level.at(Index);
        Level = ChildSectionNodes(Found);
    }
    return Found;
}

QVector<xmlNodePtr> DocDocument::ChildSectionNodes(xmlNodePtr Section)
{
    return ChildElements(Section, "section");
}

QString DocDocument::SectionTitle(xmlNodePtr Section)
{
    if (Section == nullptr) {
        return QString();
    }
    xmlNodePtr NameNode = ChildElement(Section, "name");
    if (NameNode != nullptr) {
        return NodeText(NameNode).trimmed();
    }
    return NodeAttribute(Section, "title");
}

void DocDocument::SetSectionTitle(xmlNodePtr Section, const QString& Title)
{
    if (Section == nullptr) {
        return;
    }
    xmlNodePtr NameNode = ChildElement(Section, "name");
    if (NameNode == nullptr) {
        NameNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("name"));
        if (NameNode == nullptr) {
            return;
        }
        xmlNodePtr First = nullptr;
        for (xmlNodePtr Child = Section->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                First = Child;
                break;
            }
        }
        if (First != nullptr) {
            xmlAddPrevSibling(First, NameNode);
        } else {
            xmlAddChild(Section, NameNode);
        }
    }
    SetNodeText(NameNode, Title);
}

xmlNodePtr DocDocument::NewSectionNode(const QString& Title)
{
    xmlNodePtr Section = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("section"));
    if (Section == nullptr) {
        return nullptr;
    }
    QByteArray TitleUtf8 = Utf8Bytes(Title);
    xmlNewTextChild(Section, nullptr, reinterpret_cast<const xmlChar*>("name"),
                    reinterpret_cast<const xmlChar*>(TitleUtf8.constData()));
    return Section;
}

QVector<xmlNodePtr> DocDocument::ReferenceGroupNodes() const
{
    return ChildElements(BackNode(), "references");
}

QVector<xmlNodePtr> DocDocument::NestedReferenceGroups(xmlNodePtr Group)
{
    return ChildElements(Group, "references");
}

bool DocDocument::ReferenceGroupHasNestedLists(xmlNodePtr Group)
{
    return !NestedReferenceGroups(Group).isEmpty();
}

bool DocDocument::ReferenceGroupHasEntries(xmlNodePtr Group)
{
    if (Group == nullptr) {
        return false;
    }
    if (!ReferenceEntries(Group).isEmpty()) {
        return true;
    }
    for (xmlNodePtr Child = Group->children; Child != nullptr;
         Child = Child->next) {
        if (Child->type == XML_ELEMENT_NODE &&
            NodeNameEquals(Child, "referencegroup")) {
            return true;
        }
    }
    return false;
}

xmlNodePtr DocDocument::ReferenceGroupAtPath(const QString& Path) const
{
    if (Path.trimmed().isEmpty()) {
        return nullptr;
    }
    QStringList Parts = Path.split(QLatin1Char('.'));
    QVector<xmlNodePtr> Level = ReferenceGroupNodes();
    xmlNodePtr Found = nullptr;
    for (const QString& Part : Parts) {
        bool Ok = false;
        int Index = Part.toInt(&Ok);
        if (!Ok || Index < 0 || Index >= Level.size()) {
            return nullptr;
        }
        Found = Level[Index];
        Level = NestedReferenceGroups(Found);
    }
    return Found;
}

/**
 * @brief Appends one list's path and its nested lists' paths, depth-first.
 * @param Group The list node, borrowed.
 * @param Path The dotted path of the list.
 * @param Paths The paths, appended to.
 */
static void CollectReferenceGroupPaths(xmlNodePtr Group, const QString& Path,
                                       QStringList& Paths)
{
    Paths.append(Path);
    QVector<xmlNodePtr> Nested = DocDocument::NestedReferenceGroups(Group);
    for (int i = 0; i < Nested.size(); ++i) {
        CollectReferenceGroupPaths(Nested[i],
                                   Path + QStringLiteral(".") +
                                       QString::number(i),
                                   Paths);
    }
}

QStringList DocDocument::ReferenceGroupPaths() const
{
    QStringList Paths;
    QVector<xmlNodePtr> Top = ReferenceGroupNodes();
    for (int i = 0; i < Top.size(); ++i) {
        CollectReferenceGroupPaths(Top[i], QString::number(i), Paths);
    }
    return Paths;
}

QVector<xmlNodePtr> DocDocument::BackChildNodes() const
{
    QVector<xmlNodePtr> Nodes;
    xmlNodePtr Back = BackNode();
    if (Back == nullptr) {
        return Nodes;
    }
    for (xmlNodePtr Child = Back->children; Child != nullptr;
         Child = Child->next) {
        if (IsWhitespaceText(Child)) {
            continue;
        }
        Nodes.append(Child);
    }
    return Nodes;
}

QVector<xmlNodePtr> DocDocument::ReferenceEntries(xmlNodePtr Group)
{
    return ChildElements(Group, "reference");
}

QVector<xmlNodePtr> DocDocument::ReferenceGroupEntries(xmlNodePtr Group)
{
    return ChildElements(Group, "referencegroup");
}

QString DocDocument::ReferenceLabel(xmlNodePtr Entry,
                                    const QString& DisplayName)
{
    if (Entry == nullptr) {
        return QString();
    }
    QString Label = DisplayName.trimmed().isEmpty()
        ? NodeAttribute(Entry, "anchor").trimmed()
        : DisplayName.trimmed();
    xmlNodePtr Front = ChildElement(Entry, "front");
    QString EntryTitle = Front != nullptr ? ChildText(Front, "title") : QString();
    if (!EntryTitle.trimmed().isEmpty()) {
        Label = Label.isEmpty()
            ? EntryTitle : Label + QStringLiteral(" - ") + EntryTitle;
    }
    return Label;
}

QString DocDocument::DisplayNameForAnchor(const QString& Anchor) const
{
    QString Wanted = Anchor.trimmed();
    if (Wanted.isEmpty()) {
        return QString();
    }
    for (xmlNodePtr Node : ChildElements(BackNode(), "displayreference")) {
        if (NodeAttribute(Node, "target").trimmed() == Wanted) {
            return NodeAttribute(Node, "to").trimmed();
        }
    }
    return QString();
}

/**
 * @brief The XInclude namespace URI, for xi:include references.
 */
static const char* XIncludeNamespaceUri = "http://www.w3.org/2001/XInclude";

/**
 * @brief True when this node or any node under it carries this anchor.
 * @param Node The tree to walk, borrowed.
 * @param Anchor The anchor to look for, trimmed.
 * @return True when the anchor is already used.
 */
static bool TreeHasAnchor(xmlNodePtr Node, const QString& Anchor)
{
    if (Node == nullptr) {
        return false;
    }
    if (IsElementKind(Node) &&
        DocDocument::NodeAttribute(Node, "anchor").trimmed() == Anchor) {
        return true;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (TreeHasAnchor(Child, Anchor)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The first element in this tree carrying the anchor (Bug 529).
 * @param Node The tree to walk, borrowed.
 * @param Anchor The anchor to look for.
 * @return The element, borrowed, or null when none carries it.
 */
static xmlNodePtr TreeNodeByAnchor(xmlNodePtr Node, const QString& Anchor)
{
    if (Node == nullptr) {
        return nullptr;
    }
    if (IsElementKind(Node) &&
        DocDocument::NodeAttribute(Node, "anchor").trimmed() == Anchor) {
        return Node;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        xmlNodePtr Found = TreeNodeByAnchor(Child, Anchor);
        if (Found != nullptr) {
            return Found;
        }
    }
    return nullptr;
}

/**
 * @brief Adds the section targets under these sections, outline order.
 * @param Sections The sections to list, borrowed.
 * @param Targets The targets to add to.
 * @param Prefix The outline number of the parent section, empty
 *        at the top level.
 * @param Appendix True when these are appendix sections: the top
 *        level is lettered (A, B) instead of numbered, and the
 *        children follow (A.1).
 */
static void CollectSectionTargets(const QVector<xmlNodePtr>& Sections,
                                  QVector<DocDocument::InternalTarget>& Targets,
                                  const QString& Prefix,
                                  bool Appendix = false)
{
    for (int i = 0; i < Sections.size(); ++i) {
        xmlNodePtr Section = Sections[i];
        DocDocument::InternalTarget Target;
        // The number is the outline number: each part one higher
        // than the zero-based position, matching the numbers
        // xml2rfc prints (1, 1.2). Appendices are lettered (A,
        // A.1). It is display only.
        if (Appendix && Prefix.isEmpty()) {
            Target.Number = DocDocument::AppendixLetter(i);
        } else {
            Target.Number = Prefix.isEmpty()
                ? QString::number(i + 1)
                : Prefix + QStringLiteral(".") + QString::number(i + 1);
        }
        Target.Title = DocDocument::SectionTitle(Section);
        if (Target.Title.trimmed().isEmpty()) {
            Target.Title = QStringLiteral("(unnamed section)");
        }
        Target.Kind = QStringLiteral("Section");
        Target.Anchor = DocDocument::NodeAttribute(Section, "anchor");
        Target.Node = Section;
        Targets.append(Target);
        CollectSectionTargets(DocDocument::ChildSectionNodes(Section), Targets,
                             Target.Number, Appendix);
    }
}

/**
 * @brief Adds the figure and table targets under this node, document order.
 * @param Node The tree to walk, borrowed.
 * @param Targets The targets to add to.
 */
static void CollectFigureTableTargets(xmlNodePtr Node,
                                      QVector<DocDocument::InternalTarget>& Targets)
{
    if (Node == nullptr) {
        return;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        QString Name = TextFromXmlChars(Child->name);
        if (Name == QLatin1String("figure") ||
            Name == QLatin1String("table")) {
            DocDocument::InternalTarget Target;
            Target.Title = DocDocument::ChildText(Child, "name");
            if (Target.Title.trimmed().isEmpty()) {
                Target.Title = (Name == QLatin1String("figure"))
                    ? QStringLiteral("(unnamed figure)")
                    : QStringLiteral("(unnamed table)");
            }
            Target.Kind = (Name == QLatin1String("figure"))
                ? QStringLiteral("Figure") : QStringLiteral("Table");
            Target.Anchor = DocDocument::NodeAttribute(Child, "anchor");
            Target.Node = Child;
            Targets.append(Target);
        }
        CollectFigureTableTargets(Child, Targets);
    }
}

QVector<DocDocument::InternalTarget> DocDocument::InternalTargets() const
{
    QVector<InternalTarget> Targets;
    CollectSectionTargets(TopSectionNodes(), Targets, QString());
    CollectSectionTargets(BackSectionNodes(), Targets, QString(), true);
    CollectFigureTableTargets(RfcNode(), Targets);
    return Targets;
}

QVector<xmlNodePtr> DocDocument::ReferenceIncludeNodes(xmlNodePtr Group)
{
    QVector<xmlNodePtr> Includes;
    if (Group == nullptr) {
        return Includes;
    }
    for (xmlNodePtr Child = Group->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        if (TextFromXmlChars(Child->name) != QLatin1String("include")) {
            continue;
        }
        if (Child->ns == nullptr || Child->ns->href == nullptr ||
            TextFromXmlChars(Child->ns->href) !=
                QLatin1String(XIncludeNamespaceUri)) {
            continue;
        }
        Includes.append(Child);
    }
    return Includes;
}

/**
 * @brief Collects the <xi:include> nodes under this node, file order.
 * @param Node The tree to walk, borrowed.
 * @param Out The includes found so far.
 */
static void CollectIncludeNodes(xmlNodePtr Node, QVector<xmlNodePtr>& Out)
{
    if (Node == nullptr) {
        return;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        if (TextFromXmlChars(Child->name) == QLatin1String("include") &&
            Child->ns != nullptr && Child->ns->href != nullptr &&
            TextFromXmlChars(Child->ns->href) ==
                QLatin1String(XIncludeNamespaceUri)) {
            Out.append(Child);
        }
        CollectIncludeNodes(Child, Out);
    }
}

QVector<xmlNodePtr> DocDocument::DocumentIncludeNodes(xmlNodePtr Root)
{
    QVector<xmlNodePtr> Includes;
    if (Root == nullptr) {
        return Includes;
    }
    CollectIncludeNodes(Root, Includes);
    return Includes;
}

QString DocDocument::ReferenceAnchorFromIncludeHref(const QString& Href)
{
    QString Base = Href.trimmed();
    int Slash = Base.lastIndexOf(QLatin1Char('/'));
    if (Slash >= 0) {
        Base = Base.mid(Slash + 1);
    }
    // reference.RFC.4324.xml carries RFC4324.
    QRegularExpression RfcPattern(
        QStringLiteral("^reference\\.RFC\\.(\\d+)\\.xml$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch Match = RfcPattern.match(Base);
    if (Match.hasMatch()) {
        return QStringLiteral("RFC") + Match.captured(1);
    }
    // Bug 428: a bibxml3 draft href carries the anchor without the
    // draft- prefix or the version: reference.I-D.draft-ietf-foo-13.xml
    // carries I-D.ietf-foo (the fetched file's own anchor). The
    // draft- form is checked first: the plain I-D form below would
    // otherwise keep the draft- prefix and the version.
    QRegularExpression DraftPattern(
        QStringLiteral("^reference\\.I-D\\.draft-(.+)-(\\d+)\\.xml$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch DraftMatch = DraftPattern.match(Base);
    if (DraftMatch.hasMatch()) {
        return QStringLiteral("I-D.") + DraftMatch.captured(1);
    }
    // The same draft written without the draft- prefix (an
    // unversioned or hand-written href) still loses its version.
    QRegularExpression DraftPlainPattern(
        QStringLiteral("^reference\\.I-D\\.(.+)-(\\d+)\\.xml$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch DraftPlainMatch =
        DraftPlainPattern.match(Base);
    if (DraftPlainMatch.hasMatch()) {
        return QStringLiteral("I-D.") + DraftPlainMatch.captured(1);
    }
    if (Base.endsWith(QStringLiteral(".xml"), Qt::CaseInsensitive)) {
        Base.chop(4);
    }
    if (Base.startsWith(QStringLiteral("reference."))) {
        Base = Base.mid(QStringLiteral("reference.").length());
    }
    return Base;
}

xmlNsPtr DocDocument::EnsureXIncludeNamespace(xmlNodePtr Rfc)
{
    if (Rfc == nullptr) {
        return nullptr;
    }
    for (xmlNsPtr Ns = Rfc->nsDef; Ns != nullptr; Ns = Ns->next) {
        if (Ns->href != nullptr &&
            TextFromXmlChars(Ns->href) ==
                QLatin1String(XIncludeNamespaceUri)) {
            return Ns;
        }
    }
    return xmlNewNs(Rfc,
                    reinterpret_cast<const xmlChar*>(XIncludeNamespaceUri),
                    reinterpret_cast<const xmlChar*>("xi"));
}

bool DocDocument::DocumentHasAnchor(xmlNodePtr Root, const QString& Anchor)
{
    QString Wanted = Anchor.trimmed();
    if (Root == nullptr || Wanted.isEmpty()) {
        return false;
    }
    return TreeHasAnchor(Root, Wanted);
}

xmlNodePtr DocDocument::FindNodeByAnchor(xmlNodePtr Root,
                                         const QString& Anchor)
{
    QString Wanted = Anchor.trimmed();
    if (Root == nullptr || Wanted.isEmpty()) {
        return nullptr;
    }
    return TreeNodeByAnchor(Root, Wanted);
}

/**
 * @brief Renames the target on every cross-reference under this node.
 * @param Node The tree to walk, borrowed.
 * @param OldTarget The target to replace.
 * @param NewTarget The target to put in its place.
 */
static void RenameXrefTargetsInTree(xmlNodePtr Node,
                                    const QString& OldTarget,
                                    const QString& NewTarget)
{
    if (Node == nullptr) {
        return;
    }
    if (IsElementKind(Node) &&
        TextFromXmlChars(Node->name) == QLatin1String("xref") &&
        DocDocument::NodeAttribute(Node, "target") == OldTarget) {
        DocDocument::SetNodeAttribute(Node, "target", NewTarget);
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        RenameXrefTargetsInTree(Child, OldTarget, NewTarget);
    }
}

void DocDocument::RenameXrefTargets(xmlNodePtr Root, const QString& OldTarget,
                                    const QString& NewTarget)
{
    if (Root == nullptr || OldTarget.isEmpty() || NewTarget.isEmpty() ||
        OldTarget == NewTarget) {
        return;
    }
    RenameXrefTargetsInTree(Root, OldTarget, NewTarget);
}

/**
 * @brief Collects the texts of the cross-references to an anchor.
 * @param Node The tree to walk, borrowed.
 * @param Anchor The anchor the xrefs point at.
 * @param Texts The texts found so far, distinct, in document order.
 */
static void CollectCitedTexts(xmlNodePtr Node, const QString& Anchor,
                              QStringList& Texts)
{
    if (Node == nullptr) {
        return;
    }
    if (IsElementKind(Node) &&
        TextFromXmlChars(Node->name) == QLatin1String("xref") &&
        DocDocument::NodeAttribute(Node, "target").trimmed() == Anchor) {
        QString Text = DocDocument::NodeText(Node).trimmed();
        if (!Text.isEmpty() && !Texts.contains(Text)) {
            Texts.append(Text);
        }
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        CollectCitedTexts(Child, Anchor, Texts);
    }
}

QStringList DocDocument::CitedTextsForAnchor(xmlNodePtr Root,
                                             const QString& Anchor)
{
    QStringList Texts;
    if (Root == nullptr || Anchor.trimmed().isEmpty()) {
        return Texts;
    }
    CollectCitedTexts(Root, Anchor.trimmed(), Texts);
    return Texts;
}

/**
 * @brief Counts the cross-references to an anchor under a node.
 * @param Node The tree to walk, borrowed.
 * @param Anchor The anchor the citations point at.
 * @return The number of citations under this node.
 */
static int CountCitationsInTree(xmlNodePtr Node, const QString& Anchor)
{
    if (Node == nullptr) {
        return 0;
    }
    int Count = 0;
    if (IsElementKind(Node) &&
        (TextFromXmlChars(Node->name) == QLatin1String("xref") ||
         TextFromXmlChars(Node->name) == QLatin1String("relref")) &&
        DocDocument::NodeAttribute(Node, "target").trimmed() == Anchor) {
        ++Count;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        Count += CountCitationsInTree(Child, Anchor);
    }
    return Count;
}

int DocDocument::CitationCountForAnchor(xmlNodePtr Root, const QString& Anchor)
{
    if (Root == nullptr || Anchor.trimmed().isEmpty()) {
        return 0;
    }
    return CountCitationsInTree(Root, Anchor.trimmed());
}

QVector<xmlNodePtr> DocDocument::ReferenceAuthors(xmlNodePtr Entry)
{
    xmlNodePtr Front = ChildElement(Entry, "front");
    if (Front == nullptr) {
        return QVector<xmlNodePtr>();
    }
    return ChildElements(Front, "author");
}

QString DocDocument::ReferenceDatePart(xmlNodePtr Entry, const char* Part)
{
    if (Entry == nullptr || Part == nullptr) {
        return QString();
    }
    xmlNodePtr Front = ChildElement(Entry, "front");
    xmlNodePtr DateNode = Front != nullptr ? ChildElement(Front, "date") : nullptr;
    if (DateNode == nullptr) {
        return QString();
    }
    return NodeAttribute(DateNode, Part);
}

QString DocDocument::AuthorAttribute(xmlNodePtr Author, const char* Name)
{
    return NodeAttribute(Author, Name);
}

void DocDocument::SetAuthorAttribute(xmlNodePtr Author, const char* Name,
                                     const QString& Value)
{
    SetNodeAttribute(Author, Name, Value);
}

QString DocDocument::AuthorOrganization(xmlNodePtr Author)
{
    return ChildText(Author, "organization");
}

void DocDocument::SetAuthorOrganization(xmlNodePtr Author,
                                        const QString& Organization)
{
    if (Author == nullptr) {
        return;
    }
    xmlNodePtr OrganizationNode = ChildElement(Author, "organization");
    if (Organization.trimmed().isEmpty()) {
        if (OrganizationNode != nullptr) {
            UnlinkAndFreeNode(OrganizationNode);
        }
        return;
    }
    if (OrganizationNode == nullptr) {
        OrganizationNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("organization"));
        if (OrganizationNode == nullptr) {
            return;
        }
        xmlNodePtr Address = ChildElement(Author, "address");
        if (Address != nullptr) {
            xmlAddPrevSibling(Address, OrganizationNode);
        } else {
            xmlAddChild(Author, OrganizationNode);
        }
    }
    SetNodeText(OrganizationNode, Organization.trimmed());
}

/**
 * @brief The <address> element of an author, creating it when missing.
 * @param Author The <author> element.
 * @return The address element, or nullptr when there is no author.
 */
static xmlNodePtr EnsureAuthorAddress(xmlNodePtr Author)
{
    if (Author == nullptr) {
        return nullptr;
    }
    xmlNodePtr Address = DocDocument::ChildElement(Author, "address");
    if (Address != nullptr) {
        return Address;
    }
    Address = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("address"));
    if (Address == nullptr) {
        return nullptr;
    }
    xmlAddChild(Author, Address);
    return Address;
}

/**
 * @brief The <postal> element of an author, creating it when missing.
 * @param Author The <author> element.
 * @return The postal element, or nullptr when there is no author.
 */
static xmlNodePtr EnsureAuthorPostal(xmlNodePtr Author)
{
    xmlNodePtr Address = EnsureAuthorAddress(Author);
    if (Address == nullptr) {
        return nullptr;
    }
    xmlNodePtr Postal = DocDocument::ChildElement(Address, "postal");
    if (Postal != nullptr) {
        return Postal;
    }
    Postal = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("postal"));
    if (Postal == nullptr) {
        return nullptr;
    }
    xmlNodePtr First = Address->children;
    if (First != nullptr) {
        xmlAddPrevSibling(First, Postal);
    } else {
        xmlAddChild(Address, Postal);
    }
    return Postal;
}

/**
 * @brief Removes an empty <postal> element, and an <address> left empty by it.
 * @param Author The <author> element.
 */
static void PruneEmptyAuthorAddress(xmlNodePtr Author)
{
    if (Author == nullptr) {
        return;
    }
    xmlNodePtr Address = DocDocument::ChildElement(Author, "address");
    if (Address == nullptr) {
        return;
    }
    xmlNodePtr Postal = DocDocument::ChildElement(Address, "postal");
    if (Postal != nullptr && Postal->children == nullptr &&
        Postal->properties == nullptr && Postal->nsDef == nullptr) {
        UnlinkAndFreeNode(Postal);
    }
    if (Address->children == nullptr && Address->properties == nullptr &&
        Address->nsDef == nullptr) {
        UnlinkAndFreeNode(Address);
    }
}

QString DocDocument::AuthorContactField(xmlNodePtr Author, const char* Field)
{
    if (Author == nullptr || Field == nullptr) {
        return QString();
    }
    xmlNodePtr Address = ChildElement(Author, "address");
    return ChildText(Address, Field);
}

void DocDocument::SetAuthorContactField(xmlNodePtr Author, const char* Field,
                                        const QString& Value)
{
    if (Author == nullptr || Field == nullptr) {
        return;
    }
    QString FieldName = QString::fromUtf8(Field);
    if (FieldName != QLatin1String("email") &&
        FieldName != QLatin1String("phone") &&
        FieldName != QLatin1String("uri")) {
        return;
    }
    xmlNodePtr Address = EnsureAuthorAddress(Author);
    if (Address == nullptr) {
        return;
    }
    xmlNodePtr FieldNode = ChildElement(Address, Field);
    if (Value.trimmed().isEmpty()) {
        if (FieldNode != nullptr) {
            UnlinkAndFreeNode(FieldNode);
        }
        PruneEmptyAuthorAddress(Author);
        return;
    }
    if (FieldNode == nullptr) {
        FieldNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>(Field));
        if (FieldNode == nullptr) {
            return;
        }
        // The address order is postal, phone, facsimile, email,
        // uri: a phone goes before the email and uri, an email
        // before the uri, a uri last.
        xmlNodePtr Before = nullptr;
        if (FieldName == QLatin1String("phone")) {
            Before = ChildElement(Address, "email");
            if (Before == nullptr) {
                Before = ChildElement(Address, "uri");
            }
        } else if (FieldName == QLatin1String("email")) {
            Before = ChildElement(Address, "uri");
        }
        if (Before != nullptr) {
            xmlAddPrevSibling(Before, FieldNode);
        } else {
            xmlAddChild(Address, FieldNode);
        }
    }
    SetNodeText(FieldNode, Value.trimmed());
}

QString DocDocument::AuthorPostalPart(xmlNodePtr Author, const char* Part)
{
    if (Author == nullptr || Part == nullptr) {
        return QString();
    }
    xmlNodePtr Address = ChildElement(Author, "address");
    xmlNodePtr Postal = Address != nullptr ? ChildElement(Address, "postal")
                                           : nullptr;
    return ChildText(Postal, Part);
}

void DocDocument::SetAuthorPostalPart(xmlNodePtr Author, const char* Part,
                                      const QString& Value)
{
    if (Author == nullptr || Part == nullptr) {
        return;
    }
    if (!IsPostalPartName(QString::fromUtf8(Part))) {
        return;
    }
    xmlNodePtr Postal = EnsureAuthorPostal(Author);
    if (Postal == nullptr) {
        return;
    }
    xmlNodePtr PartNode = ChildElement(Postal, Part);
    if (Value.trimmed().isEmpty()) {
        if (PartNode != nullptr) {
            UnlinkAndFreeNode(PartNode);
        }
        PruneEmptyAuthorAddress(Author);
        return;
    }
    if (PartNode == nullptr) {
        // A structured part switches the postal address to the
        // structured form: any free-form lines go.
        for (xmlNodePtr Child : CollectChildren(Postal)) {
            if (NodeNameEquals(Child, "postalLine")) {
                UnlinkAndFreeNode(Child);
            }
        }
        PartNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>(Part));
        if (PartNode == nullptr) {
            return;
        }
        // The conventional order is post office box, street,
        // extended address, city area, city, region, code,
        // country, sorting code: the part goes before the first
        // part that follows it in that order.
        static const char* Order[] = {
            "pobox", "street", "extaddr", "cityarea", "city", "region",
            "code", "country", "sortingcode"
        };
        int Wanted = -1;
        for (int i = 0; i < 9; ++i) {
            if (QString::fromUtf8(Part) == QLatin1String(Order[i])) {
                Wanted = i;
                break;
            }
        }
        xmlNodePtr Before = nullptr;
        for (xmlNodePtr Child = Postal->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            QString ChildName = TextFromXmlChars(Child->name);
            for (int i = Wanted + 1; i < 9; ++i) {
                if (ChildName == QLatin1String(Order[i])) {
                    Before = Child;
                    break;
                }
            }
            if (Before != nullptr) {
                break;
            }
        }
        if (Before != nullptr) {
            xmlAddPrevSibling(Before, PartNode);
        } else {
            xmlAddChild(Postal, PartNode);
        }
    }
    SetNodeText(PartNode, Value.trimmed());
}

bool DocDocument::AuthorPostalUsesLines(xmlNodePtr Author)
{
    if (Author == nullptr) {
        return false;
    }
    xmlNodePtr Address = ChildElement(Author, "address");
    xmlNodePtr Postal = Address != nullptr ? ChildElement(Address, "postal")
                                           : nullptr;
    if (Postal == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Postal->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        QString Name = TextFromXmlChars(Child->name);
        if (Name == QLatin1String("postalLine")) {
            return true;
        }
        if (IsPostalPartName(Name)) {
            return false;
        }
    }
    return false;
}

QStringList DocDocument::AuthorPostalLines(xmlNodePtr Author)
{
    QStringList Lines;
    if (Author == nullptr) {
        return Lines;
    }
    xmlNodePtr Address = ChildElement(Author, "address");
    xmlNodePtr Postal = Address != nullptr ? ChildElement(Address, "postal")
                                           : nullptr;
    for (xmlNodePtr Node : ChildElements(Postal, "postalLine")) {
        Lines.append(NodeText(Node).trimmed());
    }
    return Lines;
}

void DocDocument::SetAuthorPostalLines(xmlNodePtr Author,
                                       const QVector<QString>& Lines)
{
    if (Author == nullptr) {
        return;
    }
    xmlNodePtr Postal = nullptr;
    if (!Lines.isEmpty()) {
        Postal = EnsureAuthorPostal(Author);
        if (Postal == nullptr) {
            return;
        }
    } else {
        xmlNodePtr Address = ChildElement(Author, "address");
        Postal = Address != nullptr ? ChildElement(Address, "postal") : nullptr;
        if (Postal == nullptr) {
            return;
        }
    }
    // Lines switch the postal address to the free-form form: any
    // structured parts go.
    for (xmlNodePtr Child : CollectChildren(Postal)) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("postalLine") || IsPostalPartName(Name)) {
                UnlinkAndFreeNode(Child);
            }
        }
    }
    for (const QString& Line : Lines) {
        QByteArray LineUtf8 = Utf8Bytes(Line.trimmed());
        xmlNodePtr LineNode = xmlNewTextChild(Postal, nullptr,
            reinterpret_cast<const xmlChar*>("postalLine"),
            reinterpret_cast<const xmlChar*>(LineUtf8.constData()));
        Q_UNUSED(LineNode);
    }
    PruneEmptyAuthorAddress(Author);
}

// Bug 561: the preserved-content descriptions are defined with the
// other preserved-content helpers, below. The boolean for an author
// is derived from its descriptions, so the two can never disagree.
static void AppendAuthorPreservedDescriptions(xmlNodePtr Author,
                                              QStringList& Descriptions);

bool DocDocument::AuthorHasPreservedContent(xmlNodePtr Author)
{
    // Bug 561: the boolean is derived from the descriptive walk,
    // so the two can never disagree.
    QStringList Descriptions;
    AppendAuthorPreservedDescriptions(Author, Descriptions);
    return !Descriptions.isEmpty();
}

/**
 * @brief The words of a full name, split on whitespace.
 * @param Fullname The full name.
 * @return The words, with empty parts skipped.
 */
static QStringList SplitFullnameWords(const QString& Fullname)
{
    return Fullname.trimmed().split(QRegularExpression(QStringLiteral("\\s+")),
                                    Qt::SkipEmptyParts);
}

xmlNodePtr DocDocument::AuthorNodeFromFullname(const QString& Fullname,
                                               const QString& Organization,
                                               const QString& Email)
{
    xmlNodePtr Author = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("author"));
    if (Author == nullptr) {
        return nullptr;
    }
    QString CleanName = Fullname.trimmed();
    QString CleanOrganization = Organization.trimmed();
    QString CleanEmail = Email.trimmed();
    if (!CleanName.isEmpty()) {
        SetNodeAttribute(Author, "fullname", CleanName);
    }
    QString Initials = InitialsFromFullname(CleanName);
    if (!Initials.isEmpty()) {
        SetNodeAttribute(Author, "initials", Initials);
    }
    QString Surname = SurnameFromFullname(CleanName);
    if (!Surname.isEmpty()) {
        SetNodeAttribute(Author, "surname", Surname);
    }
    if (!CleanOrganization.isEmpty()) {
        QByteArray OrganizationUtf8 = Utf8Bytes(CleanOrganization);
        xmlNewTextChild(Author, nullptr,
                        reinterpret_cast<const xmlChar*>("organization"),
                        reinterpret_cast<const xmlChar*>(OrganizationUtf8.constData()));
    }
    if (!CleanEmail.isEmpty()) {
        xmlNodePtr Address = xmlNewChild(Author, nullptr,
            reinterpret_cast<const xmlChar*>("address"), nullptr);
        if (Address != nullptr) {
            QByteArray EmailUtf8 = Utf8Bytes(CleanEmail);
            xmlNewTextChild(Address, nullptr,
                            reinterpret_cast<const xmlChar*>("email"),
                            reinterpret_cast<const xmlChar*>(EmailUtf8.constData()));
        }
    }
    return Author;
}

QString DocDocument::SurnameFromFullname(const QString& Fullname)
{
    QStringList Words = SplitFullnameWords(Fullname);
    if (Words.isEmpty()) {
        return QString();
    }
    return Words.last();
}

QString DocDocument::InitialsFromFullname(const QString& Fullname)
{
    QStringList Words = SplitFullnameWords(Fullname);
    if (Words.size() < 2) {
        return QString();
    }
    Words.removeLast();
    QString Initials;
    for (const QString& Word : Words) {
        Initials += Word.left(1) + QStringLiteral(".");
    }
    return Initials;
}

xmlNodePtr DocDocument::ExampleAbstractNode()
{
    xmlNodePtr Paragraph = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("t"));
    if (Paragraph == nullptr) {
        return nullptr;
    }
    SetNodeText(Paragraph, QStringLiteral(
        "This is an example of an abstract. It is a short "
        "paragraph that gives an overview of the document "
        "in order to help the reader determine whether or "
        "not they are interested in reading further."));
    return Paragraph;
}

bool DocDocument::IsRequiredSectionTitle(const QString& Title)
{
    return Title == QStringLiteral("Introduction") ||
        Title == QStringLiteral("Security Considerations") ||
        Title == QStringLiteral("IANA Considerations");
}

bool DocDocument::IsRecommendedSectionTitle(const QString& Title)
{
    return Title == QStringLiteral("Privacy Considerations") ||
        Title == QStringLiteral("Implementation Status");
}

QStringList DocDocument::SplitParagraphs(const QString& Text)
{
    QStringList Paragraphs;
    QStringList Blocks = Text.split(
        QRegularExpression(QStringLiteral("\r?\n\\s*\r?\n")),
        Qt::SkipEmptyParts);
    for (const QString& Block : Blocks) {
        QString Paragraph = Block;
        Paragraph.replace(QRegularExpression(QStringLiteral("\\s+")),
                          QStringLiteral(" "));
        Paragraph = Paragraph.trimmed();
        if (!Paragraph.isEmpty()) {
            Paragraphs.append(Paragraph);
        }
    }
    return Paragraphs;
}

QString DocDocument::JoinParagraphs(const QStringList& Paragraphs)
{
    return Paragraphs.join(QStringLiteral("\n\n"));
}

/**
 * @brief True when a node holds a comment containing "--".
 * @param Node The node to search.
 * @return True when such a comment is found below the node.
 */
static bool DescendantHoldsBadComment(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsCommentKind(Child)) {
            if (DocDocument::NodeText(Child).contains(QStringLiteral("--"))) {
                return true;
            }
            continue;
        }
        if (DescendantHoldsBadComment(Child)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief True when one editable body node holds a comment containing "--".
 *
 * A bare comment node is checked itself; a <t> is checked through
 * all its descendants; a list is checked through its items only,
 * since comments between items were hoisted out of the runs and
 * are not flagged. Figures, tables, and source code are not
 * checked: their comments never reached the old run walk either.
 * @param Node The body node.
 * @return True when a bad comment is found.
 */
static bool BodyNodeHoldsBadComment(xmlNodePtr Node)
{
    if (IsCommentKind(Node)) {
        return DocDocument::NodeText(Node).contains(QStringLiteral("--"));
    }
    if (!IsElementKind(Node)) {
        return false;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("t")) {
        return DescendantHoldsBadComment(Node);
    }
    if (IsBlockListName(Name)) {
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (DescendantHoldsBadComment(Child)) {
                return true;
            }
        }
        return false;
    }
    return false;
}

/**
 * @brief True when any body node of a parent holds a bad comment.
 * @param Parent The section, abstract, or note.
 * @return True when a bad comment is found.
 */
static bool BodyNodesHoldBadComment(xmlNodePtr Parent)
{
    for (xmlNodePtr Node : DocDocument::BodyNodes(Parent)) {
        if (BodyNodeHoldsBadComment(Node)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief True when any section holds a bad comment, recursing into children.
 * @param Sections The sections to search.
 * @return True when a bad comment is found.
 */
static bool SectionsHoldBadComment(const QVector<xmlNodePtr>& Sections)
{
    for (xmlNodePtr Section : Sections) {
        if (BodyNodesHoldBadComment(Section)) {
            return true;
        }
        if (SectionsHoldBadComment(DocDocument::ChildSectionNodes(Section))) {
            return true;
        }
    }
    return false;
}

QStringList DocDocument::Problems() const
{
    QStringList Found;
    if (DocName().trimmed().isEmpty()) {
        Found.append(QStringLiteral("The draft name is empty."));
    }
    if (Title().trimmed().isEmpty()) {
        Found.append(QStringLiteral("The title is empty."));
    }
    // The abbreviated title is mandatory and at most 40
    // characters. The edit field caps typing at 40; this check
    // covers values loaded from a file.
    if (TitleAbbrev().trimmed().isEmpty()) {
        Found.append(QStringLiteral("The abbreviated title is empty."));
    } else if (TitleAbbrev().trimmed().size() > 40) {
        Found.append(QStringLiteral("The abbreviated title is longer than 40 characters."));
    }
    // A title holding non-ASCII characters needs its ASCII form.
    bool TitleHasNonAscii = false;
    for (QChar Character : Title()) {
        if (Character.unicode() > 0x7F) {
            TitleHasNonAscii = true;
            break;
        }
    }
    if (TitleHasNonAscii && TitleAscii().trimmed().isEmpty()) {
        Found.append(QStringLiteral("The title holds non-ASCII characters, but the ASCII title is empty."));
    }
    QVector<xmlNodePtr> Authors = AuthorNodes();
    if (Authors.isEmpty()) {
        Found.append(QStringLiteral("There are no authors."));
    } else {
        for (xmlNodePtr Author : Authors) {
            if (AuthorAttribute(Author, "fullname").trimmed().isEmpty()) {
                Found.append(QStringLiteral("An author has no name."));
                break;
            }
        }
    }
    if (TopSectionNodes().isEmpty()) {
        Found.append(QStringLiteral("There are no sections."));
    }
    // Reference anchors must be present and unique among
    // themselves: the editor edits them, so a problem here is
    // fixable in the outline. Anchors on sections and other
    // preserved content are left to schema validation, since the
    // editor does not edit them. Nested lists are walked too,
    // so an anchor shared with a nested list is caught.
    QSet<QString> ReferenceAnchors;
    for (const QString& Path : ReferenceGroupPaths()) {
        xmlNodePtr Group = ReferenceGroupAtPath(Path);
        if (Group == nullptr) {
            continue;
        }
        QString GroupAnchor = NodeAttribute(Group, "anchor").trimmed();
        if (!GroupAnchor.isEmpty()) {
            if (ReferenceAnchors.contains(GroupAnchor)) {
                Found.append(QStringLiteral("Two reference lists share the anchor \"%1\".").arg(GroupAnchor));
            } else {
                ReferenceAnchors.insert(GroupAnchor);
            }
        }
        for (xmlNodePtr Entry : ReferenceEntries(Group)) {
            QString EntryAnchor = NodeAttribute(Entry, "anchor").trimmed();
            if (EntryAnchor.isEmpty()) {
                Found.append(QStringLiteral("A reference has no anchor."));
                break;
            }
            if (ReferenceAnchors.contains(EntryAnchor)) {
                Found.append(QStringLiteral("Two references share the anchor \"%1\".").arg(EntryAnchor));
            } else {
                ReferenceAnchors.insert(EntryAnchor);
            }
        }
    }
    // A series info row needs its name and its value: the
    // schema requires both attributes. The one exception is the
    // status-row form of RFC 7991 section 2.47: a row carrying a
    // status may use an empty name. The Internet-Draft row's
    // value is generated from the draft name on save, so only
    // its name is checked here.
    bool SeriesNameMissing = false;
    bool SeriesValueMissing = false;
    for (xmlNodePtr Info : SeriesInfoNodes()) {
        bool HasStatus = HasNodeAttribute(Info, "status");
        QString InfoName = NodeAttribute(Info, "name").trimmed();
        QString InfoValue = NodeAttribute(Info, "value").trimmed();
        if (InfoName.isEmpty() && !HasStatus) {
            SeriesNameMissing = true;
        } else if (InfoValue.isEmpty() && !HasStatus &&
                   InfoName != QLatin1String("Internet-Draft")) {
            SeriesValueMissing = true;
        }
    }
    if (SeriesNameMissing) {
        Found.append(QStringLiteral("A series info row has no name."));
    }
    if (SeriesValueMissing) {
        Found.append(QStringLiteral("A series info row has no value."));
    }
    // A comment holding "--" cannot be written: XML forbids a
    // double hyphen inside a comment, and the file would not
    // parse again.
    xmlNodePtr Abstract = ChildElement(FrontNode(), "abstract");
    bool BadComment = false;
    if (Abstract != nullptr && BodyNodesHoldBadComment(Abstract)) {
        BadComment = true;
    }
    if (!BadComment && SectionsHoldBadComment(TopSectionNodes())) {
        BadComment = true;
    }
    if (!BadComment) {
        for (xmlNodePtr Note : NoteNodes()) {
            if (BodyNodesHoldBadComment(Note)) {
                BadComment = true;
                break;
            }
        }
    }
    if (BadComment) {
        Found.append(QStringLiteral(
            "A comment contains \"--\", which XML does not allow inside a comment."));
    }
    return Found;
}

/**
 * @brief The display location for a literal line: the section
 *        path when one is known, else the fallback label.
 * @param Path The section path, empty outside sections.
 * @param Label The fallback, such as the abstract or the back matter.
 * @return The location phrase for the message.
 */
static QString LiteralLineLocation(const QString& Path, const QString& Label)
{
    if (Path.isEmpty()) {
        return Label;
    }
    return QStringLiteral("section \"%1\"").arg(Path);
}

/**
 * @brief Appends one description per over-long line in literal text.
 *
 * Lines split on \n; a trailing \r is stripped before counting,
 * since loaded content may carry CRLF endings. The line number
 * reported is the FILE line: the element's own line plus the
 * line's index within the block, since the block's text starts on
 * the element's start-tag line and each newline advances one file
 * line. When the element carries no file line (a node the editor
 * created, not one read from the file), the number is labelled
 * block-relative instead. The start of the line's text is included
 * so the line can be found by content even when the file has moved on.
 * Bug 547: the file line is reported only when TrustFileLine says the
 * element's ->line is a file line. Nodes rebuilt from the text pane
 * carry a fragment-relative line (a figure re-parsed from its
 * serialised payload puts its artwork on line 2) or no line at all,
 * so a "file line" read from them would be a wrong precise number.
 * When the line is not trusted, the message falls back to the line's
 * position within its block, which never claims a file line.
 * @param Element The <sourcecode> or <artwork> element holding the text.
 * @param Text The literal text to check.
 * @param Kind The block kind for the message, such as "sourcecode".
 * @param Location The display location for the message.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when Element->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectLongLiteralLines(xmlNodePtr Element, const QString& Text,
                                    const QString& Kind, const QString& Location,
                                    QStringList& Found, bool TrustFileLine)
{
    int ElementLine = 0;
    if (TrustFileLine && Element != nullptr) {
        ElementLine = static_cast<int>(Element->line);
    }
    const QStringList Lines = Text.split(QLatin1Char('\n'));
    for (int Index = 0; Index < Lines.size(); ++Index) {
        QString Line = Lines.at(Index);
        if (Line.endsWith(QLatin1Char('\r'))) {
            Line.chop(1);
        }
        if (Line.size() > MaxLiteralLineLength) {
            QString Shown = Line.trimmed();
            if (Shown.size() > 60) {
                Shown = Shown.left(60) + QStringLiteral("...");
            }
            if (ElementLine > 0) {
                Found.append(QStringLiteral("%1 in %2, file line %3: %4 characters (limit %5): %6")
                                 .arg(Kind, Location,
                                      QString::number(ElementLine + Index),
                                      QString::number(Line.size()),
                                      QString::number(MaxLiteralLineLength),
                                      Shown));
            } else {
                Found.append(QStringLiteral("%1 in %2, line %3 of the block: %4 characters (limit %5): %6")
                                 .arg(Kind, Location,
                                      QString::number(Index + 1),
                                      QString::number(Line.size()),
                                      QString::number(MaxLiteralLineLength),
                                      Shown));
            }
        }
    }
}

/**
 * @brief The literal text of an element: its direct text and CDATA
 *        children, joined in order.
 * @param Node The element.
 * @return The text; comments and other children add nothing.
 */
static QString DirectTextContent(xmlNodePtr Node)
{
    QString Text;
    if (Node == nullptr) {
        return Text;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            Text += DocDocument::NodeText(Child);
        }
    }
    return Text;
}

/**
 * @brief Appends descriptions for over-long lines in a preserved tree.
 *
 * A <sourcecode> element contributes its text, unless a src
 * attribute says the content lives in another file. An <artwork>
 * element contributes its text only when it holds no element
 * (an <svg> makes it an image) and its type is absent or
 * ascii-art. Any other element is walked for nested literal
 * blocks; entering a <section> with a name retitles the location
 * to that section, so appendix content names its appendix.
 * @param Node The node to search.
 * @param Path The section path so far, empty outside sections.
 * @param Label The fallback location when no section is known.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectPreservedLiteralLines(xmlNodePtr Node, const QString& Path,
                                         const QString& Label,
                                         QStringList& Found, bool TrustFileLine)
{
    if (!IsElementKind(Node)) {
        return;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("sourcecode")) {
        if (!DocDocument::HasNodeAttribute(Node, "src")) {
            CollectLongLiteralLines(Node, DirectTextContent(Node),
                                    QStringLiteral("sourcecode"),
                                    LiteralLineLocation(Path, Label), Found,
                                    TrustFileLine);
        }
        return;
    }
    if (Name == QLatin1String("artwork")) {
        bool HasElement = false;
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                HasElement = true;
                break;
            }
        }
        QString Type = DocDocument::NodeAttribute(Node, "type");
        if (!HasElement &&
            !DocDocument::HasNodeAttribute(Node, "src") &&
            (Type.isEmpty() || Type == QLatin1String("ascii-art"))) {
            CollectLongLiteralLines(Node, DirectTextContent(Node),
                                    QStringLiteral("artwork"),
                                    LiteralLineLocation(Path, Label), Found,
                                    TrustFileLine);
        }
        return;
    }
    QString ChildPath = Path;
    if (Name == QLatin1String("section")) {
        QString Title = DocDocument::SectionTitle(Node);
        if (!Title.isEmpty()) {
            ChildPath = Path.isEmpty()
                ? Title : Path + QStringLiteral(" > ") + Title;
        }
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        CollectPreservedLiteralLines(Child, ChildPath, Label, Found,
                                     TrustFileLine);
    }
}

/**
 * @brief Appends descriptions for over-long lines in one modeled body node.
 *
 * A <sourcecode> node contributes its literal text. A figure,
 * artset, or artwork node contributes its ASCII-art versions:
 * SVG versions are skipped, and so are versions of another type,
 * such as binary, whose text is not rendered as literal lines.
 * Any other modeled node holds prose, which xml2rfc re-wraps.
 * @param Node The body node.
 * @param Location The display location for the message.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectModeledLiteralLines(xmlNodePtr Node, const QString& Location,
                                       QStringList& Found, bool TrustFileLine)
{
    if (!IsElementKind(Node)) {
        return;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("sourcecode")) {
        if (!DocDocument::HasNodeAttribute(Node, "src")) {
            CollectLongLiteralLines(Node, DocDocument::NodeText(Node),
                                    QStringLiteral("sourcecode"),
                                    Location, Found, TrustFileLine);
        }
        return;
    }
    QVector<xmlNodePtr> Artworks;
    if (Name == QLatin1String("artwork")) {
        Artworks.append(Node);
    } else if (Name == QLatin1String("artset")) {
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child) &&
                DocDocument::NodeNameEquals(Child, "artwork")) {
                Artworks.append(Child);
            }
        }
    } else if (Name == QLatin1String("figure")) {
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (DocDocument::NodeNameEquals(Child, "artwork")) {
                Artworks.append(Child);
            } else if (DocDocument::NodeNameEquals(Child, "artset")) {
                for (xmlNodePtr Version = Child->children; Version != nullptr;
                     Version = Version->next) {
                    if (IsElementKind(Version) &&
                        DocDocument::NodeNameEquals(Version, "artwork")) {
                        Artworks.append(Version);
                    }
                }
            }
        }
    } else {
        return;
    }
    for (int Index = 0; Index < Artworks.size(); ++Index) {
        xmlNodePtr Artwork = Artworks.at(Index);
        bool HasElement = false;
        for (xmlNodePtr Child = Artwork->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                HasElement = true;
                break;
            }
        }
        QString Type = DocDocument::NodeAttribute(Artwork, "type");
        if (HasElement || (!Type.isEmpty() &&
                           Type != QLatin1String("ascii-art"))) {
            continue;
        }
        QString Kind = QStringLiteral("artwork");
        if (Artworks.size() > 1) {
            Kind = QStringLiteral("artwork version %1").arg(Index + 1);
        }
        CollectLongLiteralLines(Artwork, DirectTextContent(Artwork), Kind, Location,
                                Found, TrustFileLine);
    }
}

/**
 * @brief Appends descriptions for over-long lines in sections.
 *
 * Each section contributes its body nodes and its preserved
 * nodes, then its children, with the section path extended.
 * A section without a title shows as "(no title)" in the path.
 * @param Sections The sections to search.
 * @param ParentPath The enclosing section path, empty at the top.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectSectionLiteralLines(const QVector<xmlNodePtr>& Sections,
                                       const QString& ParentPath,
                                       QStringList& Found, bool TrustFileLine)
{
    for (xmlNodePtr Section : Sections) {
        QString Title = DocDocument::SectionTitle(Section).trimmed();
        if (Title.isEmpty()) {
            Title = QStringLiteral("(no title)");
        }
        QString Path = ParentPath.isEmpty()
            ? Title : ParentPath + QStringLiteral(" > ") + Title;
        QString Location = LiteralLineLocation(Path, QString());
        for (xmlNodePtr Node : DocDocument::BodyNodes(Section)) {
            CollectModeledLiteralLines(Node, Location, Found, TrustFileLine);
        }
        for (const DocPreservedItem& Item :
             DocDocument::PreservedBodyNodes(Section)) {
            CollectPreservedLiteralLines(Item.Node, Path, QString(), Found,
                                         TrustFileLine);
        }
        CollectSectionLiteralLines(DocDocument::ChildSectionNodes(Section),
                                   Path, Found, TrustFileLine);
    }
}

/**
 * @brief True when a child of a parent is a modeled front child.
 *
 * The modeled set is title, seriesInfo, author, date, area,
 * workgroup, keyword, abstract, note, and boilerplate (Bug 565).
 * Only the first title
 * and the first abstract count as modeled; later ones are
 * preserved, as the old reader kept only the first.
 * @param Child The child node.
 * @param SawTitle Set to true once a title has been seen.
 * @param SawAbstract Set to true once an abstract has been seen.
 * @return True when the child is modeled front content.
 */
static bool IsModeledFrontChild(xmlNodePtr Child, bool& SawTitle,
                                bool& SawAbstract)
{
    if (!IsElementKind(Child)) {
        return false;
    }
    QString Name = TextFromXmlChars(Child->name);
    if (Name == QLatin1String("title")) {
        if (SawTitle) {
            return false;
        }
        SawTitle = true;
        return true;
    }
    if (Name == QLatin1String("abstract")) {
        if (SawAbstract) {
            return false;
        }
        SawAbstract = true;
        return true;
    }
    return Name == QLatin1String("seriesInfo") ||
        Name == QLatin1String("author") ||
        Name == QLatin1String("date") ||
        Name == QLatin1String("area") ||
        Name == QLatin1String("workgroup") ||
        Name == QLatin1String("keyword") ||
        Name == QLatin1String("note") ||
        Name == QLatin1String("boilerplate");
}

/**
 * @brief Appends descriptions for over-long lines in one reference entry.
 *
 * The modeled front children (the first title and date, series
 * info, authors) and the first stream are skipped; anything else
 * in the entry is walked as preserved content.
 * @param Entry The <reference> node, borrowed.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectReferenceEntryLiteralLines(xmlNodePtr Entry,
                                              QStringList& Found,
                                              bool TrustFileLine)
{
    QString EntryAnchor = DocDocument::NodeAttribute(Entry, "anchor").trimmed();
    QString EntryLabel = EntryAnchor.isEmpty()
        ? QStringLiteral("a reference")
        : QStringLiteral("reference \"%1\"").arg(EntryAnchor);
    xmlNodePtr EntryFront = DocDocument::ChildElement(Entry, "front");
    if (EntryFront != nullptr) {
        bool SawEntryTitle = false;
        bool SawEntryDate = false;
        for (xmlNodePtr Child = EntryFront->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("title")) {
                if (SawEntryTitle) {
                    CollectPreservedLiteralLines(Child, QString(),
                                                 EntryLabel, Found,
                                                 TrustFileLine);
                } else {
                    SawEntryTitle = true;
                }
                continue;
            }
            if (Name == QLatin1String("date")) {
                if (SawEntryDate) {
                    CollectPreservedLiteralLines(Child, QString(),
                                                 EntryLabel, Found,
                                                 TrustFileLine);
                } else {
                    SawEntryDate = true;
                }
                continue;
            }
            if (Name == QLatin1String("seriesInfo") ||
                Name == QLatin1String("author")) {
                continue;
            }
            CollectPreservedLiteralLines(Child, QString(), EntryLabel,
                                         Found, TrustFileLine);
        }
    }
    bool SawStream = false;
    for (xmlNodePtr Child = Entry->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        QString Name = TextFromXmlChars(Child->name);
        if (Name == QLatin1String("front")) {
            continue;
        }
        if (Name == QLatin1String("stream") && !SawStream) {
            SawStream = true;
            continue;
        }
        CollectPreservedLiteralLines(Child, QString(), EntryLabel,
                                     Found, TrustFileLine);
    }
}

/**
 * @brief Appends descriptions for over-long lines in one reference list.
 *
 * Preserved children of the list and of its entries are walked;
 * a nested list is walked in turn, under its own label, instead
 * of being treated as preserved content. A reference group is
 * walked the same way: its entries are walked one by one.
 * @param Group The <references> node, borrowed.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectReferenceGroupLiteralLines(xmlNodePtr Group,
                                              QStringList& Found,
                                              bool TrustFileLine)
{
    QString GroupName = DocDocument::SectionTitle(Group);
    QString GroupLabel = GroupName.trimmed().isEmpty()
        ? QStringLiteral("a reference list")
        : QStringLiteral("reference list \"%1\"").arg(GroupName.trimmed());
    for (xmlNodePtr Child = Group->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        if (DocDocument::NodeNameEquals(Child, "reference") ||
            DocDocument::NodeNameEquals(Child, "name")) {
            continue;
        }
        if (DocDocument::NodeNameEquals(Child, "references")) {
            CollectReferenceGroupLiteralLines(Child, Found, TrustFileLine);
            continue;
        }
        if (DocDocument::NodeNameEquals(Child, "referencegroup")) {
            for (xmlNodePtr Entry : DocDocument::ReferenceEntries(Child)) {
                CollectReferenceEntryLiteralLines(Entry, Found, TrustFileLine);
            }
            continue;
        }
        CollectPreservedLiteralLines(Child, QString(), GroupLabel, Found,
                                     TrustFileLine);
    }
    for (xmlNodePtr Entry : DocDocument::ReferenceEntries(Group)) {
        CollectReferenceEntryLiteralLines(Entry, Found, TrustFileLine);
    }
}

/**
 * @brief Appends the over-long literal lines in one <rfc> tree.
 *
 * This is the walk LongLiteralLines runs, written to work on any
 * <rfc> tree, not only the model's own: the front, middle, and
 * back are found from the root passed in, and every helper it
 * calls is a static tree walk. The model tree's nodes are rebuilt
 * from the text pane, so their ->line is fragment-relative or
 * zero and cannot supply a file line; LongLiteralLines therefore
 * runs this walk on a fresh parse of the text that will be
 * written, whose nodes carry the file's own line numbers.
 * @param Rfc The <rfc> root element of the tree to walk.
 * @param Found The descriptions, appended to.
 * @param TrustFileLine True when a node's ->line is a file line and may be
 *        reported as one; false forces the block-relative label.
 */
static void CollectLiteralLinesFromRoot(xmlNodePtr Rfc, QStringList& Found,
                                        bool TrustFileLine)
{
    if (Rfc == nullptr) {
        return;
    }
    // Document order: the <rfc> level, the front matter, the
    // abstract, the notes, the middle sections, the unmodeled
    // middle items, the references, and the back matter.
    bool SawFront = false;
    bool SawMiddle = false;
    bool SawBack = false;
    for (xmlNodePtr Child = Rfc->children; Child != nullptr;
         Child = Child->next) {
        if (!IsElementKind(Child)) {
            continue;
        }
        QString Name = TextFromXmlChars(Child->name);
        if (Name == QLatin1String("front") && !SawFront) {
            SawFront = true;
            continue;
        }
        if (Name == QLatin1String("middle") && !SawMiddle) {
            SawMiddle = true;
            continue;
        }
        if (Name == QLatin1String("back") && !SawBack) {
            SawBack = true;
            continue;
        }
        CollectPreservedLiteralLines(Child, QString(),
                                     QStringLiteral("the document"), Found,
                                     TrustFileLine);
    }
    xmlNodePtr Front = DocDocument::ChildElement(Rfc, "front");
    if (Front != nullptr) {
        bool SawTitle = false;
        bool SawAbstract = false;
        for (xmlNodePtr Child = Front->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (IsModeledFrontChild(Child, SawTitle, SawAbstract)) {
                // A boilerplate is modeled content (Bug 565): its sections'
                // literal lines are checked like middle sections, not as
                // preserved front matter.
                if (DocDocument::NodeNameEquals(Child, "boilerplate")) {
                    CollectSectionLiteralLines(
                        DocDocument::ChildSectionNodes(Child), QString(), Found,
                        TrustFileLine);
                }
                continue;
            }
            CollectPreservedLiteralLines(Child, QString(),
                                         QStringLiteral("the front matter"),
                                         Found, TrustFileLine);
        }
    }
    xmlNodePtr Abstract = DocDocument::ChildElement(Front, "abstract");
    if (Abstract != nullptr) {
        QString AbstractLocation = QStringLiteral("the abstract");
        for (xmlNodePtr Node : DocDocument::BodyNodes(Abstract)) {
            CollectModeledLiteralLines(Node, AbstractLocation, Found,
                                       TrustFileLine);
        }
        for (const DocPreservedItem& Item :
             DocDocument::PreservedBodyNodes(Abstract)) {
            CollectPreservedLiteralLines(Item.Node, QString(),
                                         AbstractLocation, Found, TrustFileLine);
        }
    }
    for (xmlNodePtr Note : DocDocument::ChildElements(Front, "note")) {
        QString NoteName = DocDocument::SectionTitle(Note);
        QString Location = NoteName.trimmed().isEmpty()
            ? QStringLiteral("a note")
            : QStringLiteral("note \"%1\"").arg(NoteName.trimmed());
        for (xmlNodePtr Node : DocDocument::BodyNodes(Note)) {
            CollectModeledLiteralLines(Node, Location, Found, TrustFileLine);
        }
        for (const DocPreservedItem& Item :
             DocDocument::PreservedBodyNodes(Note)) {
            CollectPreservedLiteralLines(Item.Node, QString(), Location, Found,
                                         TrustFileLine);
        }
    }
    xmlNodePtr Middle = DocDocument::ChildElement(Rfc, "middle");
    CollectSectionLiteralLines(
        DocDocument::ChildElements(Middle, "section"), QString(), Found,
        TrustFileLine);
    if (Middle != nullptr) {
        for (xmlNodePtr Child = Middle->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (DocDocument::NodeNameEquals(Child, "section")) {
                continue;
            }
            CollectPreservedLiteralLines(Child, QString(),
                                         QStringLiteral("the middle matter"),
                                         Found, TrustFileLine);
        }
    }
    xmlNodePtr Back = DocDocument::ChildElement(Rfc, "back");
    for (xmlNodePtr Group :
         DocDocument::ChildElements(Back, "references")) {
        CollectReferenceGroupLiteralLines(Group, Found, TrustFileLine);
    }
    if (Back != nullptr) {
        for (xmlNodePtr Child = Back->children; Child != nullptr;
             Child = Child->next) {
            if (!IsElementKind(Child)) {
                continue;
            }
            if (DocDocument::NodeNameEquals(Child, "references")) {
                continue;
            }
            CollectPreservedLiteralLines(Child, QString(),
                                         QStringLiteral("the back matter"),
                                         Found, TrustFileLine);
        }
    }
}

QStringList DocDocument::LongLiteralLines(bool AddAidComment) const
{
    // Bug 547: the model's nodes are rebuilt from the text pane on
    // every edit, so their ->line is fragment-relative (a figure
    // re-parsed from its serialised payload puts its artwork on
    // line 2) or zero (a sourcecode block built fresh), and a
    // "file line" read from them is wrong — Doug's file reported
    // line 2 for an artwork on line 810. The line numbers are
    // therefore read from a fresh parse of the exact text that
    // will be written, whose nodes carry the file's own lines:
    // the text is serialised exactly as WriteXml writes it (the
    // same helper, the same aid-comment choice, the same write
    // defaults), so the re-parsed lines match the written file
    // line for line, for sourcecode and artwork, preserved and
    // modeled, at any section depth. The exact line is the block
    // start plus the line's index within the block: the block's
    // text is dumped inline (format 0), so its first line sits on
    // the start-tag line and each newline advances one file line.
    // When the re-parse cannot be made (it should not fail: the
    // text is the editor's own serialisation), the walk falls
    // back to the model tree with file lines untrusted, so the
    // messages use the block-relative label and never present a
    // wrong precise number as exact.
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return QStringList();
    }
    UpdateWriteDefaults(Rfc);
    QString Xml = DocumentXmlText(_Document, AddAidComment);
    if (!Xml.isEmpty()) {
        xmlInitParser();
        xmlResetLastError();
        QByteArray XmlUtf8 = Utf8Bytes(Xml);
        xmlDocPtr Parsed = xmlReadMemory(XmlUtf8.constData(), XmlUtf8.size(),
                                         nullptr, nullptr,
                                         XML_PARSE_NONET | XML_PARSE_NOERROR |
                                         XML_PARSE_NOWARNING);
        if (Parsed != nullptr) {
            QStringList Found;
            xmlNodePtr FreshRfc = xmlDocGetRootElement(Parsed);
            if (FreshRfc != nullptr) {
                CollectLiteralLinesFromRoot(FreshRfc, Found, true);
            }
            xmlFreeDoc(Parsed);
            return Found;
        }
    }
    QStringList Found;
    CollectLiteralLinesFromRoot(Rfc, Found, false);
    return Found;
}

/**
 * @brief The extra attributes on a node, outside a modeled set.
 * @param Node The element.
 * @param Modeled The modeled attribute names.
 * @return The names of the attributes outside the set, in order.
 */
static QStringList ExtraAttributeNames(xmlNodePtr Node,
                                       const QVector<const char*>& Modeled)
{
    QStringList Names;
    if (Node == nullptr) {
        return Names;
    }
    for (xmlAttrPtr Attribute = Node->properties; Attribute != nullptr;
         Attribute = Attribute->next) {
        QString Name = TextFromXmlChars(Attribute->name);
        bool Known = false;
        for (const char* Wanted : Modeled) {
            if (Name == QLatin1String(Wanted)) {
                Known = true;
                break;
            }
        }
        if (!Known) {
            Names.append(Name);
        }
    }
    return Names;
}

/**
 * @brief A preserved-content description, with its file line when known.
 *
 * The document is freshly loaded when the Open dialog shows these,
 * so a node's line is its file line (unlike after a re-sync, where
 * it is a fragment line -- see Bug 547).
 * @param Node The node the description is about, or nullptr.
 * @param Detail The description, such as "attribute consensus on <rfc>".
 * @return "Line N: <Detail>" when the line is known, else the detail.
 */
static QString PreservedDescription(xmlNodePtr Node, const QString& Detail)
{
    if (Node != nullptr && Node->line > 0) {
        return QStringLiteral("Line %1: %2")
            .arg(static_cast<int>(Node->line)).arg(Detail);
    }
    return Detail;
}

/**
 * @brief A short readable snippet of text for a description.
 *
 * Whitespace runs collapse to single spaces and the result is
 * capped at 60 characters (the Bug 547 display cap), so a long
 * comment or stray text stays one readable line.
 * @param Text The text.
 * @return The trimmed, collapsed, capped text.
 */
static QString ShortSnippet(const QString& Text)
{
    QString Clean = Text.trimmed();
    Clean.replace(QRegularExpression(QStringLiteral("\\s+")),
                  QStringLiteral(" "));
    if (Clean.size() > 60) {
        Clean = Clean.left(60) + QStringLiteral("...");
    }
    return Clean;
}

/**
 * @brief A readable label for a section, for a description.
 * @param Section The section element.
 * @return Such as section "Introduction", or section (anchor "intro").
 */
static QString SectionLabel(xmlNodePtr Section)
{
    QString Title = DocDocument::SectionTitle(Section).trimmed();
    if (!Title.isEmpty()) {
        return QStringLiteral("section \"%1\"").arg(Title);
    }
    QString Anchor = DocDocument::NodeAttribute(Section, "anchor").trimmed();
    if (!Anchor.isEmpty()) {
        return QStringLiteral("section (anchor \"%1\")").arg(Anchor);
    }
    return QStringLiteral("section");
}

/**
 * @brief A readable label for an author, for a description.
 * @param Author The author element.
 * @return Such as <author> "Doug Royer", or <author>.
 */
static QString AuthorLabel(xmlNodePtr Author)
{
    QString Name = DocDocument::NodeAttribute(Author, "fullname").trimmed();
    if (!Name.isEmpty()) {
        return QStringLiteral("<author> \"%1\"").arg(Name);
    }
    return QStringLiteral("<author>");
}

/**
 * @brief A readable label for a reference entry, for a description.
 * @param Entry The reference element.
 * @return Such as reference "RFC2119", or reference.
 */
static QString ReferenceLabel(xmlNodePtr Entry)
{
    QString Anchor = DocDocument::NodeAttribute(Entry, "anchor").trimmed();
    if (!Anchor.isEmpty()) {
        return QStringLiteral("reference \"%1\"").arg(Anchor);
    }
    return QStringLiteral("reference");
}

/**
 * @brief A readable label for a reference list, for a description.
 * @param Group The references element.
 * @return Such as reference list "Normative References".
 */
static QString ReferenceGroupLabel(xmlNodePtr Group)
{
    QString Name = DocDocument::SectionTitle(Group).trimmed();
    if (!Name.isEmpty()) {
        return QStringLiteral("reference list \"%1\"").arg(Name);
    }
    QString Anchor = DocDocument::NodeAttribute(Group, "anchor").trimmed();
    if (!Anchor.isEmpty()) {
        return QStringLiteral("reference list (anchor \"%1\")").arg(Anchor);
    }
    return QStringLiteral("reference list");
}

/**
 * @brief A readable label for a note, for a description.
 * @param Note The note element.
 * @return Such as note "Created With", or <note>.
 */
static QString NoteLabel(xmlNodePtr Note)
{
    QString Name = DocDocument::SectionTitle(Note).trimmed();
    if (!Name.isEmpty()) {
        return QStringLiteral("note \"%1\"").arg(Name);
    }
    return QStringLiteral("<note>");
}

/**
 * @brief A readable label for a displayreference, for a description.
 * @param Node The displayreference element.
 * @return Such as <displayreference> for "RFC2119".
 */
static QString DisplayReferenceLabel(xmlNodePtr Node)
{
    QString Target = DocDocument::NodeAttribute(Node, "target").trimmed();
    if (!Target.isEmpty()) {
        return QStringLiteral("<displayreference> for \"%1\"").arg(Target);
    }
    return QStringLiteral("<displayreference>");
}

/**
 * @brief A readable label for a node, for a description.
 * @param Node The node.
 * @return Such as <rfc>, section "Introduction", or reference "RFC2119".
 */
static QString LabelFor(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return QString();
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Name == QLatin1String("section")) {
        return SectionLabel(Node);
    }
    if (Name == QLatin1String("author")) {
        return AuthorLabel(Node);
    }
    if (Name == QLatin1String("reference")) {
        return ReferenceLabel(Node);
    }
    if (Name == QLatin1String("references")) {
        return ReferenceGroupLabel(Node);
    }
    if (Name == QLatin1String("note")) {
        return NoteLabel(Node);
    }
    if (Name == QLatin1String("displayreference")) {
        return DisplayReferenceLabel(Node);
    }
    return QStringLiteral("<%1>").arg(Name);
}

/**
 * @brief Appends a description per extra attribute on a node.
 * @param Node The element.
 * @param Modeled The modeled attribute names.
 * @param ElementLabel The label for the element, such as <rfc>.
 * @param Descriptions Appended to, one per extra attribute.
 */
static void AppendExtraAttributeDescriptions(xmlNodePtr Node,
                                             const QVector<const char*>& Modeled,
                                             const QString& ElementLabel,
                                             QStringList& Descriptions)
{
    for (const QString& Name : ExtraAttributeNames(Node, Modeled)) {
        Descriptions.append(PreservedDescription(
            Node, QStringLiteral("attribute %1 on %2").arg(Name, ElementLabel)));
    }
}

/**
 * @brief Appends a description per namespace declared on a node.
 *
 * The xi namespace is the editor's own infrastructure (it writes
 * xi:include elements), so it is not preserved content and is
 * skipped. Any other namespace is genuinely unmodeled and is named.
 * @param Node The element.
 * @param ElementLabel The label for the element, such as <rfc>.
 * @param Descriptions Appended to, one per namespace.
 */
static void AppendNamespaceDescriptions(xmlNodePtr Node,
                                        const QString& ElementLabel,
                                        QStringList& Descriptions)
{
    if (Node == nullptr) {
        return;
    }
    for (xmlNsPtr Ns = Node->nsDef; Ns != nullptr; Ns = Ns->next) {
        QString Prefix = TextFromXmlChars(Ns->prefix);
        if (Prefix == QLatin1String("xi")) {
            continue;
        }
        QString What = Prefix.isEmpty()
            ? QStringLiteral("default namespace")
            : QStringLiteral("namespace %1").arg(Prefix);
        Descriptions.append(PreservedDescription(
            Node, QStringLiteral("%1 declared on %2").arg(What, ElementLabel)));
    }
}

/**
 * @brief Appends a description for one non-element child node.
 *
 * Comments name where they sit and, when they hold text, what
 * they say (capped at 60 characters). Processing instructions
 * name their target, entity references their name, and stray
 * text its snippet. Whitespace-only text adds nothing.
 * @param Child The comment, processing instruction, entity
 *        reference, text, or CDATA node.
 * @param ParentLabel The label for the parent, such as <middle>.
 * @param Descriptions Appended to.
 */
static void AppendChildNodeDescription(xmlNodePtr Child,
                                       const QString& ParentLabel,
                                       QStringList& Descriptions)
{
    if (Child == nullptr) {
        return;
    }
    // Bugs 564/566: a comment or a processing instruction is covered by the
    // File > Comments and Processing Instructions dialog, so it is not
    // preserved content. The entity-reference and stray-text branches below
    // are untouched: those are not covered by the dialog.
    if (IsCommentKind(Child)) {
        return;
    }
    if (IsPiKind(Child)) {
        return;
    }
    if (IsEntityRefKind(Child)) {
        QString Name = TextFromXmlChars(Child->name);
        Descriptions.append(PreservedDescription(
            Child, QStringLiteral("entity reference &%1; in %2")
                       .arg(Name, ParentLabel)));
        return;
    }
    if ((IsTextKind(Child) || IsCdataKind(Child)) &&
        !DocDocument::IsWhitespaceText(Child)) {
        QString Text = ShortSnippet(DocDocument::NodeText(Child));
        Descriptions.append(PreservedDescription(
            Child, QStringLiteral("text in %1: \"%2\"").arg(ParentLabel, Text)));
    }
}

/**
 * @brief Appends a description per preserved block in a body parent.
 * @param Parent The section, abstract, or note.
 * @param Descriptions Appended to.
 */
static void AppendPreservedBodyDescriptions(xmlNodePtr Parent,
                                            QStringList& Descriptions)
{
    QString ParentLabel = LabelFor(Parent);
    for (const DocPreservedItem& Item : DocDocument::PreservedBodyNodes(Parent)) {
        xmlNodePtr Node = Item.Node;
        if (Node == nullptr) {
            continue;
        }
        if (IsElementKind(Node)) {
            Descriptions.append(PreservedDescription(
                Node, QStringLiteral("element <%1> in %2")
                          .arg(TextFromXmlChars(Node->name), ParentLabel)));
            continue;
        }
        AppendChildNodeDescription(Node, ParentLabel, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a <postal> element.
 * @param Postal The postal element.
 * @param PostalLabel The label for it, such as <postal> in <address>.
 * @param Descriptions Appended to.
 */
static void AppendPostalPreservedDescriptions(xmlNodePtr Postal,
                                              const QString& PostalLabel,
                                              QStringList& Descriptions)
{
    if (Postal == nullptr) {
        return;
    }
    AppendExtraAttributeDescriptions(Postal, {}, PostalLabel, Descriptions);
    AppendNamespaceDescriptions(Postal, PostalLabel, Descriptions);
    // A postal element is either structured parts or free-form
    // lines, never both: the first kind seen wins, and the other
    // kind stays preserved.
    bool UsesLines = false;
    bool SawKind = false;
    QSet<QString> SawParts;
    for (xmlNodePtr Child = Postal->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            QString ChildLabel =
                QStringLiteral("<%1> in %2").arg(Name, PostalLabel);
            if (Name == QLatin1String("postalLine")) {
                if (!SawKind) {
                    UsesLines = true;
                    SawKind = true;
                }
                if (!UsesLines) {
                    Descriptions.append(PreservedDescription(
                        Child, QStringLiteral(
                            "postalLine after structured address parts in %1")
                            .arg(PostalLabel)));
                }
                AppendExtraAttributeDescriptions(Child, {}, ChildLabel,
                                                 Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                continue;
            }
            if (IsPostalPartName(Name)) {
                if (!SawKind) {
                    UsesLines = false;
                    SawKind = true;
                }
                if (UsesLines) {
                    Descriptions.append(PreservedDescription(
                        Child, QStringLiteral(
                            "%1 after postal lines in %2").arg(Name, PostalLabel)));
                } else if (SawParts.contains(Name)) {
                    Descriptions.append(PreservedDescription(
                        Child, QStringLiteral("duplicate <%1> in %2")
                                  .arg(Name, PostalLabel)));
                }
                SawParts.insert(Name);
                AppendExtraAttributeDescriptions(Child, {}, ChildLabel,
                                                 Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(Name, PostalLabel)));
            continue;
        }
        AppendChildNodeDescription(Child, PostalLabel, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in an <address> element.
 * @param Address The address element.
 * @param AddressLabel The label for it, such as <address> in <author>.
 * @param Descriptions Appended to.
 */
static void AppendAddressPreservedDescriptions(xmlNodePtr Address,
                                               const QString& AddressLabel,
                                               QStringList& Descriptions)
{
    if (Address == nullptr) {
        return;
    }
    bool SawPostal = false;
    bool SawPhone = false;
    bool SawEmail = false;
    bool SawUri = false;
    for (xmlNodePtr Child = Address->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("postal") && !SawPostal) {
                SawPostal = true;
                AppendPostalPreservedDescriptions(
                    Child, QStringLiteral("<postal> in %1").arg(AddressLabel),
                    Descriptions);
                continue;
            }
            if (Name == QLatin1String("phone") && !SawPhone) {
                SawPhone = true;
                continue;
            }
            if (Name == QLatin1String("email") && !SawEmail) {
                SawEmail = true;
                continue;
            }
            if (Name == QLatin1String("uri") && !SawUri) {
                SawUri = true;
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(Name, AddressLabel)));
            continue;
        }
        AppendChildNodeDescription(Child, AddressLabel, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in an <author> element.
 * @param Author The author element.
 * @param Descriptions Appended to.
 */
static void AppendAuthorPreservedDescriptions(xmlNodePtr Author,
                                              QStringList& Descriptions)
{
    if (Author == nullptr) {
        return;
    }
    QString AuthorLabelText = AuthorLabel(Author);
    AppendNamespaceDescriptions(Author, AuthorLabelText, Descriptions);
    for (xmlAttrPtr Attribute = Author->properties; Attribute != nullptr;
         Attribute = Attribute->next) {
        QString Name = TextFromXmlChars(Attribute->name);
        if (Name == QLatin1String("fullname") ||
            Name == QLatin1String("initials") ||
            Name == QLatin1String("surname")) {
            continue;
        }
        if (Name == QLatin1String("role")) {
            QString Role = DocDocument::NodeAttribute(Author, "role");
            if (Role == QLatin1String("editor")) {
                continue;
            }
        }
        Descriptions.append(PreservedDescription(
            Author, QStringLiteral("attribute %1 on %2")
                        .arg(Name, AuthorLabelText)));
    }
    bool SawOrganization = false;
    bool SawAddress = false;
    for (xmlNodePtr Child = Author->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("organization") && !SawOrganization) {
                SawOrganization = true;
                QString ChildLabel = QStringLiteral("<organization> in %1")
                    .arg(AuthorLabelText);
                AppendExtraAttributeDescriptions(Child, {}, ChildLabel,
                                                 Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                continue;
            }
            if (Name == QLatin1String("address") && !SawAddress) {
                SawAddress = true;
                QString ChildLabel = QStringLiteral("<address> in %1")
                    .arg(AuthorLabelText);
                AppendExtraAttributeDescriptions(Child, {}, ChildLabel,
                                                 Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                AppendAddressPreservedDescriptions(Child, ChildLabel,
                                                   Descriptions);
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(Name, AuthorLabelText)));
            continue;
        }
        AppendChildNodeDescription(Child, AuthorLabelText, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a section.
 *
 * Bug 561: only an attribute other than the modeled ones
 * counts. The anchor, numbered, toc, and removeInRFC attributes
 * are edited in the section form (Bug 562), so they are not
 * preserved content; the old check counted any attribute.
 * @param Section The section element.
 * @param Descriptions Appended to.
 */
static void AppendSectionPreservedDescriptions(xmlNodePtr Section,
                                               QStringList& Descriptions)
{
    if (Section == nullptr) {
        return;
    }
    QString Label = SectionLabel(Section);
    AppendExtraAttributeDescriptions(Section, { "anchor", "numbered", "toc", "removeInRFC" }, Label,
                                     Descriptions);
    AppendNamespaceDescriptions(Section, Label, Descriptions);
    AppendPreservedBodyDescriptions(Section, Descriptions);
    for (xmlNodePtr Child : DocDocument::ChildSectionNodes(Section)) {
        AppendSectionPreservedDescriptions(Child, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a <boilerplate> element.
 *
 * Bug 565: a boilerplate is modeled by the editor (its sections show in the
 * outline and are editable like any section), so it is not preserved content
 * itself. Only an attribute on the element, a namespace, or preserved content
 * inside a section counts, exactly as for a middle section.
 * @param Boilerplate The boilerplate element.
 * @param Descriptions Appended to.
 */
static void AppendBoilerplatePreservedDescriptions(xmlNodePtr Boilerplate,
                                                   QStringList& Descriptions)
{
    if (Boilerplate == nullptr) {
        return;
    }
    QString Label = QStringLiteral("<boilerplate>");
    AppendExtraAttributeDescriptions(Boilerplate, {}, Label, Descriptions);
    AppendNamespaceDescriptions(Boilerplate, Label, Descriptions);
    for (xmlNodePtr Child = Boilerplate->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            if (DocDocument::NodeNameEquals(Child, "section")) {
                AppendSectionPreservedDescriptions(Child, Descriptions);
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(TextFromXmlChars(Child->name), Label)));
            continue;
        }
        AppendChildNodeDescription(Child, Label, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a <note> element.
 * @param Note The note element.
 * @param Descriptions Appended to.
 */
static void AppendNotePreservedDescriptions(xmlNodePtr Note,
                                            QStringList& Descriptions)
{
    if (Note == nullptr) {
        return;
    }
    QString Label = NoteLabel(Note);
    AppendExtraAttributeDescriptions(Note, { "removeInRFC" }, Label,
                                     Descriptions);
    AppendNamespaceDescriptions(Note, Label, Descriptions);
    xmlNodePtr NameNode = DocDocument::ChildElement(Note, "name");
    if (NameNode != nullptr) {
        QString NameLabel = QStringLiteral("<name> in %1").arg(Label);
        AppendExtraAttributeDescriptions(NameNode, {}, NameLabel,
                                         Descriptions);
        AppendNamespaceDescriptions(NameNode, NameLabel, Descriptions);
    }
    AppendPreservedBodyDescriptions(Note, Descriptions);
}

/**
 * @brief Appends a description per preserved item in a <reference> entry.
 * @param Entry The reference element.
 * @param Descriptions Appended to.
 */
static void AppendReferencePreservedDescriptions(xmlNodePtr Entry,
                                                 QStringList& Descriptions)
{
    if (Entry == nullptr) {
        return;
    }
    QString Label = ReferenceLabel(Entry);
    AppendExtraAttributeDescriptions(Entry, { "anchor", "target" }, Label,
                                     Descriptions);
    AppendNamespaceDescriptions(Entry, Label, Descriptions);
    xmlNodePtr Front = DocDocument::ChildElement(Entry, "front");
    if (Front != nullptr) {
        QString FrontLabel = QStringLiteral("<front> in %1").arg(Label);
        AppendExtraAttributeDescriptions(Front, {}, FrontLabel, Descriptions);
        AppendNamespaceDescriptions(Front, FrontLabel, Descriptions);
        bool SawTitle = false;
        bool SawDate = false;
        for (xmlNodePtr Child = Front->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                QString Name = TextFromXmlChars(Child->name);
                if (Name == QLatin1String("title")) {
                    if (SawTitle) {
                        Descriptions.append(PreservedDescription(
                            Child, QStringLiteral("duplicate <title> in %1")
                                      .arg(Label)));
                    }
                    SawTitle = true;
                    continue;
                }
                if (Name == QLatin1String("seriesInfo")) {
                    QString ChildLabel = QStringLiteral("<seriesInfo> in %1")
                        .arg(Label);
                    AppendExtraAttributeDescriptions(Child, { "name", "value" },
                                                     ChildLabel, Descriptions);
                    AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                    continue;
                }
                if (Name == QLatin1String("author")) {
                    AppendAuthorPreservedDescriptions(Child, Descriptions);
                    continue;
                }
                if (Name == QLatin1String("date")) {
                    if (SawDate) {
                        Descriptions.append(PreservedDescription(
                            Child, QStringLiteral("duplicate <date> in %1")
                                      .arg(Label)));
                    }
                    SawDate = true;
                    QString ChildLabel = QStringLiteral("<date> in %1")
                        .arg(Label);
                    AppendExtraAttributeDescriptions(
                        Child, { "day", "month", "year" }, ChildLabel,
                        Descriptions);
                    AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                    continue;
                }
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("element <%1> in %2")
                               .arg(Name, FrontLabel)));
                continue;
            }
            AppendChildNodeDescription(Child, FrontLabel, Descriptions);
        }
    }
    bool SawStream = false;
    bool SawRefContent = false;
    bool SawAnnotation = false;
    for (xmlNodePtr Child = Entry->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("front")) {
                continue;
            }
            // Bug 567: a seriesInfo directly under <reference> is modeled
            // (the reference form reads it), so it is not preserved content
            // itself. Only an attribute outside name/value, or a namespace,
            // counts, exactly as for a seriesInfo inside <front>.
            if (Name == QLatin1String("seriesInfo")) {
                QString ChildLabel = QStringLiteral("<seriesInfo> in %1")
                    .arg(Label);
                AppendExtraAttributeDescriptions(Child, { "name", "value" },
                                                 ChildLabel, Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                continue;
            }
            if (Name == QLatin1String("stream") && !SawStream) {
                SawStream = true;
                continue;
            }
            if (Name == QLatin1String("refcontent") && !SawRefContent) {
                SawRefContent = true;
                continue;
            }
            // The first annotation is modelled (it is editable
            // in the entry form, with markup); further ones
            // count as preserved, as for stream and refcontent.
            if (Name == QLatin1String("annotation") && !SawAnnotation) {
                SawAnnotation = true;
                continue;
            }
            if (Name == QLatin1String("stream") ||
                Name == QLatin1String("refcontent") ||
                Name == QLatin1String("annotation")) {
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("duplicate <%1> in %2")
                               .arg(Name, Label)));
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(Name, Label)));
            continue;
        }
        AppendChildNodeDescription(Child, Label, Descriptions);
    }
}

/**
 * @brief True when this node is an <xi:include> element.
 *
 * The editor fetches the included bibliography entry on open
 * (DocDocument::ReferenceIncludeNodes), so an include in a
 * reference list is modeled content, not preserved content.
 * The test is the same as ReferenceIncludeNodes uses: the local
 * name "include" in the XInclude namespace.
 * @param Node The node to test, borrowed.
 * @return True when it is an <xi:include> element.
 */
static bool IsXIncludeNode(xmlNodePtr Node)
{
    if (Node == nullptr || !IsElementKind(Node)) {
        return false;
    }
    if (TextFromXmlChars(Node->name) != QLatin1String("include")) {
        return false;
    }
    return Node->ns != nullptr && Node->ns->href != nullptr &&
        TextFromXmlChars(Node->ns->href) ==
            QLatin1String(XIncludeNamespaceUri);
}

/**
 * @brief A readable label for an <xi:include>, for a description.
 * @param Node The include element.
 * @return Such as <xi:include> "https://bib.ietf.org/.../reference.RFC.2119.xml".
 */
static QString IncludeLabel(xmlNodePtr Node)
{
    QString Href = DocDocument::NodeAttribute(Node, "href").trimmed();
    if (!Href.isEmpty()) {
        return QStringLiteral("<xi:include> \"%1\"").arg(Href);
    }
    return QStringLiteral("<xi:include>");
}

/**
 * @brief Appends a description per preserved item in an <xi:include>.
 *
 * Bug 561: an include in a reference list is modeled by the
 * editor (its bibliography fetching reads it on open), so it is
 * not preserved content itself. Only an attribute outside href,
 * a namespace, or a child it should not hold counts.
 * @param Node The include element.
 * @param Descriptions Appended to.
 */
static void AppendIncludePreservedDescriptions(xmlNodePtr Node,
                                               QStringList& Descriptions)
{
    if (Node == nullptr) {
        return;
    }
    QString Label = IncludeLabel(Node);
    AppendExtraAttributeDescriptions(Node, { "href" }, Label, Descriptions);
    AppendNamespaceDescriptions(Node, Label, Descriptions);
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(TextFromXmlChars(Child->name), Label)));
            continue;
        }
        AppendChildNodeDescription(Child, Label, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a reference list.
 * @param Group The references element.
 * @param Descriptions Appended to.
 */
static void AppendReferenceGroupPreservedDescriptions(xmlNodePtr Group,
                                                      QStringList& Descriptions)
{
    if (Group == nullptr) {
        return;
    }
    QString Label = ReferenceGroupLabel(Group);
    AppendExtraAttributeDescriptions(Group, { "anchor" }, Label, Descriptions);
    AppendNamespaceDescriptions(Group, Label, Descriptions);
    for (xmlNodePtr Child = Group->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("reference")) {
                AppendReferencePreservedDescriptions(Child, Descriptions);
                continue;
            }
            if (Name == QLatin1String("name")) {
                continue;
            }
            // A reference group is modeled by the editor, not
            // preserved itself, but preserved content inside
            // it still counts for the document as a whole.
            if (Name == QLatin1String("referencegroup")) {
                QString ChildLabel = QStringLiteral("<referencegroup> in %1")
                    .arg(Label);
                AppendExtraAttributeDescriptions(
                    Child, { "anchor", "derivedAnchor", "target" }, ChildLabel,
                    Descriptions);
                AppendNamespaceDescriptions(Child, ChildLabel, Descriptions);
                for (xmlNodePtr Inner = Child->children; Inner != nullptr;
                     Inner = Inner->next) {
                    if (IsElementKind(Inner)) {
                        if (!DocDocument::NodeNameEquals(Inner, "reference")) {
                            Descriptions.append(PreservedDescription(
                                Inner, QStringLiteral("element <%1> in %2")
                                           .arg(TextFromXmlChars(Inner->name),
                                                ChildLabel)));
                            continue;
                        }
                        AppendReferencePreservedDescriptions(Inner,
                                                             Descriptions);
                        continue;
                    }
                    AppendChildNodeDescription(Inner, ChildLabel, Descriptions);
                }
                continue;
            }
            // A nested list is modeled by the editor, not
            // preserved itself, but preserved content inside
            // it still counts for the document as a whole.
            if (Name == QLatin1String("references")) {
                AppendReferenceGroupPreservedDescriptions(Child, Descriptions);
                continue;
            }
            // An <xi:include> in a reference list is modeled: the
            // editor fetches the included bibliography entry on
            // open (Bug 561), so it is not preserved content itself.
            if (IsXIncludeNode(Child)) {
                AppendIncludePreservedDescriptions(Child, Descriptions);
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(Name, Label)));
            continue;
        }
        AppendChildNodeDescription(Child, Label, Descriptions);
    }
}

/**
 * @brief Appends a description per preserved item in a <displayreference>.
 *
 * Bug 561: a displayreference is modeled by the editor (Bug 405),
 * so it is not preserved content itself. Only an attribute outside
 * to/target, a namespace, or a child it should not hold counts.
 * @param Node The displayreference element.
 * @param Descriptions Appended to.
 */
static void AppendDisplayReferencePreservedDescriptions(xmlNodePtr Node,
                                                        QStringList& Descriptions)
{
    if (Node == nullptr) {
        return;
    }
    QString Label = DisplayReferenceLabel(Node);
    AppendExtraAttributeDescriptions(Node, { "to", "target" }, Label,
                                     Descriptions);
    AppendNamespaceDescriptions(Node, Label, Descriptions);
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in %2")
                           .arg(TextFromXmlChars(Child->name), Label)));
            continue;
        }
        AppendChildNodeDescription(Child, Label, Descriptions);
    }
}

/**
 * @brief The preserved content in the document, one description per item.
 *
 * This is the single walk behind HasPreservedContent, so the two
 * can never disagree: HasPreservedContent is true exactly when
 * this list is non-empty. Each description names the actual
 * content and where it sits, such as "Line 312: comment in
 * <middle>: ...". Bug 561: the Open dialog shows these instead
 * of generic examples, and the normal content below no longer
 * counts as preserved.
 * @return The descriptions, in document order; empty when there
 *         is no preserved content.
 */
QStringList DocDocument::PreservedContentDescriptions() const
{
    QStringList Descriptions;
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return Descriptions;
    }
    // The modeled <rfc> attributes are docName, category, ipr,
    // submissionType, consensus, sortRefs, symRefs, tocInclude,
    // tocDepth, indexInclude, obsoletes, updates, version, and
    // lang (xml:lang): the first five are standard attributes
    // (Bug 561); the rest are edited or shown on the Document
    // Settings page (Bug 563). version and lang are display-only.
    AppendExtraAttributeDescriptions(
        Rfc, { "docName", "category", "ipr", "submissionType", "consensus",
               "sortRefs", "symRefs", "tocInclude", "tocDepth", "indexInclude",
               "obsoletes", "updates", "version", "lang" },
        QStringLiteral("<rfc>"), Descriptions);
    AppendNamespaceDescriptions(Rfc, QStringLiteral("<rfc>"), Descriptions);
    bool SawFront = false;
    bool SawMiddle = false;
    bool SawBack = false;
    for (xmlNodePtr Child = Rfc->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            QString Name = TextFromXmlChars(Child->name);
            if (Name == QLatin1String("front") && !SawFront) {
                SawFront = true;
                continue;
            }
            if (Name == QLatin1String("middle") && !SawMiddle) {
                SawMiddle = true;
                continue;
            }
            if (Name == QLatin1String("back") && !SawBack) {
                SawBack = true;
                continue;
            }
            if (Name == QLatin1String("front") ||
                Name == QLatin1String("middle") ||
                Name == QLatin1String("back")) {
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("duplicate <%1> in <rfc>").arg(Name)));
                continue;
            }
            Descriptions.append(PreservedDescription(
                Child, QStringLiteral("element <%1> in <rfc>").arg(Name)));
            continue;
        }
        AppendChildNodeDescription(Child, QStringLiteral("<rfc>"),
                                   Descriptions);
    }
    xmlNodePtr Front = FrontNode();
    if (Front != nullptr) {
        AppendExtraAttributeDescriptions(Front, {}, QStringLiteral("<front>"),
                                         Descriptions);
        AppendNamespaceDescriptions(Front, QStringLiteral("<front>"),
                                    Descriptions);
        bool SawTitle = false;
        bool SawAbstract = false;
        for (xmlNodePtr Child = Front->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                if (IsModeledFrontChild(Child, SawTitle, SawAbstract)) {
                    QString Name = TextFromXmlChars(Child->name);
                    if (Name == QLatin1String("seriesInfo")) {
                        QString ChildLabel =
                            QStringLiteral("<seriesInfo> in <front>");
                        AppendExtraAttributeDescriptions(
                            Child, { "name", "value" }, ChildLabel, Descriptions);
                        AppendNamespaceDescriptions(Child, ChildLabel,
                                                    Descriptions);
                    } else if (Name == QLatin1String("area") ||
                               Name == QLatin1String("workgroup") ||
                               Name == QLatin1String("keyword")) {
                        QString ChildLabel = QStringLiteral("<%1> in <front>")
                            .arg(Name);
                        AppendExtraAttributeDescriptions(Child, {}, ChildLabel,
                                                         Descriptions);
                        AppendNamespaceDescriptions(Child, ChildLabel,
                                                    Descriptions);
                    } else if (Name == QLatin1String("note")) {
                        AppendNotePreservedDescriptions(Child, Descriptions);
                    } else if (Name == QLatin1String("abstract")) {
                        AppendPreservedBodyDescriptions(Child, Descriptions);
                        AppendExtraAttributeDescriptions(
                            Child, {}, QStringLiteral("<abstract>"), Descriptions);
                        AppendNamespaceDescriptions(
                            Child, QStringLiteral("<abstract>"), Descriptions);
                    } else if (Name == QLatin1String("boilerplate")) {
                        AppendBoilerplatePreservedDescriptions(Child, Descriptions);
                    }
                    continue;
                }
                QString Name = TextFromXmlChars(Child->name);
                if (Name == QLatin1String("title") ||
                    Name == QLatin1String("abstract")) {
                    Descriptions.append(PreservedDescription(
                        Child, QStringLiteral("duplicate <%1> in <front>")
                                  .arg(Name)));
                    continue;
                }
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("element <%1> in <front>").arg(Name)));
                continue;
            }
            AppendChildNodeDescription(Child, QStringLiteral("<front>"),
                                       Descriptions);
        }
        for (xmlNodePtr Author : AuthorNodes()) {
            AppendAuthorPreservedDescriptions(Author, Descriptions);
        }
    }
    xmlNodePtr Middle = MiddleNode();
    if (Middle != nullptr) {
        AppendExtraAttributeDescriptions(Middle, {}, QStringLiteral("<middle>"),
                                         Descriptions);
        AppendNamespaceDescriptions(Middle, QStringLiteral("<middle>"),
                                    Descriptions);
        for (xmlNodePtr Child = Middle->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                if (NodeNameEquals(Child, "section")) {
                    AppendSectionPreservedDescriptions(Child, Descriptions);
                    continue;
                }
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("element <%1> in <middle>")
                               .arg(TextFromXmlChars(Child->name))));
                continue;
            }
            AppendChildNodeDescription(Child, QStringLiteral("<middle>"),
                                       Descriptions);
        }
    }
    xmlNodePtr Back = BackNode();
    if (Back != nullptr) {
        AppendExtraAttributeDescriptions(Back, {}, QStringLiteral("<back>"),
                                         Descriptions);
        AppendNamespaceDescriptions(Back, QStringLiteral("<back>"),
                                    Descriptions);
        for (xmlNodePtr Child = Back->children; Child != nullptr;
             Child = Child->next) {
            if (IsElementKind(Child)) {
                if (NodeNameEquals(Child, "references")) {
                    AppendReferenceGroupPreservedDescriptions(Child,
                                                              Descriptions);
                    continue;
                }
                // Bug 561: a displayreference is modeled (Bug 405),
                // so it is not preserved content itself.
                if (NodeNameEquals(Child, "displayreference")) {
                    AppendDisplayReferencePreservedDescriptions(Child,
                                                                Descriptions);
                    continue;
                }
                // Bug 561 v2: a section under <back> is an appendix,
                // which is modeled (Bug 453 closed): it shows in the
                // outline, it is editable, and Add/Remove/Move work
                // on it. It is not preserved content itself. Only
                // preserved content inside it counts, exactly as for
                // a middle section.
                if (NodeNameEquals(Child, "section")) {
                    AppendSectionPreservedDescriptions(Child, Descriptions);
                    continue;
                }
                Descriptions.append(PreservedDescription(
                    Child, QStringLiteral("element <%1> in <back>")
                               .arg(TextFromXmlChars(Child->name))));
                continue;
            }
            AppendChildNodeDescription(Child, QStringLiteral("<back>"),
                                       Descriptions);
        }
    }
    return Descriptions;
}

/**
 * @brief True when any part of the document holds preserved content.
 * @return True when preserved content exists anywhere.
 */
bool DocDocument::HasPreservedContent() const
{
    // Bug 561: the boolean is derived from the descriptive walk,
    // so the two can never disagree.
    return !PreservedContentDescriptions().isEmpty();
}

/**
 * @brief True when an element name is a deprecated xml2rfc element.
 *
 * The set is the editor's own legend list (LegendDialog.cpp:
 * the LegendEntry rows with Deprecated true): facsimile, list,
 * spanx, vspace, postamble, preamble, c, texttable, ttcol,
 * format. The v3 schema does not mark deprecation, so the legend
 * is the source of truth. Bugzilla lists five of these as
 * [deprecated] tag bugs (344 facsimile, 372 list, 391 postamble,
 * 392 preamble, 406 format, closed); spanx, vspace, c,
 * texttable, and ttcol have no [deprecated] tag bug but are
 * deprecated in the legend and in RFC 7991.
 * @param Name The element name.
 * @return True when the name is deprecated.
 */
static bool IsDeprecatedElementName(const QString& Name)
{
    static const char* DeprecatedNames[] = {
        "facsimile", "list", "spanx", "vspace", "postamble",
        "preamble", "c", "texttable", "ttcol", "format"
    };
    for (const char* Deprecated : DeprecatedNames) {
        if (Name == QLatin1String(Deprecated)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief A deprecated-item description, with its file line when known.
 *
 * The document is freshly loaded when the Open dialog shows these,
 * so a node's line is its file line (as for PreservedDescription,
 * Bug 561).
 * @param Node The deprecated element.
 * @param Name The element name.
 * @return "Line N: <name> in <parent>" when the line is known, else
 *         "<name> in <parent>".
 */
static QString DeprecatedDescription(xmlNodePtr Node, const QString& Name)
{
    QString ParentLabel;
    xmlNodePtr Parent = Node != nullptr ? Node->parent : nullptr;
    if (Parent != nullptr && IsElementKind(Parent)) {
        ParentLabel = QStringLiteral(" in <%1>")
            .arg(TextFromXmlChars(Parent->name));
    }
    if (Node != nullptr && Node->line > 0) {
        return QStringLiteral("Line %1: <%2>%3")
            .arg(static_cast<int>(Node->line)).arg(Name).arg(ParentLabel);
    }
    return QStringLiteral("<%1>%2").arg(Name).arg(ParentLabel);
}

/**
 * @brief Collects the deprecated elements under a node, in document order.
 * @param Node The node to walk, itself and below (borrowed).
 * @param Descriptions Appended to.
 */
static void CollectDeprecatedItems(xmlNodePtr Node, QStringList& Descriptions)
{
    if (Node == nullptr) {
        return;
    }
    if (IsElementKind(Node)) {
        QString Name = TextFromXmlChars(Node->name);
        if (IsDeprecatedElementName(Name)) {
            Descriptions.append(DeprecatedDescription(Node, Name));
        }
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        CollectDeprecatedItems(Child, Descriptions);
    }
}

/**
 * @brief True when the document holds any deprecated element.
 * @return True when a deprecated element exists anywhere.
 */
bool DocDocument::HasDeprecatedItems() const
{
    // The boolean is derived from the descriptive walk, so the two
    // can never disagree (the Bug 561 pattern).
    return !DeprecatedItemDescriptions().isEmpty();
}

/**
 * @brief The deprecated elements in the document, one description per item.
 * @return The descriptions, in document order; empty when there are
 *         no deprecated elements.
 */
QStringList DocDocument::DeprecatedItemDescriptions() const
{
    QStringList Descriptions;
    // Every deprecated element lives inside <rfc> (the v3 grammar
    // puts facsimile in <address>, list in <t>, spanx in text,
    // vspace in sections, postamble/preamble in <figure> or
    // <texttable>, c/ttcol in <texttable>, texttable in sections,
    // and format in <reference>), so the walk from the root
    // covers them all, in document order.
    CollectDeprecatedItems(RfcNode(), Descriptions);
    return Descriptions;
}

/**
 * @brief True when a comment or PI under a parent is covered by the Comments
 *        and Processing Instructions dialog (Bugs 564/566).
 *
 * The dialog covers the same containers the preserved-content walk visits:
 * the document, <rfc>, <front>, <middle>, <back>, <boilerplate>, a reference
 * or its <front>, a reference list or group, a displayreference, an
 * <xi:include>, and an author, address, or postal element. A comment
 * directly in a section, abstract, or note body is already editable in the
 * text pane, so the dialog does not list it; a PI at the same level has no
 * pane editor, so the dialog does list it. Comments and PIs nested inside a
 * block element (<t>, a list item, a table cell, artwork, sourcecode, a
 * <name>) are not covered: the walk never flags them individually either.
 * @param Parent The parent element, or nullptr at document level.
 * @param IsPi True for a processing instruction, false for a comment.
 * @return True when the dialog covers a node under this parent.
 */
static bool CommentItemIsCovered(xmlNodePtr Parent, bool IsPi)
{
    if (Parent == nullptr) {
        return true;
    }
    if (!IsElementKind(Parent)) {
        return false;
    }
    QString Name = TextFromXmlChars(Parent->name);
    if (Name == QLatin1String("section") ||
        Name == QLatin1String("abstract") ||
        Name == QLatin1String("note")) {
        return IsPi;
    }
    return Name == QLatin1String("rfc") ||
        Name == QLatin1String("front") ||
        Name == QLatin1String("middle") ||
        Name == QLatin1String("back") ||
        Name == QLatin1String("boilerplate") ||
        Name == QLatin1String("reference") ||
        Name == QLatin1String("references") ||
        Name == QLatin1String("referencegroup") ||
        Name == QLatin1String("displayreference") ||
        Name == QLatin1String("include") ||
        Name == QLatin1String("author") ||
        Name == QLatin1String("address") ||
        Name == QLatin1String("postal");
}

/**
 * @brief The container label for a comment or PI item.
 *
 * A <front> inside a <reference> names its reference, so the dialog can tell
 * it apart from the document front.
 * @param Parent The parent element, or nullptr at document level.
 * @return The label, such as "<middle>" or section "Wire Protocol".
 */
static QString CommentItemContainerLabel(xmlNodePtr Parent)
{
    if (Parent == nullptr) {
        return QStringLiteral("Document");
    }
    if (TextFromXmlChars(Parent->name) == QLatin1String("front") &&
        Parent->parent != nullptr &&
        TextFromXmlChars(Parent->parent->name) == QLatin1String("reference")) {
        return QStringLiteral("<front> in %1").arg(ReferenceLabel(Parent->parent));
    }
    return LabelFor(Parent);
}

/**
 * @brief Collects the comment and PI items under a node, in document order.
 * @param Parent The node to walk below (borrowed).
 * @param Items Appended to.
 */
static void CollectCommentItems(xmlNodePtr Parent,
                                QVector<DocCommentItem>& Items)
{
    if (Parent == nullptr) {
        return;
    }
    for (xmlNodePtr Child = Parent->children; Child != nullptr;
         Child = Child->next) {
        if (IsCommentKind(Child) || IsPiKind(Child)) {
            bool IsPi = IsPiKind(Child);
            if (CommentItemIsCovered(Parent, IsPi)) {
                DocCommentItem Item;
                Item.Node = Child;
                Item.Parent = Parent;
                Item.IsProcessingInstruction = IsPi;
                Item.Line = Child->line > 0 ? Child->line : 0;
                Item.ContainerLabel = CommentItemContainerLabel(Parent);
                Item.Target = IsPi ? TextFromXmlChars(Child->name) : QString();
                Item.Text = DocDocument::NodeText(Child);
                Items.append(Item);
            }
            continue;
        }
        if (IsElementKind(Child)) {
            CollectCommentItems(Child, Items);
        }
    }
}

QVector<DocCommentItem> DocDocument::CommentItems() const
{
    QVector<DocCommentItem> Items;
    if (_Document != nullptr) {
        // Document-level comments and PIs, except the "used as an aid"
        // comment (Bug 505): the editor re-adds it on save, so the dialog
        // must not offer to edit or delete it.
        for (xmlNodePtr Child = _Document->children; Child != nullptr;
             Child = Child->next) {
            if (!IsCommentKind(Child) && !IsPiKind(Child)) {
                continue;
            }
            if (IsCommentKind(Child) &&
                DocDocument::NodeText(Child).contains(
                    QStringLiteral("InternetDraftEditor"))) {
                continue;
            }
            DocCommentItem Item;
            Item.Node = Child;
            Item.Parent = nullptr;
            Item.IsProcessingInstruction = IsPiKind(Child);
            Item.Line = Child->line > 0 ? Child->line : 0;
            Item.ContainerLabel = QStringLiteral("Document");
            Item.Target = Item.IsProcessingInstruction
                ? TextFromXmlChars(Child->name) : QString();
            Item.Text = DocDocument::NodeText(Child);
            Items.append(Item);
        }
    }
    CollectCommentItems(RfcNode(), Items);
    return Items;
}

/**
 * @brief Appends text to a libxml2 buffer.
 * @param Buffer The buffer.
 * @param Text The text to append.
 */
static void AppendToBuffer(xmlBufferPtr Buffer, const QString& Text)
{
    if (Buffer == nullptr) {
        return;
    }
    QByteArray TextUtf8 = Utf8Bytes(Text);
    xmlBufferAdd(Buffer, reinterpret_cast<const xmlChar*>(TextUtf8.constData()),
                 TextUtf8.size());
}

/**
 * @brief The content of a libxml2 buffer as a QString.
 * @param Buffer The buffer.
 * @return The content.
 */
static QString BufferText(xmlBufferPtr Buffer)
{
    if (Buffer == nullptr) {
        return QString();
    }
    const xmlChar* Content = xmlBufferContent(Buffer);
    if (Content == nullptr) {
        return QString();
    }
    return TextFromXmlChars(Content);
}

/**
 * @brief Dumps one node into a buffer, inline, with no reflow.
 * @param Buffer The buffer.
 * @param Node The node to dump.
 */
static void DumpNode(xmlBufferPtr Buffer, xmlNodePtr Node)
{
    if (Buffer == nullptr || Node == nullptr) {
        return;
    }
    xmlNodeDump(Buffer, Node->doc, Node, 0, 0);
}

/**
 * @brief The qualified name of a node: prefix:name, or the plain name.
 * @param Node The node.
 * @return The qualified name.
 */
static QString QualifiedName(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return QString();
    }
    QString Name = TextFromXmlChars(Node->name);
    if (Node->ns != nullptr && Node->ns->prefix != nullptr) {
        return TextFromXmlChars(Node->ns->prefix) + QStringLiteral(":") + Name;
    }
    return Name;
}

/**
 * @brief The qualified name of an attribute: prefix:name, or the plain name.
 * @param Attribute The attribute.
 * @return The qualified name.
 */
static QString QualifiedAttributeName(xmlAttrPtr Attribute)
{
    if (Attribute == nullptr) {
        return QString();
    }
    QString Name = TextFromXmlChars(Attribute->name);
    if (Attribute->ns != nullptr && Attribute->ns->prefix != nullptr) {
        return TextFromXmlChars(Attribute->ns->prefix) + QStringLiteral(":") + Name;
    }
    return Name;
}

/**
 * @brief Escapes a value for an attribute in double quotes.
 * @param Value The value.
 * @return The escaped value.
 */
static QString EscapeAttributeValue(const QString& Value)
{
    QString Escaped = Value;
    Escaped.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    Escaped.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    Escaped.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    Escaped.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    Escaped.replace(QLatin1Char('\t'), QStringLiteral("&#9;"));
    Escaped.replace(QLatin1Char('\n'), QStringLiteral("&#10;"));
    Escaped.replace(QLatin1Char('\r'), QStringLiteral("&#13;"));
    return Escaped;
}

/**
 * @brief The open tag of an element, or its self-closing tag.
 * @param Node The element.
 * @param SelfClosing True for a self-closing tag.
 * @return The tag text.
 */
static QString OpenTagText(xmlNodePtr Node, bool SelfClosing)
{
    QString Tag = QStringLiteral("<") + QualifiedName(Node);
    for (xmlNsPtr Ns = Node->nsDef; Ns != nullptr; Ns = Ns->next) {
        QString Prefix = TextFromXmlChars(Ns->prefix);
        QString Href = TextFromXmlChars(Ns->href);
        if (Prefix.isEmpty()) {
            Tag += QStringLiteral(" xmlns=\"") + EscapeAttributeValue(Href) +
                   QStringLiteral("\"");
        } else {
            Tag += QStringLiteral(" xmlns:") + Prefix + QStringLiteral("=\"") +
                   EscapeAttributeValue(Href) + QStringLiteral("\"");
        }
    }
    for (xmlAttrPtr Attribute = Node->properties; Attribute != nullptr;
         Attribute = Attribute->next) {
        QByteArray NameUtf8 = Utf8Bytes(TextFromXmlChars(Attribute->name));
        QString Value = DocDocument::NodeAttribute(Node, NameUtf8.constData());
        Tag += QStringLiteral(" ") + QualifiedAttributeName(Attribute) +
               QStringLiteral("=\"") + EscapeAttributeValue(Value) +
               QStringLiteral("\"");
    }
    Tag += SelfClosing ? QStringLiteral("/>") : QStringLiteral(">");
    return Tag;
}

/**
 * @brief The indentation for a depth: four spaces per depth.
 * @param Depth The depth.
 * @return The indentation.
 */
static QString IndentText(int Depth)
{
    return QString(4 * Depth, QLatin1Char(' '));
}

/**
 * @brief Tests whether a name is a block-level container.
 *
 * Block-level containers get a newline and indent before each
 * child element and before their closing tag. Every other
 * element is mixed content and is written inline.
 * @param Name The element name.
 * @return True for a block-level container.
 */
static bool IsBlockContainerName(const QString& Name)
{
    static const char* Names[] = {
        "rfc", "front", "middle", "back", "section", "references",
        "reference", "abstract", "note", "table", "thead", "tbody",
        "tfoot", "tr", "figure", "artset", "dl", "ul", "ol", "address",
        "postal", "author"
    };
    for (const char* Known : Names) {
        if (Name == QLatin1String(Known)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief True when an <abstract> holds anything worth writing.
 *
 * Any child that is not a blank <t> counts: a non-blank element,
 * a comment, a processing instruction, an entity reference, or
 * non-whitespace text. An abstract holding only blank lines is
 * empty, not content: writing it would leave an empty
 * <abstract>, which the schema rejects.
 * @param Node The <abstract> element.
 * @return True when the abstract must be written.
 */
static bool AbstractHasTreeContent(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            if (DocDocument::NodeNameEquals(Child, "t") &&
                TElementIsBlank(Child)) {
                continue;
            }
            return true;
        }
        if (IsCommentKind(Child) || IsPiKind(Child) || IsEntityRefKind(Child)) {
            return true;
        }
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            !DocDocument::IsWhitespaceText(Child)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief True when a <note> holds anything worth writing.
 *
 * A name, a kept attribute other than removeInRFC, or any body
 * child that is not a blank <t> counts. A note whose body is all
 * blank lines holds nothing: writing it would leave an empty
 * <note>, which the schema rejects, so such a note is skipped
 * on save, the same way an empty abstract is skipped.
 * @param Note The <note> element.
 * @return True when the note must be written.
 */
static bool NoteHasTreeContent(xmlNodePtr Note)
{
    if (Note == nullptr) {
        return false;
    }
    xmlNodePtr NameNode = DocDocument::ChildElement(Note, "name");
    if (NameNode != nullptr &&
        !DocDocument::NodeText(NameNode).trimmed().isEmpty()) {
        return true;
    }
    for (xmlAttrPtr Attribute = Note->properties; Attribute != nullptr;
         Attribute = Attribute->next) {
        if (TextFromXmlChars(Attribute->name) != QLatin1String("removeInRFC")) {
            return true;
        }
    }
    for (xmlNodePtr Child = Note->children; Child != nullptr;
         Child = Child->next) {
        if (IsElementKind(Child)) {
            if (DocDocument::NodeNameEquals(Child, "name")) {
                continue;
            }
            if (DocDocument::NodeNameEquals(Child, "t") &&
                TElementIsBlank(Child)) {
                continue;
            }
            return true;
        }
        if (IsCommentKind(Child) || IsPiKind(Child) || IsEntityRefKind(Child)) {
            return true;
        }
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            !DocDocument::IsWhitespaceText(Child)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Serializes one element into a buffer, recursively.
 *
 * Block-level containers are pretty-printed: a newline and
 * indent before each child element and before the closing tag,
 * at four spaces per depth. Mixed-content elements are dumped
 * whole with xmlNodeDump, format 0, so no whitespace is added
 * inside them. Whitespace-only text nodes between block-level
 * siblings are skipped; the writer adds its own indentation.
 * A blank <t> writes as a blank line, and a comments-only <t>
 * writes as its bare comments.
 * @param Buffer The buffer.
 * @param Node The element.
 * @param Depth The indent depth of the element.
 */
static void SerializeElementInto(xmlBufferPtr Buffer, xmlNodePtr Node,
                                 int Depth)
{
    if (Buffer == nullptr || !IsElementKind(Node)) {
        return;
    }
    QString Name = TextFromXmlChars(Node->name);
    if (!IsBlockContainerName(Name)) {
        DumpNode(Buffer, Node);
        return;
    }
    if (Name == QLatin1String("abstract") && !AbstractHasTreeContent(Node)) {
        return;
    }
    if (Name == QLatin1String("note") && !NoteHasTreeContent(Node)) {
        return;
    }
    QVector<xmlNodePtr> Renderable;
    for (xmlNodePtr Child = Node->children; Child != nullptr;
         Child = Child->next) {
        if (DocDocument::IsWhitespaceText(Child)) {
            continue;
        }
        Renderable.append(Child);
    }
    if (Renderable.isEmpty()) {
        AppendToBuffer(Buffer, OpenTagText(Node, true));
        return;
    }
    AppendToBuffer(Buffer, OpenTagText(Node, false));
    bool HasBodyChild = false;
    for (xmlNodePtr Child : Renderable) {
        if (IsElementKind(Child)) {
            QString ChildName = TextFromXmlChars(Child->name);
            if (ChildName != QLatin1String("name")) {
                HasBodyChild = true;
            }
            if (ChildName == QLatin1String("t") && TElementIsBlank(Child)) {
                AppendToBuffer(Buffer, QStringLiteral("\n"));
                continue;
            }
            AppendToBuffer(Buffer, QStringLiteral("\n") + IndentText(Depth + 1));
            if (ChildName == QLatin1String("t") &&
                CommentsOnlyTElement(Child)) {
                for (xmlNodePtr Comment = Child->children; Comment != nullptr;
                     Comment = Comment->next) {
                    if (IsCommentKind(Comment)) {
                        DumpNode(Buffer, Comment);
                    }
                }
                continue;
            }
            SerializeElementInto(Buffer, Child, Depth + 1);
        } else {
            AppendToBuffer(Buffer, QStringLiteral("\n") + IndentText(Depth + 1));
            DumpNode(Buffer, Child);
        }
    }
    if (Name == QLatin1String("note") && !HasBodyChild) {
        // A note with a name but no body writes one empty <t>:
        // the schema requires at least one block.
        AppendToBuffer(Buffer, QStringLiteral("\n") + IndentText(Depth + 1) +
                                QStringLiteral("<t/>"));
    }
    AppendToBuffer(Buffer, QStringLiteral("\n") + IndentText(Depth) +
                            QStringLiteral("</") + QualifiedName(Node) +
                            QStringLiteral(">"));
}

QString DocDocument::SerializeNode(xmlNodePtr Node)
{
    if (Node == nullptr) {
        return QString();
    }
    if (IsElementKind(Node) && NodeNameEquals(Node, "t") &&
        TElementIsBlank(Node)) {
        return QString();
    }
    xmlBufferPtr Buffer = xmlBufferCreate();
    if (Buffer == nullptr) {
        return QString();
    }
    if (IsElementKind(Node) && NodeNameEquals(Node, "t") &&
        CommentsOnlyTElement(Node)) {
        for (xmlNodePtr Child = Node->children; Child != nullptr;
             Child = Child->next) {
            if (IsCommentKind(Child)) {
                DumpNode(Buffer, Child);
            }
        }
    } else if (IsElementKind(Node)) {
        SerializeElementInto(Buffer, Node, 0);
    } else {
        DumpNode(Buffer, Node);
    }
    QString Text = BufferText(Buffer);
    xmlBufferFree(Buffer);
    return Text;
}

QString DocDocument::SerializeBodyNodes(const QVector<xmlNodePtr>& Editable,
                                        const QVector<DocPreservedItem>& Preserved)
{
    QStringList Pieces;
    QVector<DocPreservedItem> Ordered = Preserved;
    std::stable_sort(Ordered.begin(), Ordered.end(),
                     [](const DocPreservedItem& Left,
                        const DocPreservedItem& Right) {
                         return Left.AfterNodes < Right.AfterNodes;
                     });
    int Emitted = 0;
    for (const DocPreservedItem& Item : Ordered) {
        int At = Item.AfterNodes;
        if (At < 0) {
            At = 0;
        }
        if (At > Editable.size()) {
            At = Editable.size();
        }
        while (Emitted < At) {
            Pieces.append(SerializeNode(Editable.at(Emitted)));
            ++Emitted;
        }
        Pieces.append(SerializeNode(Item.Node));
    }
    while (Emitted < Editable.size()) {
        Pieces.append(SerializeNode(Editable.at(Emitted)));
        ++Emitted;
    }
    return Pieces.join(QStringLiteral("\n"));
}

QString DocDocument::ListRunToXml(xmlNodePtr Run)
{
    if (Run == nullptr || !IsElementKind(Run)) {
        return QString();
    }
    QString Name = TextFromXmlChars(Run->name);
    if (!IsBlockListName(Name)) {
        return QString();
    }
    if (!ListElementConverts(Run)) {
        return QString();
    }
    return SerializeNode(Run);
}

bool DocDocument::ListRunFromXml(const QString& Xml, xmlNodePtr& Run)
{
    Run = nullptr;
    xmlInitParser();
    xmlResetLastError();
    QByteArray XmlUtf8 = Utf8Bytes(Xml);
    xmlDocPtr Parsed = xmlReadMemory(XmlUtf8.constData(), XmlUtf8.size(),
                                     nullptr, nullptr,
                                     XML_PARSE_NONET | XML_PARSE_NOERROR |
                                     XML_PARSE_NOWARNING);
    if (Parsed == nullptr) {
        return false;
    }
    xmlNodePtr Root = xmlDocGetRootElement(Parsed);
    bool Ok = false;
    if (Root != nullptr && IsElementKind(Root)) {
        QString Name = TextFromXmlChars(Root->name);
        if (IsBlockListName(Name) && ListElementConverts(Root)) {
            Run = CopyNode(Root);
            Ok = Run != nullptr;
        }
    }
    xmlFreeDoc(Parsed);
    return Ok;
}

/**
 * @brief Updates the write-time values of a document tree.
 *
 * The <date> element of the front is set to the current date,
 * created after the authors when missing. The <rfc> attributes
 * take their defaults when empty (category "std", ipr
 * "trust200902", submissionType "IETF"), and an empty docName
 * is removed. The title's abbrev and ascii attributes are
 * trimmed, and removed when empty. A seriesInfo row naming
 * Internet-Draft takes its value from the draft name: the two
 * must match, or xml2rfc refuses the file.
 * @param Rfc The <rfc> element.
 */
static void UpdateWriteDefaults(xmlNodePtr Rfc)
{
    if (Rfc == nullptr) {
        return;
    }
    // Bug 428: a document holding xi:include nodes must declare
    // the XInclude namespace on <rfc>, or the writer emits
    // <xi:include/> with an unbound prefix. The declaration is
    // added only when an include exists, so a document with none
    // gains no spurious declaration. This runs for both callers
    // of the write defaults (WriteXml and LongLiteralLines), so
    // the saved file and the long-line check agree.
    if (!DocDocument::DocumentIncludeNodes(Rfc).isEmpty()) {
        DocDocument::EnsureXIncludeNamespace(Rfc);
    }
    QString Name = DocDocument::NodeAttribute(Rfc, "docName").trimmed();
    DocDocument::SetNodeAttribute(Rfc, "docName", Name);
    QString Category = DocDocument::NodeAttribute(Rfc, "category").trimmed();
    DocDocument::SetNodeAttribute(Rfc, "category",
                                  Category.isEmpty() ? QStringLiteral("std")
                                                     : Category);
    // A Standards Track document requires IETF consensus:
    // xml2rfc warns (and overrides the schema default of
    // false) when consensus is unset, so an STD document
    // carries consensus="true" explicitly and the warning
    // never appears. Other categories are left alone:
    // consensus is their author's choice. An explicitly set
    // value is never overwritten.
    QString Consensus = DocDocument::NodeAttribute(Rfc, "consensus").trimmed();
    if (Consensus.isEmpty() &&
        DocDocument::NodeAttribute(Rfc, "category").trimmed() ==
            QLatin1String("std")) {
        DocDocument::SetNodeAttribute(Rfc, "consensus",
                                      QStringLiteral("true"));
    }
    QString Ipr = DocDocument::NodeAttribute(Rfc, "ipr").trimmed();
    DocDocument::SetNodeAttribute(Rfc, "ipr",
                                  Ipr.isEmpty() ? QStringLiteral("trust200902")
                                                : Ipr);
    QString SubmissionType =
        DocDocument::NodeAttribute(Rfc, "submissionType").trimmed();
    DocDocument::SetNodeAttribute(Rfc, "submissionType",
                                  SubmissionType.isEmpty()
                                      ? QStringLiteral("IETF")
                                      : SubmissionType);
    xmlNodePtr Front = DocDocument::ChildElement(Rfc, "front");
    if (Front == nullptr) {
        return;
    }
    xmlNodePtr TitleNode = DocDocument::ChildElement(Front, "title");
    if (TitleNode != nullptr) {
        QString Abbrev = DocDocument::NodeAttribute(TitleNode, "abbrev").trimmed();
        DocDocument::SetNodeAttribute(TitleNode, "abbrev", Abbrev);
        QString Ascii = DocDocument::NodeAttribute(TitleNode, "ascii").trimmed();
        DocDocument::SetNodeAttribute(TitleNode, "ascii", Ascii);
    }
    for (xmlNodePtr Info : DocDocument::ChildElements(Front, "seriesInfo")) {
        if (DocDocument::NodeAttribute(Info, "name").trimmed() ==
            QLatin1String("Internet-Draft")) {
            DocDocument::SetNodeAttribute(Info, "value", Name);
        }
    }
    QDate Today = QDate::currentDate();
    xmlNodePtr DateNode = DocDocument::ChildElement(Front, "date");
    if (DateNode == nullptr) {
        DateNode = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("date"));
        if (DateNode == nullptr) {
            return;
        }
        InsertAfterPredecessor(Front, DateNode,
                               { "author", "seriesInfo", "title" });
    }
    DocDocument::SetNodeAttribute(DateNode, "day", QString::number(Today.day()));
    DocDocument::SetNodeAttribute(DateNode, "month",
                                  Today.toString(QStringLiteral("MMMM")));
    DocDocument::SetNodeAttribute(DateNode, "year",
                                  QString::number(Today.year()));
}

/**
 * @brief True when a document-level child is kept and written back.
 *
 * A document type declaration, a comment, and a processing
 * instruction outside <rfc> are kept (Bug 559): they are valid
 * content, and DocumentXmlText writes them back in place. The
 * tool's own "used as an aid" comment is kept only when the
 * caller is not already writing it (AddAidComment), so it is
 * never duplicated and never lost. Anything else at this level
 * writes nothing: whitespace is formatting, and non-whitespace
 * text and entity references are not well-formed XML outside
 * the root, so they cannot occur in a file the editor can open.
 * @param Child The document-level child to test.
 * @param AddAidComment True when the caller writes the aid comment.
 * @return True when the child is written back.
 */
static bool DocumentChildIsPreserved(xmlNodePtr Child, bool AddAidComment)
{
    if (Child == nullptr) {
        return false;
    }
    if (Child->type == XML_DTD_NODE) {
        return true;
    }
    if (IsCommentKind(Child)) {
        if (AddAidComment && Child->content != nullptr) {
            QString Comment = TextFromXmlChars(
                reinterpret_cast<const xmlChar*>(Child->content));
            if (Comment.contains(QStringLiteral("InternetDraftEditor"))) {
                return false;
            }
        }
        return true;
    }
    if (IsPiKind(Child)) {
        return true;
    }
    return false;
}

/**
 * @brief The exact XML text WriteXml writes for a document.
 *
 * This is the single serialisation WriteXml and LongLiteralLines
 * share, so the two can never drift apart: the XML declaration,
 * the optional "used as an aid" comment (Bug 505), the
 * document-level content the editor keeps (Bug 559: a document
 * type declaration, comments, and processing instructions
 * outside <rfc>, written back in place in their original order
 * relative to the root), the <rfc> element, and a trailing
 * newline. The caller runs UpdateWriteDefaults first, as
 * WriteXml does, so the defaults (the <date>, the <rfc>
 * attributes) are already in force and the text matches the
 * file that will be written line for line.
 * @param Document The document to serialise.
 * @param AddAidComment True when the aid comment goes in.
 * @return The XML text, empty when the writer could not start.
 */
static QString DocumentXmlText(xmlDocPtr Document, bool AddAidComment)
{
    xmlNodePtr Rfc = (Document == nullptr)
        ? nullptr : xmlDocGetRootElement(Document);
    if (Rfc == nullptr) {
        return QString();
    }
    xmlBufferPtr Buffer = xmlBufferCreate();
    if (Buffer == nullptr) {
        return QString();
    }
    AppendToBuffer(Buffer, QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"));
    // Bug 505: a comment naming this tool and its version, at
    // the top of the file, before the root element. It is added
    // only when the caller says the tool created or modified
    // the content, or the file already carries it (so an
    // unchanged re-save keeps it). The version is the About
    // version.
    if (AddAidComment) {
        QString Aid = QStringLiteral("<!-- InternetDraftEditor %1 was used as an aid to create this document. https://github.com/RiverExplorer/InternetDraftEditor -->\n")
                          .arg(QCoreApplication::applicationVersion());
        AppendToBuffer(Buffer, Aid);
    }
    // Bug 559: the document-level content before the root, each
    // on its own line, in its original order.
    for (xmlNodePtr Child = Document->children; Child != nullptr;
         Child = Child->next) {
        if (Child == Rfc) {
            break;
        }
        if (DocumentChildIsPreserved(Child, AddAidComment)) {
            DumpNode(Buffer, Child);
            AppendToBuffer(Buffer, QStringLiteral("\n"));
        }
    }
    SerializeElementInto(Buffer, Rfc, 0);
    // Bug 559: the document-level content after the root, each
    // starting a new line after it, in its original order.
    for (xmlNodePtr Child = Rfc->next; Child != nullptr;
         Child = Child->next) {
        if (DocumentChildIsPreserved(Child, AddAidComment)) {
            AppendToBuffer(Buffer, QStringLiteral("\n"));
            DumpNode(Buffer, Child);
        }
    }
    AppendToBuffer(Buffer, QStringLiteral("\n"));
    QString Xml = BufferText(Buffer);
    xmlBufferFree(Buffer);
    return Xml;
}

bool DocDocument::WriteXml(const QString& Path, QString& Error,
                           bool AddAidComment) const
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        Error = QStringLiteral("There is no document to write.");
        return false;
    }
    UpdateWriteDefaults(Rfc);
    QString Xml = DocumentXmlText(_Document, AddAidComment);
    if (Xml.isEmpty()) {
        Error = QStringLiteral("The XML writer could not be started.");
        return false;
    }
    QFile File(Path);
    if (!File.open(QIODevice::WriteOnly | QIODevice::Text)) {
        Error = File.errorString();
        return false;
    }
    if (File.write(Xml.toUtf8()) < 0) {
        Error = File.errorString();
        return false;
    }
    return true;
}

/**
 * @brief The node in a copied tree matching one in the original (Bug 447).
 *
 * The copy is a structural clone, so the two trees are walked
 * in parallel, child for child, and the copy node is returned
 * when the original node is the wanted one. No stored pointer
 * into the original tree is ever used against the copy.
 * @param Original The original node, borrowed.
 * @param Copy The matching node in the copied tree, borrowed.
 * @param Wanted The original node to match, borrowed.
 * @return The matching copy node, or nullptr when absent.
 */
static xmlNodePtr CounterpartNode(xmlNodePtr Original, xmlNodePtr Copy,
                                  xmlNodePtr Wanted)
{
    if (Original == nullptr || Copy == nullptr) {
        return nullptr;
    }
    if (Original == Wanted) {
        return Copy;
    }
    xmlNodePtr OriginalChild = Original->children;
    xmlNodePtr CopyChild = Copy->children;
    while (OriginalChild != nullptr && CopyChild != nullptr) {
        xmlNodePtr Found = CounterpartNode(OriginalChild, CopyChild, Wanted);
        if (Found != nullptr) {
            return Found;
        }
        OriginalChild = OriginalChild->next;
        CopyChild = CopyChild->next;
    }
    return nullptr;
}

QString DocDocument::FullDocumentXml(xmlNodePtr Parent,
                                     const QVector<xmlNodePtr>& LiveEditable,
                                     const QVector<DocPreservedItem>& LivePreserved,
                                     const QVector<xmlNodePtr>& LiveSections) const
{
    xmlNodePtr Rfc = RfcNode();
    if (Rfc == nullptr) {
        return QString();
    }
    // Bug 447: work on a deep copy, so the substitution below
    // never touches the stored tree and viewing never modifies
    // the document or marks it changed.
    DocDocument Copy(*this);
    xmlNodePtr CopyRfc = Copy.RfcNode();
    if (CopyRfc == nullptr) {
        return QString();
    }
    if (Parent != nullptr) {
        xmlNodePtr CopyParent = CounterpartNode(Rfc, CopyRfc, Parent);
        if (CopyParent != nullptr) {
            // The live nodes are borrowed: copy them, so the
            // caller's nodes stay theirs and RebuildBodyChildren
            // can adopt the copies into the copied tree.
            QVector<xmlNodePtr> EditableCopies;
            for (xmlNodePtr Node : LiveEditable) {
                xmlNodePtr NodeCopy = CopyNode(Node);
                if (NodeCopy != nullptr) {
                    EditableCopies.append(NodeCopy);
                }
            }
            QVector<DocPreservedItem> PreservedCopies;
            for (const DocPreservedItem& Item : LivePreserved) {
                xmlNodePtr NodeCopy = CopyNode(Item.Node);
                if (NodeCopy != nullptr) {
                    DocPreservedItem ItemCopy;
                    ItemCopy.AfterNodes = Item.AfterNodes;
                    ItemCopy.Node = NodeCopy;
                    PreservedCopies.append(ItemCopy);
                }
            }
            RebuildBodyChildren(CopyParent, EditableCopies, PreservedCopies);
            // Bug 449: pasted <section> nodes are not body nodes,
            // so RebuildBodyChildren never sees them. Their copies
            // go after the body, the same placement as pasting
            // subsections into the document, so the candidate
            // shows them where the apply will put them.
            for (xmlNodePtr Section : LiveSections) {
                xmlNodePtr SectionCopy = CopyNode(Section);
                if (SectionCopy != nullptr) {
                    xmlAddChild(CopyParent, SectionCopy);
                }
            }
        }
    }
    // No aid comment is added for the view, and the write
    // defaults are not applied: the view shows the model as it
    // stands, including the live body folded in above.
    return DocumentXmlText(Copy.XmlDocument(), false);
}

/**
 * @brief Replaces an element with a text node holding its text.
 * @param Node The element to replace.
 * @param Text The text; empty text just removes the element.
 */
static void ReplaceNodeWithText(xmlNodePtr Node, const QString& Text)
{
    if (Node == nullptr) {
        return;
    }
    if (!Text.isEmpty()) {
        QByteArray TextUtf8 = Utf8Bytes(Text);
        xmlNodePtr TextNode = xmlNewText(
            reinterpret_cast<const xmlChar*>(TextUtf8.constData()));
        if (TextNode != nullptr) {
            xmlAddPrevSibling(Node, TextNode);
        }
    }
    UnlinkAndFreeNode(Node);
}

/**
 * @brief Formats one skipped-content description for the save warning.
 *
 * The description names the file line, when the parser recorded
 * one, and what was dropped, so the user can find and correct it.
 * The caller builds the description before the node is replaced
 * or freed, since ReplaceNodeWithText frees the node it replaces.
 * @param Node The node that was dropped, or the element holding it.
 * @param Detail What was dropped, such as "markup <em> inside a <title>".
 * @return The description, such as "Line 42: markup <em> inside a <title>".
 */
static QString SkippedDescription(xmlNodePtr Node, const QString& Detail)
{
    if (Node != nullptr && Node->line > 0) {
        return QStringLiteral("Line %1: %2")
            .arg(static_cast<int>(Node->line)).arg(Detail);
    }
    return Detail;
}

/**
 * @brief Flattens a plain-text element: element children are
 *        replaced by their text, and comments, processing
 *        instructions, and entity references are dropped.
 *
 * The text is kept and the markup is dropped, which sets Skipped.
 * @param Element The element to flatten.
 * @param Skipped Set to true when markup was dropped.
 * @param SkippedDetails Appended with one description per dropped markup.
 * @param Context Where the element sits, such as "an author's <organization>".
 */
static void FlattenTextElement(xmlNodePtr Element, bool& Skipped,
                               QStringList& SkippedDetails,
                               const QString& Context)
{
    for (xmlNodePtr Child : CollectChildren(Element)) {
        if (IsElementKind(Child)) {
            QString Text = DocDocument::NodeText(Child);
            QString Detail = SkippedDescription(
                Child, QStringLiteral("markup <%1> inside %2 (text kept, markup dropped)")
                           .arg(TextFromXmlChars(Child->name), Context));
            ReplaceNodeWithText(Child, Text);
            Skipped = true;
            SkippedDetails.append(Detail);
        } else if (IsCommentKind(Child) || IsPiKind(Child) ||
                   IsEntityRefKind(Child)) {
            UnlinkAndFreeNode(Child);
        }
    }
}

/**
 * @brief Normalizes a <title> element: text plus line breaks.
 *
 * Plain <br/> elements are kept as breaks. Any other markup is
 * replaced by its text, which sets Skipped. A <br/> carrying
 * attributes, or holding element children, is markup too. A
 * <br/> holding non-whitespace text loses that text, as the old
 * reader dropped it. Comments, processing instructions, and
 * entity references are dropped silently, as the old reader did.
 * @param Title The <title> element.
 * @param Skipped Set to true when markup was dropped.
 * @param SkippedDetails Appended with one description per dropped markup.
 */
static void NormalizeTitleElement(xmlNodePtr Title, bool& Skipped,
                                  QStringList& SkippedDetails)
{
    for (xmlNodePtr Child : CollectChildren(Title)) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            continue;
        }
        if (IsElementKind(Child) &&
            DocDocument::NodeNameEquals(Child, "br")) {
            if (Child->properties != nullptr || Child->nsDef != nullptr) {
                QString Detail = SkippedDescription(
                    Child, QStringLiteral("a <br/> with attributes or a namespace declaration inside a <title> (text kept, markup dropped)"));
                ReplaceNodeWithText(Child, DocDocument::NodeText(Child));
                Skipped = true;
                SkippedDetails.append(Detail);
                continue;
            }
            bool HasElement = false;
            bool HasContent = false;
            for (xmlNodePtr GrandChild = Child->children; GrandChild != nullptr;
                 GrandChild = GrandChild->next) {
                if (IsElementKind(GrandChild)) {
                    HasElement = true;
                } else if ((IsTextKind(GrandChild) || IsCdataKind(GrandChild)) &&
                           !DocDocument::IsWhitespaceText(GrandChild)) {
                    HasContent = true;
                }
            }
            if (HasElement) {
                QString Detail = SkippedDescription(
                    Child, QStringLiteral("a <br/> holding markup inside a <title> (text kept, markup dropped)"));
                ReplaceNodeWithText(Child, DocDocument::NodeText(Child));
                Skipped = true;
                SkippedDetails.append(Detail);
            } else {
                RemoveAllChildren(Child);
                if (HasContent) {
                    Skipped = true;
                    SkippedDetails.append(SkippedDescription(
                        Child, QStringLiteral("text inside a <br/> in a <title> (dropped)")));
                }
            }
            continue;
        }
        if (IsElementKind(Child)) {
            QString Detail = SkippedDescription(
                Child, QStringLiteral("markup <%1> inside a <title> (text kept, markup dropped)")
                           .arg(TextFromXmlChars(Child->name)));
            ReplaceNodeWithText(Child, DocDocument::NodeText(Child));
            Skipped = true;
            SkippedDetails.append(Detail);
            continue;
        }
        UnlinkAndFreeNode(Child);
    }
}

/**
 * @brief True when a kept <note> element holds nothing at all.
 *
 * An element with no element, comment, processing-instruction,
 * or entity-reference child, no attributes, and only whitespace
 * text holds nothing: it is an empty note, which the schema
 * rejects (a note must hold an element). A name is the note's
 * title, not its content: a note holding only a name still
 * fails the schema, which requires a content element after it.
 * Such a note is dropped on load instead of being kept and
 * written back invalid.
 * @param Note The kept <note> element to check.
 * @return True when the note is empty and may be dropped.
 */
static bool NoteNodeIsEmpty(xmlNodePtr Note)
{
    if (!IsElementKind(Note) ||
        !DocDocument::NodeNameEquals(Note, "note") ||
        Note->properties != nullptr || Note->nsDef != nullptr) {
        return false;
    }
    for (xmlNodePtr Child = Note->children; Child != nullptr;
         Child = Child->next) {
        if (IsTextKind(Child) || IsCdataKind(Child)) {
            if (!DocDocument::IsWhitespaceText(Child)) {
                return false;
            }
        } else if (IsElementKind(Child) &&
                   DocDocument::NodeNameEquals(Child, "name")) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

/**
 * @brief The structural pass over a freshly parsed tree.
 *
 * Markup other than a line break inside a title, markup inside
 * an organization or an email, and stray text outside elements
 * at the <rfc> level cannot be kept; those set Skipped. A
 * document type declaration, a comment, and a processing
 * instruction outside <rfc> ARE kept (Bug 559): they are valid
 * content, and the save writes them back in place. Markup
 * inside a section or reference-list <name> IS kept (Bug 560):
 * it is valid per the v3 schema, and the editor preserves it.
 * A section's title attribute becomes a <name> child.
 * Whitespace-only text inside a src-only <sourcecode> is
 * dropped. Empty notes in the front are dropped on load.
 * @param Document The parsed document.
 * @param Skipped Set to true when content that cannot be kept was found.
 * @param SkippedDetails Appended with one description per skipped item.
 */
static void ApplyStructuralPass(xmlDocPtr Document, bool& Skipped,
                                QStringList& SkippedDetails)
{
    if (Document == nullptr) {
        return;
    }
    xmlNodePtr Root = xmlDocGetRootElement(Document);
    for (xmlNodePtr Child = Document->children; Child != nullptr;
         Child = Child->next) {
        if (Child == Root) {
            continue;
        }
        // Bug 559: a document type declaration, a comment, and a
        // processing instruction outside <rfc> are kept and
        // written back on save (DocumentXmlText), so they are not
        // skipped. Only an entity reference and non-whitespace
        // text outside <rfc> are still dropped: neither is
        // well-formed XML there, so neither can occur in a file
        // the editor can open, and these branches are defensive.
        if (IsEntityRefKind(Child)) {
            Skipped = true;
            SkippedDetails.append(SkippedDescription(
                Child, QStringLiteral("an entity reference outside the <rfc> element")));
        } else if ((IsTextKind(Child) || IsCdataKind(Child)) &&
                   !DocDocument::IsWhitespaceText(Child)) {
            Skipped = true;
            SkippedDetails.append(SkippedDescription(
                Child, QStringLiteral("text outside the <rfc> element")));
        }
    }
    if (Root == nullptr) {
        return;
    }
    for (xmlNodePtr Child : CollectChildren(Root)) {
        if ((IsTextKind(Child) || IsCdataKind(Child)) &&
            !DocDocument::IsWhitespaceText(Child)) {
            QString Detail = SkippedDescription(
                Child, QStringLiteral("stray text inside <rfc>, outside any element"));
            UnlinkAndFreeNode(Child);
            Skipped = true;
            SkippedDetails.append(Detail);
        }
    }
    std::function<void(xmlNodePtr)> Visit = [&](xmlNodePtr Node) {
        for (xmlNodePtr Child : CollectChildren(Node)) {
            Visit(Child);
        }
        if (!IsElementKind(Node)) {
            return;
        }
        QString Name = TextFromXmlChars(Node->name);
        xmlNodePtr Parent = Node->parent;
        QString ParentName;
        if (Parent != nullptr && IsElementKind(Parent)) {
            ParentName = TextFromXmlChars(Parent->name);
        }
        if (Name == QLatin1String("title")) {
            NormalizeTitleElement(Node, Skipped, SkippedDetails);
            return;
        }
        // Bug 560: a section or reference-list <name> is NOT
        // flattened. Its inline markup is valid per the v3
        // schema and the editor keeps it: the outline and the
        // title field show the plain text, the inline pop-up
        // edits the runs in place, and the save writes the
        // <name> back as it stands. There is deliberately no
        // FlattenTextElement call here.
        if (Name == QLatin1String("organization") &&
            ParentName == QLatin1String("author")) {
            FlattenTextElement(Node, Skipped, SkippedDetails,
                               QStringLiteral("an author's <organization>"));
            return;
        }
        if (Name == QLatin1String("email") &&
            ParentName == QLatin1String("address")) {
            FlattenTextElement(Node, Skipped, SkippedDetails,
                               QStringLiteral("an <email>"));
            return;
        }
        if (Name == QLatin1String("section")) {
            if (DocDocument::HasNodeAttribute(Node, "title")) {
                QString TitleAttr = DocDocument::NodeAttribute(Node, "title");
                xmlUnsetProp(Node, reinterpret_cast<const xmlChar*>("title"));
                if (DocDocument::ChildElement(Node, "name") == nullptr &&
                    !TitleAttr.isEmpty()) {
                    xmlNodePtr NameNode = xmlNewNode(
                        nullptr, reinterpret_cast<const xmlChar*>("name"));
                    if (NameNode != nullptr) {
                        DocDocument::SetNodeText(NameNode, TitleAttr);
                        xmlNodePtr First = nullptr;
                        for (xmlNodePtr Child = Node->children;
                             Child != nullptr; Child = Child->next) {
                            if (IsElementKind(Child)) {
                                First = Child;
                                break;
                            }
                        }
                        if (First != nullptr) {
                            xmlAddPrevSibling(First, NameNode);
                        } else {
                            xmlAddChild(Node, NameNode);
                        }
                    }
                }
            }
            return;
        }
        if (Name == QLatin1String("sourcecode") &&
            DocDocument::HasNodeAttribute(Node, "src")) {
            for (xmlNodePtr Child : CollectChildren(Node)) {
                if (IsTextKind(Child) &&
                    DocDocument::IsWhitespaceText(Child)) {
                    UnlinkAndFreeNode(Child);
                }
            }
            return;
        }
    };
    Visit(Root);
    xmlNodePtr Front = DocDocument::ChildElement(Root, "front");
    if (Front != nullptr) {
        for (xmlNodePtr Child : CollectChildren(Front)) {
            if (IsElementKind(Child) &&
                DocDocument::NodeNameEquals(Child, "note") &&
                NoteNodeIsEmpty(Child)) {
                UnlinkAndFreeNode(Child);
            }
        }
    }
}

/**
 * @brief The parse failure of the last read, with its line number (Bug 449).
 *
 * Shared by ReadXml and ReadXmlText: the last libxml2 error, as
 * "Line N: message", or the plain fallback when there is none.
 * @param Fallback The message when no error was recorded.
 * @return The description.
 */
static QString ParseFailureError(const QString& Fallback)
{
    const xmlError* LastError = xmlGetLastError();
    QString Text;
    if (LastError != nullptr && LastError->message != nullptr) {
        Text = TextFromXmlChars(
            reinterpret_cast<const xmlChar*>(LastError->message)).trimmed();
    }
    if (LastError != nullptr && LastError->line > 0 && !Text.isEmpty()) {
        Text = QStringLiteral("Line %1: %2").arg(LastError->line).arg(Text);
    }
    return Text.isEmpty() ? Fallback : Text;
}

bool DocDocument::ReadParsedDocument(xmlDocPtr Parsed, QString& Error)
{
    xmlNodePtr Root = xmlDocGetRootElement(Parsed);
    if (Root == nullptr || !NodeNameEquals(Root, "rfc")) {
        Error = QStringLiteral("The file does not start with an <rfc> element.");
        return false;
    }
    // Bug 505: note whether the file already carries the
    // "used as an aid" comment at the top, before the root
    // element. It is a document-level comment, so it is a
    // child of the parsed document, not of the <rfc> element.
    // When set, a later save re-writes it, so an unchanged
    // re-save does not strip a marker the tool added earlier.
    HasAidComment = false;
    for (xmlNodePtr Child = Parsed->children; Child != nullptr;
         Child = Child->next) {
        if (Child->type == XML_COMMENT_NODE && Child->content != nullptr) {
            QString Comment = TextFromXmlChars(
                reinterpret_cast<const xmlChar*>(Child->content));
            if (Comment.contains(QStringLiteral("InternetDraftEditor"))) {
                HasAidComment = true;
                break;
            }
        }
    }
    bool Skipped = false;
    QStringList Details;
    ApplyStructuralPass(Parsed, Skipped, Details);
    Details.removeDuplicates();
    ResetDocument(Parsed);
    HadSkippedContent = Skipped;
    SkippedDetails = Details;
    return true;
}

bool DocDocument::ReadXml(const QString& Path, QString& Error)
{
    xmlInitParser();
    xmlResetLastError();
    QByteArray PathUtf8 = Utf8Bytes(Path);
    xmlDocPtr Parsed = xmlReadFile(PathUtf8.constData(), nullptr,
                                   XML_PARSE_NONET | XML_PARSE_NOERROR |
                                   XML_PARSE_NOWARNING);
    if (Parsed == nullptr) {
        Error = ParseFailureError(
            QStringLiteral("The file could not be parsed as XML."));
        return false;
    }
    if (!ReadParsedDocument(Parsed, Error)) {
        xmlFreeDoc(Parsed);
        return false;
    }
    return true;
}

bool DocDocument::ReadXmlText(const QString& XmlText, QString& Error)
{
    xmlInitParser();
    xmlResetLastError();
    QByteArray XmlUtf8 = Utf8Bytes(XmlText);
    xmlDocPtr Parsed = xmlReadMemory(XmlUtf8.constData(),
                                     static_cast<int>(XmlUtf8.size()),
                                     nullptr, nullptr,
                                     XML_PARSE_NONET | XML_PARSE_NOERROR |
                                     XML_PARSE_NOWARNING);
    if (Parsed == nullptr) {
        Error = ParseFailureError(
            QStringLiteral("The text could not be parsed as XML."));
        return false;
    }
    if (!ReadParsedDocument(Parsed, Error)) {
        xmlFreeDoc(Parsed);
        return false;
    }
    return true;
}

/**
 * @brief Builds one complete reference entry for the template prefill.
 *
 * The entry is built the way the reference form builds one: a
 * <front> holding the title, the series info rows, the author,
 * and the date, in that order. An empty year and month leave
 * the date out, since a reference to a web page has no
 * publication date.
 * @param Anchor The entry anchor, such as RFC7991.
 * @param Target The web address of the reference, or empty.
 * @param Title The title of the referenced work.
 * @param AuthorFullname The author full name, or empty.
 * @param AuthorOrganization The author organization, or empty.
 * @param AuthorEmail The author email, or empty.
 * @param DateYear The publication year, or empty.
 * @param DateMonth The publication month, or empty.
 * @param SeriesInfo The series info rows, as name and value pairs.
 * @return The new entry node (owned), or nullptr when it could
 *         not be built.
 */
static xmlNodePtr NewPrefilledReferenceEntry(
    const QString& Anchor, const QString& Target, const QString& Title,
    const QString& AuthorFullname, const QString& AuthorOrganization,
    const QString& AuthorEmail, const QString& DateYear,
    const QString& DateMonth,
    const QVector<QPair<QString, QString>>& SeriesInfo)
{
    xmlNodePtr Entry = xmlNewNode(nullptr,
                                  reinterpret_cast<const xmlChar*>("reference"));
    if (Entry == nullptr) {
        return nullptr;
    }
    if (!Anchor.trimmed().isEmpty()) {
        DocDocument::SetNodeAttribute(Entry, "anchor", Anchor.trimmed());
    }
    if (!Target.trimmed().isEmpty()) {
        DocDocument::SetNodeAttribute(Entry, "target", Target.trimmed());
    }
    xmlNodePtr Front = xmlNewChild(Entry, nullptr,
                                   reinterpret_cast<const xmlChar*>("front"),
                                   nullptr);
    if (Front == nullptr) {
        xmlFreeNode(Entry);
        return nullptr;
    }
    if (!Title.trimmed().isEmpty()) {
        QByteArray TitleUtf8 = Utf8Bytes(Title.trimmed());
        xmlNewTextChild(Front, nullptr,
                        reinterpret_cast<const xmlChar*>("title"),
                        reinterpret_cast<const xmlChar*>(TitleUtf8.constData()));
    }
    for (const QPair<QString, QString>& Row : SeriesInfo) {
        xmlNodePtr Series = xmlNewChild(Front, nullptr,
                                        reinterpret_cast<const xmlChar*>("seriesInfo"),
                                        nullptr);
        if (Series != nullptr) {
            DocDocument::SetNodeAttribute(Series, "name", Row.first);
            DocDocument::SetNodeAttribute(Series, "value", Row.second);
        }
    }
    xmlNodePtr Author = DocDocument::AuthorNodeFromFullname(
        AuthorFullname, AuthorOrganization, AuthorEmail);
    if (Author != nullptr) {
        xmlAddChild(Front, Author);
    }
    if (!DateYear.trimmed().isEmpty() || !DateMonth.trimmed().isEmpty()) {
        xmlNodePtr Date = xmlNewChild(Front, nullptr,
                                      reinterpret_cast<const xmlChar*>("date"),
                                      nullptr);
        if (Date != nullptr) {
            if (!DateYear.trimmed().isEmpty()) {
                DocDocument::SetNodeAttribute(Date, "year", DateYear.trimmed());
            }
            if (!DateMonth.trimmed().isEmpty()) {
                DocDocument::SetNodeAttribute(Date, "month", DateMonth.trimmed());
            }
        }
    }
    return Entry;
}

DocDocument DocDocument::NewWithDefaults(const QString& DocName,
                                         const QString& Title,
                                         const QString& Fullname,
                                         const QString& Organization,
                                         const QString& Email)
{
    xmlInitParser();
    DocDocument Document;
    QString CleanName = DocName.trimmed();
    QString CleanTitle = Title.trimmed();
    xmlDocPtr Parsed = xmlNewDoc(reinterpret_cast<const xmlChar*>("1.0"));
    if (Parsed == nullptr) {
        return Document;
    }
    xmlNodePtr Rfc = xmlNewNode(nullptr, reinterpret_cast<const xmlChar*>("rfc"));
    if (Rfc == nullptr) {
        xmlFreeDoc(Parsed);
        return Document;
    }
    xmlDocSetRootElement(Parsed, Rfc);
    if (!CleanName.isEmpty()) {
        SetNodeAttribute(Rfc, "docName", CleanName);
    }
    SetNodeAttribute(Rfc, "category", QStringLiteral("std"));
    SetNodeAttribute(Rfc, "ipr", QStringLiteral("trust200902"));
    SetNodeAttribute(Rfc, "submissionType", QStringLiteral("IETF"));
    xmlNodePtr Front = xmlNewChild(Rfc, nullptr,
                                   reinterpret_cast<const xmlChar*>("front"),
                                   nullptr);
    if (Front == nullptr) {
        xmlFreeDoc(Parsed);
        return Document;
    }
    xmlNodePtr TitleNode = xmlNewChild(Front, nullptr,
                                       reinterpret_cast<const xmlChar*>("title"),
                                       nullptr);
    if (TitleNode != nullptr) {
        // The abbreviated title prefills with the title when the
        // title is 40 characters or fewer; a longer title leaves
        // it empty for the author to write.
        if (CleanTitle.size() <= 40) {
            SetNodeAttribute(TitleNode, "abbrev", CleanTitle);
        }
        SetNodeText(TitleNode, CleanTitle);
    }
    xmlNodePtr Series = xmlNewChild(Front, nullptr,
                                    reinterpret_cast<const xmlChar*>("seriesInfo"),
                                    nullptr);
    if (Series != nullptr) {
        SetNodeAttribute(Series, "name", QStringLiteral("Internet-Draft"));
        SetNodeAttribute(Series, "value", CleanName);
    }
    xmlNodePtr Author = AuthorNodeFromFullname(Fullname, Organization, Email);
    if (Author != nullptr) {
        xmlAddChild(Front, Author);
    }
    QByteArray AreaUtf8 = Utf8Bytes(QStringLiteral("General"));
    xmlNewTextChild(Front, nullptr, reinterpret_cast<const xmlChar*>("area"),
                    reinterpret_cast<const xmlChar*>(AreaUtf8.constData()));
    xmlNodePtr Abstract = xmlNewChild(Front, nullptr,
                                      reinterpret_cast<const xmlChar*>("abstract"),
                                      nullptr);
    if (Abstract != nullptr) {
        xmlNodePtr Example = ExampleAbstractNode();
        if (Example != nullptr) {
            xmlAddChild(Abstract, Example);
        }
    }
    // One note is prefilled: the tool that created the draft,
    // with its version. The version comes from the application
    // version, so it can never drift from the version in main.cpp.
    xmlNodePtr Note = xmlNewChild(Front, nullptr,
                                  reinterpret_cast<const xmlChar*>("note"),
                                  nullptr);
    if (Note != nullptr) {
        QByteArray NoteNameUtf8 = Utf8Bytes(QStringLiteral("Created With"));
        xmlNewTextChild(Note, nullptr, reinterpret_cast<const xmlChar*>("name"),
                        reinterpret_cast<const xmlChar*>(NoteNameUtf8.constData()));
        QString CreatedText = QStringLiteral("InternetDraftsEditor ") +
                              QCoreApplication::applicationVersion();
        QByteArray CreatedUtf8 = Utf8Bytes(CreatedText);
        xmlNewTextChild(Note, nullptr, reinterpret_cast<const xmlChar*>("t"),
                        reinterpret_cast<const xmlChar*>(CreatedUtf8.constData()));
    }
    xmlNodePtr Middle = xmlNewChild(Rfc, nullptr,
                                    reinterpret_cast<const xmlChar*>("middle"),
                                    nullptr);
    if (Middle != nullptr) {
        // The outline is prefilled with the required and optional
        // middle sections, in the recommended order: Introduction,
        // Terminology, Implementation Status, Privacy
        // Considerations, Security Considerations, IANA
        // Considerations, Acknowledgements. Status of This Memo,
        // Copyright Notice, and Authors' Addresses are generated
        // by xml2rfc, not prefilled here. Each optional section
        // starts with a comment saying it is optional and what
        // it is for; the author deletes the section when it is
        // not needed. Required sections start empty, and the
        // author adds body sections between Terminology and
        // Implementation Status.
        auto AddSection = [&](const QString& TitleText, const QString& Comment) {
            xmlNodePtr Section = NewSectionNode(TitleText);
            if (Section == nullptr) {
                return;
            }
            xmlAddChild(Middle, Section);
            if (!Comment.isEmpty()) {
                QByteArray CommentUtf8 = Utf8Bytes(Comment);
                xmlNodePtr CommentNode = xmlNewComment(
                    reinterpret_cast<const xmlChar*>(CommentUtf8.constData()));
                if (CommentNode != nullptr) {
                    xmlAddChild(Section, CommentNode);
                }
            }
        };
        AddSection(QStringLiteral("Introduction"), QString());
        AddSection(QStringLiteral("Terminology"),
                   QStringLiteral("Optional section. Define the terms this document uses here, including the BCP 14 requirement words (MUST, SHOULD, MAY, and their negatives) and the paragraph explaining them. Delete this section if the document needs no definitions."));
        AddSection(QStringLiteral("Implementation Status"),
                   QStringLiteral("Optional section. Record the implementation status of this specification here, as described in BCP 205 (RFC 7942). This section is temporary and is removed before publication as an RFC. Delete this section if it does not apply."));
        AddSection(QStringLiteral("Privacy Considerations"),
                   QStringLiteral("Optional section, recommended by RFC 6973. Discuss the privacy properties of the protocol here. Delete this section if there is nothing to record."));
        AddSection(QStringLiteral("Security Considerations"), QString());
        AddSection(QStringLiteral("IANA Considerations"), QString());
        AddSection(QStringLiteral("Acknowledgements"),
                   QStringLiteral("Optional section. Thank the people who contributed to this document here, including contributors whose work is not covered by authorship. Delete this section if it is not needed."));
    }
    xmlNodePtr Back = xmlNewChild(Rfc, nullptr,
                                  reinterpret_cast<const xmlChar*>("back"),
                                  nullptr);
    if (Back != nullptr) {
        // The back matter is prefilled with the IETF form of the
        // reference lists: one outer "References" list holding a
        // "Normative References" list and an "Informative
        // References" list. Each nested list starts with one
        // entry the author can keep or remove: the normative list
        // cites RFC 7991, the document that defines this format,
        // and the informative list cites this editor's public
        // repository, authored with the draft author's public
        // details. The author adds entries and removes a list
        // when it is not needed.
        xmlNodePtr Outer = xmlNewChild(Back, nullptr,
                                       reinterpret_cast<const xmlChar*>("references"),
                                       nullptr);
        if (Outer != nullptr) {
            QByteArray OuterNameUtf8 = Utf8Bytes(QStringLiteral("References"));
            xmlNewTextChild(Outer, nullptr,
                            reinterpret_cast<const xmlChar*>("name"),
                            reinterpret_cast<const xmlChar*>(OuterNameUtf8.constData()));
            xmlNodePtr Normative = xmlNewChild(Outer, nullptr,
                                               reinterpret_cast<const xmlChar*>("references"),
                                               nullptr);
            if (Normative != nullptr) {
                QByteArray NormativeNameUtf8 =
                    Utf8Bytes(QStringLiteral("Normative References"));
                xmlNewTextChild(Normative, nullptr,
                                reinterpret_cast<const xmlChar*>("name"),
                                reinterpret_cast<const xmlChar*>(NormativeNameUtf8.constData()));
                QVector<QPair<QString, QString>> Series;
                Series.append(QPair<QString, QString>(
                    QStringLiteral("RFC"), QStringLiteral("7991")));
                Series.append(QPair<QString, QString>(
                    QStringLiteral("DOI"), QStringLiteral("10.17487/RFC7991")));
                xmlNodePtr Entry = NewPrefilledReferenceEntry(
                    QStringLiteral("RFC7991"),
                    QStringLiteral("https://www.rfc-editor.org/info/rfc7991"),
                    QStringLiteral("The \"xml2rfc\" Version 3 Vocabulary"),
                    QStringLiteral("Paul Hoffman"), QStringLiteral("ICANN"),
                    QString(), QStringLiteral("2016"),
                    QStringLiteral("December"), Series);
                if (Entry != nullptr) {
                    xmlAddChild(Normative, Entry);
                }
            }
            xmlNodePtr Informative = xmlNewChild(Outer, nullptr,
                                                 reinterpret_cast<const xmlChar*>("references"),
                                                 nullptr);
            if (Informative != nullptr) {
                QByteArray InformativeNameUtf8 =
                    Utf8Bytes(QStringLiteral("Informative References"));
                xmlNewTextChild(Informative, nullptr,
                                reinterpret_cast<const xmlChar*>("name"),
                                reinterpret_cast<const xmlChar*>(InformativeNameUtf8.constData()));
                xmlNodePtr Entry = NewPrefilledReferenceEntry(
                    QStringLiteral("InternetDraftEditor"),
                    QStringLiteral("https://github.com/RiverExplorer/InternetDraftEditor"),
                    QStringLiteral("InternetDraftEditor"),
                    Fullname, Organization, Email,
                    QString(), QString(),
                    QVector<QPair<QString, QString>>());
                if (Entry != nullptr) {
                    xmlAddChild(Informative, Entry);
                }
            }
        }
    }
    Document.ResetDocument(Parsed);
    Document.HadSkippedContent = false;
    Document.SkippedDetails.clear();
    return Document;
}
