// Copyright (c) 2026 RiverExplorer LLC
// RiverExplorer is a registered trademark of Douglas Mark Royer.
//
// This software is released under the MIT License.
// See LICENSE.md for the full license text.

/**
 * @file MainWindow.h
 * @brief Main window for the InternetDraftsEditor (goal #1).
 *
 * The window is split like the CoOp editor: the outline on the
 * left, the details on the right. The outline holds the document
 * settings plus the three parts of the draft (front, middle,
 * back) with their sub-parts.
 * Sections in the middle can be added, inserted, removed, and
 * rearranged. The details pane edits the selected part.
 *
 * File > Save writes the draft as RFCXML version 3. File > Run
 * xml2rfc runs xml2rfc on the saved file and shows its output,
 * in the checked formats: Text, PDF, HTML (Bug 320). File >
 * Validate checks the saved file against the v3 schema
 * inside the app (goal #2); opening and saving check it too.
 * Parts of a file the editor does not edit yet are kept when the
 * file is opened and written back on save (goal #3). The File
 * menu remembers the last few drafts opened (Bug 319). Section
 * bodies and the abstract edit in a two-tab text editor (Bug
 * 322): Text for rich text with tags, XML for the raw XML.
 */

#ifndef DOCEDITOR_MAINWINDOW_H
#define DOCEDITOR_MAINWINDOW_H

#include <QMainWindow>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <memory>
#include <functional>

#include <libxml/tree.h>

#include "BibCache.h"
#include "DocModel.h"
#include "DocValidator.h"
#include "SpellChecker.h"
#include "TextEditor.h"

class QAction;
class QCheckBox;
class QComboBox;
class QDialog;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class UpdateChecker;

/**
 * @brief The main window: outline left, details right.
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    /**
     * @brief Creates the main window with an empty document.
     * @param Parent The parent widget, or nullptr.
     */
    explicit MainWindow(QWidget* Parent = nullptr);

    /**
     * @brief Shows the given document, to be saved at the given path.
     * @param Document The document to show.
     * @param FilePath The file path the document saves to.
     */
    void SetDocument(const DocDocument& Document, const QString& FilePath);

    /**
     * @brief Opens a draft XML file into the window.
     * @param Path The file to open.
     */
    void OpenDraftFile(const QString& Path);

    /**
     * @brief Returns the files opened most recently, newest first.
     * @return The remembered file paths, newest first.
     */
    static QStringList RecentFiles();

    /**
     * @brief Remembers a file as the most recently opened one.
     * @param Path The file path to remember.
     */
    static void AddRecentFile(const QString& Path);

    /**
     * @brief True when the family has the style variations the
     *        application needs: bold, italic, and bold-italic
     *        (Bug 451, Doug 2026-12-05).
     *
     * The application uses bold and italic in the UI and in the
     * text pane (strong, emphasis, headings), including bold
     * with italic together, so a family without those variants
     * would break the display. A style counts as the family's
     * italic variation when QFontDatabase calls it italic or
     * when its name is oblique: Qt answers italic() false for
     * an oblique face, yet renders italic requests with it.
     * @param Family The font family name to check.
     * @return True when the family offers bold, italic, and
     *         bold-italic faces.
     */
    static bool FontFamilyHasRequiredStyles(const QString& Family);

protected:
    /**
     * @brief Prompts to save when the document was modified.
     * @param Event The close event.
     */
    void closeEvent(QCloseEvent* Event) override;

private slots:
    /**
     * @brief Shows the details pane for the newly selected outline item.
     */
    void OnOutlineSelectionChanged();

    /**
     * @brief Shows the subsection menu for a right-clicked outline
     *        section (Bug 446). The menu appears only on section
     *        items; the clicked section is selected first.
     * @param Pos The click position, in outline viewport
     *        coordinates.
     */
    void OnOutlineContextMenu(const QPoint& Pos);

    /**
     * @brief Adds a section after the selected section (or at the
     *        end of the middle matter when no section is selected).
     */
    void OnAddSection();

    /**
     * @brief Adds sections pasted into the section body's XML
     *        tab as subsections of the current section (Bug 520).
     *
     * The sections are borrowed (the editor frees its copies
     * after this returns), so each is deep-copied into the
     * document first. A pasted anchor that already exists in
     * the document is made unique, and cross-references inside
     * the pasted section that point at it are updated to the
     * new anchor, so the file stays valid.
     * @param Sections The pasted <section> nodes; borrowed.
     */
    void OnSubsectionsPasted(const QVector<xmlNodePtr>& Sections);

    /**
     * @brief Inserts a section before the selected section.
     */
    void OnInsertSection();

    /**
     * @brief Removes the selected section, after confirming.
     */
    void OnRemoveSection();

    /**
     * @brief Moves the selected section up among its siblings.
     */
    void OnMoveSectionUp();

    /**
     * @brief Moves the selected section down among its siblings.
     */
    void OnMoveSectionDown();

    /**
     * @brief Adds a subsection as the last child of the selected
     *        section (Bug 446).
     */
    void OnAddSubsection();

    /**
     * @brief Inserts a subsection as the first child of the
     *        selected section (Bug 446).
     */
    void OnInsertSubsection();

    /**
     * @brief Promotes the selected section to the sibling right
     *        after its parent (Bug 446). A top-level section
     *        does not promote.
     */
    void OnPromoteSubsection();

    /**
     * @brief Demotes the selected section to the last child of
     *        its previous sibling (Bug 446). The first section
     *        in a list, and a top-level required section, do
     *        not demote.
     */
    void OnDemoteSubsection();

    /**
     * @brief Adds an author, asking for the full name first.
     */
    void OnAddAuthor();

    /**
     * @brief Removes the shown author, after confirming. The last
     *        author cannot be removed: a draft needs at least one.
     *        A reference author can always be removed.
     */
    void OnRemoveAuthor();

    /**
     * @brief Adds a reference list, asking for its name first.
     */
    void OnAddReferenceGroup();

    /**
     * @brief Adds a nested reference list under the shown list,
     *        asking for its name first.
     */
    void OnAddNestedReferenceGroup();

    /**
     * @brief Removes the shown reference list and its entries,
     *        after confirming.
     */
    void OnRemoveReferenceGroup();

    /**
     * @brief Moves the shown reference list up among the lists.
     */
    void OnMoveReferenceGroupUp();

    /**
     * @brief Moves the shown reference list down among the lists.
     */
    void OnMoveReferenceGroupDown();

    /**
     * @brief Opens the inline editor for the shown reference
     *        list name.
     *
     * The list's <name> holds formatted text; the form shows
     * the plain text and the pop-up edits the runs.
     */
    void OnEditReferenceGroupName();

    /**
     * @brief Adds a display name for a reference, asking for the
     *        reference and the name to show first (Bug 405).
     */
    void OnAddDisplayReference();

    /**
     * @brief Removes the selected display name (Bug 405).
     */
    void OnRemoveDisplayReference();

    /**
     * @brief Writes the edited display names into the document
     *        (Bug 405).
     */
    void OnDisplayReferenceChanged();

    /**
     * @brief Adds a reference entry to the shown list, asking for
     *        its anchor first.
     */
    void OnAddReferenceEntry();

    /**
     * @brief Adds a reference group to the shown list, asking for
     *        its anchor first, then for its first entry's anchor.
     *        A group always holds at least one entry.
     */
    void OnAddReferenceGroupEntry();

    /**
     * @brief Adds a reference entry to the shown reference group,
     *        asking for its anchor first.
     */
    void OnAddEntryToReferenceGroup();

    /**
     * @brief Carries out a References-menu request from a text editor.
     *
     * A new reference makes the entry in the named list (an
     * xi:include for an RFC or draft number, a placeholder entry
     * otherwise) and cites it; an internal reference gives the
     * picked target an anchor when it has none, then cites it; an
     * internal section reference does the same, then asks which
     * form the cross-reference takes; a cite-by-anchor request
     * goes through HandleCiteExternalByAnchor. The editor that
     * asked gets the cross-reference marker.
     * @param Editor The text editor that asked, borrowed.
     * @param Action NewReferenceAction, InternalReferenceAction,
     *        InternalSectionXrefAction, or CiteExternalByAnchorAction.
     * @param Target The internal target element, for the internal actions.
     * @param Anchor The reference anchor, for NewReferenceAction and
     *        CiteExternalByAnchorAction.
     * @param ListName The nested list name, for NewReferenceAction.
     */
    void HandleMakeReference(TextEditor* Editor, int Action,
                             xmlNodePtr Target, const QString& Anchor,
                             const QString& ListName);

    /**
     * @brief Gives a target its anchor when it has none, and returns it.
     *
     * An anchor already on the target is returned as it stands.
     * Otherwise one is derived from the target's title (a
     * section's title, or a figure or table's name), made unique
     * in the document with a numeric suffix when the derived
     * form is taken, and stored on the target. The document is
     * marked modified when an anchor is stored.
     * @param Target The target element, borrowed.
     * @return The anchor now on the target.
     */
    QString EnsureTargetAnchor(xmlNodePtr Target);

    /**
     * @brief Adds a reference entry to a list, from the Reference menu.
     *
     * Asks for the anchor first (an entry with no anchor cannot
     * save), refuses an anchor another entry or included
     * reference already provides, creates the entry, and shows
     * it in the outline so the entry form opens for it. A list
     * holding nested lists takes no entries. Cancelling leaves
     * the document untouched.
     * @param Group The reference list, borrowed.
     * @param GroupPath The list's dotted path, for the outline selection.
     * @return The new entry's anchor, or empty when nothing was added.
     */
    QString AddReferenceEntryToGroup(xmlNodePtr Group,
                                     const QString& GroupPath);

    /**
     * @brief Carries out an add-reference request from a text editor.
     *
     * The Reference menu's "Add new reference..." row: asks
     * which list the entry goes in, adds it there through
     * AddReferenceEntryToGroup (which opens the entry form for
     * it), and hands the new anchor back through AnchorOut so
     * the editor can cite it. Cancelling leaves AnchorOut empty
     * and the document untouched.
     * @param AnchorOut Set to the new entry's anchor, or left empty.
     */
    void HandleAddReferenceRequested(QString* AnchorOut);

    /**
     * @brief Reloads an editor from the model, keeping the cursor.
     * @param Editor The text editor to reload, borrowed.
     */
    void ReloadEditorFromModel(TextEditor* Editor);

    /**
     * @brief The text editor on the shown details page, if any (Bug 449).
     *
     * The section page shows the section body editor, the
     * abstract page the abstract editor, the boilerplate page
     * the boilerplate editor, and the document settings page
     * the settings note editor. Any other page shows no text
     * editor.
     * @return The visible text editor, or nullptr.
     */
    TextEditor* VisibleTextEditor() const;

    /**
     * @brief Finishes adding a new RFC reference, once its file is fetched.
     *
     * The fetch runs first so the anchors the file provides are
     * known: when one is already provided (a group in the document
     * carries it inside itself, BCP14 providing RFC2119), the
     * existing reference is cited instead of adding a second copy.
     * @param Editor The text editor that asked, borrowed.
     * @param Group The list the include goes in, borrowed.
     * @param Wanted The reference anchor.
     * @param Href The bibliography address of the include.
     * @param Form Which form the cross-reference takes.
     * @param Section The section number, for a section form.
     * @param SelectionStart The start of the highlighted range, or -1.
     * @param SelectionEnd The end of the highlighted range, or -1.
     * @param CursorPosition The cursor position when the reference
     *        was asked for; the citation lands there.
     */
    void FinishNewReference(TextEditor* Editor, xmlNodePtr Group,
                            const QString& Wanted, const QString& Href,
                            TextEditor::XrefForm Form,
                            const QString& Section,
                            int SelectionStart, int SelectionEnd,
                            int CursorPosition);

    /**
     * @brief Cites an external reference named by its anchor (Bug 428).
     *
     * The Reference menu's "Cite a reference by anchor..." action:
     * an anchor the document already provides is cited directly,
     * with no lookup; a missing RFC or Internet-Draft anchor starts
     * the external lookup (StartExternalReferenceLookup); an anchor
     * that is neither is offered a placeholder entry instead.
     * The cross-reference form is asked up front, so the same form
     * is used whether the reference is already there, looked up,
     * or a placeholder.
     * @param Editor The text editor that asked, borrowed.
     * @param Anchor The reference anchor, as typed.
     * @param SelectionStart The start of the highlighted range, or -1.
     * @param SelectionEnd The end of the highlighted range, or -1.
     * @param CursorPosition The cursor position when the reference
     *        was asked for; the citation lands there.
     */
    void HandleCiteExternalByAnchor(TextEditor* Editor,
                                    const QString& Anchor,
                                    int SelectionStart, int SelectionEnd,
                                    int CursorPosition);

    /**
     * @brief Fetches a missing external reference, then finishes it (Bug 428).
     *
     * Starts the bibliography fetch for Href (EnsureCached) and
     * finishes on FetchFinished through
     * FinishExternalReferenceLookup. The fetch runs first so the
     * entry's title is known before anything is added.
     * @param Editor The text editor that asked, borrowed.
     * @param CanonicalAnchor The anchor the fetched file carries
     *        (RFC2119, or I-D.ietf-foo for a draft).
     * @param Href The bibliography address to fetch.
     * @param Form Which form the cross-reference takes.
     * @param Section The section number, for a section form.
     * @param SelectionStart The start of the highlighted range, or -1.
     * @param SelectionEnd The end of the highlighted range, or -1.
     * @param CursorPosition The cursor position when the lookup was
     *        invoked; the citation lands there.
     */
    void StartExternalReferenceLookup(TextEditor* Editor,
                                      const QString& CanonicalAnchor,
                                      const QString& Href,
                                      TextEditor::XrefForm Form,
                                      const QString& Section,
                                      int SelectionStart, int SelectionEnd,
                                      int CursorPosition);

    /**
     * @brief Finishes an external reference lookup, once its file is fetched (Bug 428).
     *
     * On a successful fetch the author confirms the entry (anchor,
     * address, fetched title, and Normative/Informative list) and
     * only then is the xi:include added and the reference cited.
     * On a failed fetch no include is added: the author is shown
     * the failure and offered a placeholder entry instead.
     * A clash (the anchor is already provided) cites the existing
     * reference instead of adding a second copy.
     * @param Editor The text editor that asked, borrowed.
     * @param CanonicalAnchor The anchor the fetched file carries.
     * @param Href The bibliography address that was fetched.
     * @param Form Which form the cross-reference takes.
     * @param Section The section number, for a section form.
     * @param SelectionStart The start of the highlighted range, or -1.
     * @param SelectionEnd The end of the highlighted range, or -1.
     * @param CursorPosition The cursor position when the lookup was
     *        invoked; the citation lands there.
     */
    void FinishExternalReferenceLookup(TextEditor* Editor,
                                       const QString& CanonicalAnchor,
                                       const QString& Href,
                                       TextEditor::XrefForm Form,
                                       const QString& Section,
                                       int SelectionStart, int SelectionEnd,
                                       int CursorPosition);

    /**
     * @brief Asks the author to confirm adding a fetched external reference (Bug 428).
     *
     * Shows the anchor, the address that was fetched, and the
     * fetched entry's title, with Normative/Informative radios
     * (Informative checked, matching the Bibliography dialog).
     * @param CanonicalAnchor The anchor the fetched file carries.
     * @param Href The bibliography address that was fetched.
     * @param Title The fetched entry's title.
     * @param ListName Set to the picked list ("Normative" or
     *        "Informative") when the author confirms.
     * @return True when the author confirmed, false on cancel.
     */
    bool ConfirmExternalReference(const QString& CanonicalAnchor,
                                  const QString& Href,
                                  const QString& Title,
                                  QString& ListName);

    /**
     * @brief Asks which reference list a placeholder entry goes in (Bug 428).
     *
     * The Normative/Informative choice, Informative first-picked
     * to match the other reference flows. Used when a lookup fails
     * or the anchor cannot be looked up, so the placeholder lands
     * in a list the author chose, never a silent default.
     * @param ListName Set to the picked list ("Normative" or
     *        "Informative").
     * @return True when the author picked a list, false on cancel.
     */
    bool PickPlaceholderList(QString& ListName);

    /**
     * @brief The anchors the document's references provide, and what provides each.
     *
     * Manual entries provide their anchor; includes provide the
     * anchors their cached file carries (a group provides its own
     * anchor and its inner anchors), or the anchor derived from
     * the file name until fetched.
     * @return Each provided anchor, with the references that provide it, in document order.
     */
    QMap<QString, QStringList> ProvidedAnchorProviders() const;

    /**
     * @brief The first anchor in NewAnchors the document already provides.
     * @param NewAnchors The anchors a new reference would provide.
     * @param Clash Set to the clashing anchor, or empty.
     * @param Provider Set to the reference that already provides it, or empty.
     * @return True when one of the new anchors is already provided.
     */
    bool FindProvidedAnchorClash(const QStringList& NewAnchors,
                                 QString& Clash, QString& Provider);

    /**
     * @brief The entry or include that provides this anchor, or nullptr.
     *
     * The node the clash paths move into the list the author
     * chose: a manual reference entry whose anchor matches,
     * or an include whose cached file provides the anchor
     * (a group include provides its own anchor and its inner
     * anchors, so the group itself is what moves).
     * @param Anchor The anchor to find a provider for.
     * @return The providing entry or include, or nullptr.
     */
    xmlNodePtr FindAnchorProviderNode(const QString& Anchor) const;

    /**
     * @brief The nested reference list with this name, creating it when missing.
     *
     * The named list under the outer "References" list, creating
     * the back matter, the outer list, and both nested lists when
     * the file has none. A file whose "References" list is flat
     * (entries, no nested lists) returns that list itself: the
     * normative/informative split does not exist there.
     * @param ListName The nested list name.
     * @return The list node, borrowed, or nullptr when there is no document.
     */
    xmlNodePtr EnsureReferenceList(const QString& ListName);

    /**
     * @brief Removes the shown reference entry, after confirming.
     */
    void OnRemoveReferenceEntry();

    /**
     * @brief Removes the selected included reference, after confirming.
     */
    void OnRemoveReferenceInclude();

    /**
     * @brief Moves the shown reference entry up among its list's entries.
     */
    void OnMoveReferenceEntryUp();

    /**
     * @brief Moves the shown reference entry down among its list's entries.
     */
    void OnMoveReferenceEntryDown();

    /**
     * @brief Moves the selected included reference up among its list's included references.
     */
    void OnMoveReferenceIncludeUp();

    /**
     * @brief Moves the selected included reference down among its list's included references.
     */
    void OnMoveReferenceIncludeDown();

    /**
     * @brief Removes the shown reference group and its entries,
     *        after confirming. A cited group is refused.
     */
    void OnRemoveReferenceGroupEntry();

    /**
     * @brief Moves the shown reference group up among its list's entries.
     */
    void OnMoveReferenceGroupEntryUp();

    /**
     * @brief Moves the shown reference group down among its list's entries.
     */
    void OnMoveReferenceGroupEntryDown();

    /**
     * @brief Writes the edited reference group fields into the document.
     *
     * The anchor is not written here: it is committed by
     * OnReferenceGroupAnchorEdited on editingFinished (Bug 623),
     * so a longer anchor is never refused mid-typing.
     */
    void OnReferenceGroupEntryEdited();

    /**
     * @brief Commits the reference group anchor when editing finishes (Bug 623).
     *
     * The anchor is not written by OnReferenceGroupEntryEdited: checking
     * it on every keystroke refused a longer anchor mid-typing
     * whenever its exact prefix was an existing anchor, and this
     * path had no duplicate check at all before Bug 623.
     */
    void OnReferenceGroupAnchorEdited();

    /**
     * @brief Fills the reference group form with the shown group.
     */
    void FillReferenceGroupEntryForm();

    /**
     * @brief Writes the edited reference entry fields into the document.
     *
     * The annotation and refcontent are not written here: they
     * hold formatted text and are edited in the inline pop-up.
     */
    void OnReferenceEntryEdited();

    /**
     * @brief Commits the reference anchor when editing finishes (Bug 622).
     *
     * The anchor is not written by OnReferenceEntryEdited: checking
     * it on every keystroke refused a longer anchor mid-typing
     * whenever its exact prefix was an existing anchor.
     */
    void OnReferenceAnchorEdited();

    /**
     * @brief Opens the inline editor for the shown entry's
     *        annotation, creating the element when missing.
     */
    void OnEditReferenceAnnotation();

    /**
     * @brief Opens the inline editor for the shown entry's
     *        refcontent, creating the element when missing.
     */
    void OnEditReferenceRefContent();

    /**
     * @brief Writes the reference entry's stream choice into the document.
     */
    void OnReferenceStreamChanged();

    /**
     * @brief Moves the shown reference entry to the picked list.
     */
    void OnReferenceMoveToGroupChanged();

    /**
     * @brief Moves the shown reference entry to the picked section.
     */
    void OnReferenceSectionChanged();

    /**
     * @brief Moves the picked included reference to the picked section.
     */
    void OnReferenceIncludeSectionChanged();

    /**
     * @brief Moves a reference entry or an included reference into
     *        the Normative or Informative nested list under its
     *        current outer list, creating that list when needed.
     * @param Item The entry or include node to move (borrowed).
     * @param Normative True for the Normative section, false for
     *        the Informative section.
     */
    void MoveReferenceToSection(xmlNodePtr Item, bool Normative);

    /**
     * @brief Adds a series info row to the shown reference entry.
     */
    void OnAddSeriesInfo();

    /**
     * @brief Removes the selected series info row from the shown entry.
     */
    void OnRemoveSeriesInfo();

    /**
     * @brief Writes the edited series info rows into the document.
     */
    void OnSeriesInfoChanged();

    /**
     * @brief Adds an author to the shown reference entry, asking
     *        for the full name first.
     */
    void OnAddReferenceAuthor();

    /**
     * @brief Removes the selected author of the shown reference
     *        entry, after confirming.
     */
    void OnRemoveReferenceAuthor();

    /**
     * @brief Shows the selected author of the shown reference
     *        entry in the author fields on the entry form.
     */
    void OnReferenceAuthorSelected();

    /**
     * @brief Writes the author fields on the reference entry form
     *        into the selected author of the shown entry.
     */
    void OnReferenceAuthorEdited();

    /**
     * @brief Writes the role choice on the reference entry form
     *        into the selected author of the shown entry.
     */
    void OnReferenceAuthorRoleChanged();

    /**
     * @brief Runs the new-draft wizard and shows the new document.
     */
    void OnNewDraft();

    /**
     * @brief Opens a draft XML file picked with the file dialog.
     */
    void OnOpenDraft();

    /**
     * @brief Opens a draft picked from the recent-files list.
     */
    void OnOpenRecentFile();

    /**
     * @brief Saves the document to its file path.
     */
    void OnSave();

    /**
     * @brief Saves the document to a picked file path.
     */
    void OnSaveAs();

    /**
     * @brief Generates an SVG version for every figure holding
     *        ASCII art, in one run (Bug 419).
     */
    void OnGenerateSvgForAllFigures();

    /**
     * @brief Marks the draft as published and locks it read-only (Bug 436).
     *
     * Asks first, then writes the published marker into the
     * document (all authors and editors, the date and time,
     * and the InternetDraftsEditor and xml2rfc versions), marks
     * the document modified, and locks the UI. The marker is
     * saved only when the draft is saved; until then Save stays
     * enabled so it can be persisted.
     */
    void OnMarkAsPublished();

    /**
     * @brief Saves if needed, then runs xml2rfc on the saved file.
     */
    void OnRunXml2rfc();

    /**
     * @brief True when a monospace font xml2rfc's PDF can use is
     *        installed (Roboto Mono, Courier New, or Courier).
     *        Bug 532.
     */
    bool HasUsableMonospaceFont() const;

    /**
     * @brief When a PDF run is about to happen and no usable
     *        monospace font is installed, offers to download and
     *        install Roboto Mono. Asked at most once per session.
     *        The run goes ahead either way. Bug 532.
     */
    void CheckMonospaceFontForPdf();

    /**
     * @brief Downloads the two Roboto Mono variable fonts from
     *        Google Fonts and installs them for the current user
     *        (no admin needed). Returns false, with the reason in
     *        Error, when the download or the install fails.
     *        Bug 532.
     */
    bool DownloadAndInstallRobotoMono(QString* Error);

    /**
     * @brief Saves if needed, then validates the saved file and
     *        shows the result.
     */
    void OnValidate();

    /**
     * @brief Shows the Preferences dialog: the application
     *        settings (the xml2rfc program path, the author
     *        information, and the application font).
     *        Bug 451.
     */
    void OnPreferences();

    /**
     * @brief Shows the Bibliography dialog: the cache folder and entries.
     */
    void OnBibliography();

    /**
     * @brief Shows the comments and processing instructions
     *        on the Settings page, with one tab for each.
     *
     * Bugs 564/566 follow-up: the dialog is gone; the same
     * two-tab Add/Edit/Remove UI lives in a section of the
     * Settings page, over the same CommentItems data.
     */
    void OnSettingsCommentAdd();

    /**
     * @brief Edits the selected comment on the Settings page.
     *
     * Bugs 564/566 follow-up.
     */
    void OnSettingsCommentEdit();

    /**
     * @brief Removes the selected comment on the Settings page,
     *        after confirming when it holds text.
     *
     * Bugs 564/566 follow-up.
     */
    void OnSettingsCommentRemove();

    /**
     * @brief Adds a processing instruction on the Settings page,
     *        in the place the place box names.
     *
     * Bugs 564/566 follow-up.
     */
    void OnSettingsPiAdd();

    /**
     * @brief Edits the selected processing instruction on the
     *        Settings page.
     *
     * Bugs 564/566 follow-up.
     */
    void OnSettingsPiEdit();

    /**
     * @brief Removes the selected processing instruction on the
     *        Settings page, after confirming.
     *
     * Bugs 564/566 follow-up.
     */
    void OnSettingsPiRemove();

    /**
     * @brief Asks for an RFC number and opens the published RFC
     *        in the system viewer, in a format that exists for it.
     */
    void OnViewPublishedRfc();

    /**
     * @brief Asks for an Internet-Draft title and version and opens
     *        the published draft in the system viewer.
     */
    void OnViewPublishedId();

    /**
     * @brief Asks for a draft name and two versions and shows the
     *        differences between them.
     */
    void OnViewPublishedIdDiff();

    /**
     * @brief Shows what the text editor's special characters mean.
     */
    void OnLegend();

    /**
     * @brief Shows the xml2rfc language, described by topic.
     */
    void OnXml2rfcLegend();

    /**
     * @brief Shows information about this editor, including the
     *        copyright and license.
     */
    void OnAbout();

    /**
     * @brief Shows the Find bar on the section page (Bug 592).
     *
     * From another page the section at _SectionPath is shown
     * first, or the first section in the outline when none is
     * set; when that switch is refused the bar stays hidden.
     */
    void OnFind();

    /**
     * @brief Finds the next match for the Find bar's text (Bug 592).
     */
    void OnFindNext();

    /**
     * @brief Finds the previous match for the Find bar's text (Bug 592).
     */
    void OnFindPrevious();

    /**
     * @brief Runs the Find bar's Return key: Next, or Previous
     *        with Shift held (Bug 592).
     */
    void OnFindReturnPressed();

    /**
     * @brief Enables the Find buttons when the search box holds
     *        text, and clears a stale status message (Bug 592).
     * @param Text The search box text.
     */
    void OnFindTextChanged(const QString& Text);

    /**
     * @brief Clears the status when the Entire document box
     *        changes (Bug 592).
     *
     * Toggling restarts the search from the current cursor
     * position, and every search already starts there, so
     * nothing moves; the old status no longer describes the
     * next search, so it goes.
     * @param Checked True when the whole document is searched.
     */
    void OnFindEntireToggled(bool Checked);

    /**
     * @brief Hides the Find bar and returns focus to the section
     *        body (Bug 592).
     */
    void OnFindClose();

    /**
     * @brief Opens the GitHub issues page in the default browser.
     */
    void OnFeedback();

    /**
     * @brief Checks GitHub for a newer release at once (Help >
     *        Check for Updates). A manual check always asks
     *        GitHub, whatever the startup timing rule says.
     */
    void OnCheckForUpdates();

    /**
     * @brief Remembers the checked output formats when one changes.
     */
    void OnFormatChoiceChanged();

    /**
     * @brief Opens the .txt output in Notepad.
     */
    void OnViewText();

    /**
     * @brief Opens the .pdf output in the default PDF viewer.
     */
    void OnViewPdf();

    /**
     * @brief Opens the .html output in the default browser.
     */
    void OnViewHtml();

    /**
     * @brief Appends xml2rfc's standard output to the run log.
     */
    void OnRunOutput();

    /**
     * @brief Appends xml2rfc's standard error to the run log.
     */
    void OnRunErrorOutput();

    /**
     * @brief Reports xml2rfc's finish in the run log.
     */
    void OnRunFinished(int ExitCode, QProcess::ExitStatus ExitStatus);

    /**
     * @brief Reports a failure to start xml2rfc in the run log.
     */
    void OnRunFailed(QProcess::ProcessError Error);

    /**
     * @brief Starts the next xml2rfc run in the queue, or finishes the set.
     *
     * xml2rfc runs once per selected format (Bug 419, Doug
     * 2026-12-04). Each call takes the next format from
     * _RunQueue, logs its own "Running: ..." line, and starts
     * it; when the queue is empty it re-enables the Close
     * button, refreshes the View buttons, and reports the
     * set's overall result in the status bar.
     */
    void StartNextRun();

    /**
     * @brief Writes the edited title into the document.
     */
    void OnSettingsTitleEdited(const QString& Text);

    /**
     * @brief Writes the edited title details (abbreviated and
     *        ASCII forms) into the document.
     */
    void OnSettingsTitleDetailsEdited();

    /**
     * @brief Writes the edited area, workgroup, and keyword
     *        lists into the document.
     */
    void OnSettingsListsEdited();

    /**
     * @brief Adds a series info row to the document front.
     */
    void OnAddDocumentSeriesInfo();

    /**
     * @brief Removes the selected series info row from the
     *        document front.
     */
    void OnRemoveDocumentSeriesInfo();

    /**
     * @brief Writes the edited document series info rows into
     *        the document.
     */
    void OnDocumentSeriesChanged();

    /**
     * @brief Adds a link row to the document.
     */
    void OnAddDocumentLink();

    /**
     * @brief Removes the selected link row from the document.
     */
    void OnRemoveDocumentLink();

    /**
     * @brief Writes the edited document link rows into the
     *        document.
     */
    void OnDocumentLinksChanged();

    /**
     * @brief Opens the inline editor for the note's name.
     *
     * The note's <name> holds formatted text; the form shows
     * the plain text and the pop-up edits the runs.
     */
    void OnEditSettingsNoteName();

    /**
     * @brief Writes the note's xml:base attribute into the
     *        document; empty removes it.
     */
    void OnSettingsNoteXmlBaseEdited();

    /**
     * @brief Writes the note's xml:lang attribute into the
     *        document; empty removes it.
     */
    void OnSettingsNoteXmlLangEdited();

    /**
     * @brief Writes the note's remove-before-publishing choice
     *        into the document.
     */
    void OnSettingsNoteRemoveChanged();

    /**
     * @brief Writes the edited note body into the document.
     */
    void OnSettingsNoteEdited();

    /**
     * @brief Adds a note to the document front.
     */
    void OnAddNote();

    /**
     * @brief Removes the shown note, after confirming.
     */
    void OnRemoveNote();

    /**
     * @brief Adds a <boilerplate> element to the document
     *        front, with one empty section, after confirming.
     *
     * Bug 565: the schema requires at least one section, so
     * the element is created with one.
     */
    void OnAddBoilerplate();

    /**
     * @brief Removes the <boilerplate> element, after
     *        confirming, and clears its outline items.
     *
     * Bug 565.
     */
    void OnRemoveBoilerplate();

    /**
     * @brief Shows the selected boilerplate section's body in
     *        the Boilerplate page editor.
     */
    void OnBoilerplateSectionSelected();

    /**
     * @brief Writes the edited boilerplate section body into
     *        the document.
     */
    void OnBoilerplateBodyEdited();

    /**
     * @brief Opens the inline editor for the selected
     *        boilerplate section's title.
     */
    void OnEditBoilerplateTitle();

    /**
     * @brief Applies the Boilerplate page anchor field through
     *        the anchor owner check.
     */
    void OnBoilerplateAnchorEdited();

    /**
     * @brief Writes the selected boilerplate section's
     *        numbered attribute: checked is the schema
     *        default, so the attribute is removed; unchecked
     *        writes numbered="false".
     *
     * Item 8: the section-attribute controls on the
     * Boilerplate page, mirroring the section details page.
     */
    void OnBoilerplateNumberedChanged();

    /**
     * @brief Writes the selected boilerplate section's toc
     *        attribute: Default is the schema default, so the
     *        attribute is removed; Include writes
     *        toc="include" and Exclude writes toc="exclude".
     */
    void OnBoilerplateTocChanged();

    /**
     * @brief Writes the selected boilerplate section's
     *        removeInRFC attribute: a checked box writes
     *        removeInRFC="true"; an unchecked box removes the
     *        attribute (schema default).
     */
    void OnBoilerplateRemoveInRFCChanged();

    /**
     * @brief Writes the selected boilerplate section's
     *        xml:base attribute; an empty field removes it.
     */
    void OnBoilerplateXmlBaseEdited();

    /**
     * @brief Writes the selected boilerplate section's
     *        xml:lang attribute; an empty field removes it.
     */
    void OnBoilerplateXmlLangEdited();

    /**
     * @brief Adds a section to the boilerplate, after the
     *        selected one.
     */
    void OnAddBoilerplateSection();

    /**
     * @brief Removes the selected boilerplate section, after
     *        confirming; removing the last one removes the
     *        whole boilerplate.
     */
    void OnRemoveBoilerplateSection();

    /**
     * @brief Writes the edited draft name into the document.
     *
     * A blank name is refused: the draft name is required
     * for the output file names, so the old name is kept.
     */
    void OnDocumentNameEdited();

    /**
     * @brief Writes the edited document language into the
     *        <rfc> element's xml:lang; empty removes it.
     */
    void OnDocumentLangEdited();

    /**
     * @brief Writes the document consensus checkbox into the
     *        <rfc> element.
     *
     * Bug 563: an unchecked box on a Standards Track draft
     * writes an explicit consensus="false", so the save
     * defaults do not put "true" back; otherwise an
     * unchecked box removes the attribute.
     */
    void OnDocumentConsensusChanged();

    /**
     * @brief Writes the edited abstract into the document.
     */
    void OnAbstractEdited();

    /**
     * @brief Applies the Abstract page anchor field through
     *        the anchor owner check.
     */
    void OnAbstractAnchorEdited();

    /**
     * @brief Writes the abstract's xml:base attribute into
     *        the document; empty removes it.
     */
    void OnAbstractXmlBaseEdited();

    /**
     * @brief Writes the abstract's xml:lang attribute into
     *        the document; empty removes it.
     */
    void OnAbstractXmlLangEdited();

    /**
     * @brief Writes the edited author fields into the document.
     */
    void OnAuthorEdited();

    /**
     * @brief Writes the author role radio box into the document.
     */
    void OnAuthorRoleChanged();

    /**
     * @brief Switches the shown author's postal address between
     *        structured parts and free-form lines, asking first
     *        when the switch would discard the lines.
     */
    void OnPostalModeChanged();

    /**
     * @brief Opens the inline editor for the shown section title.
     *
     * The section's <name> holds formatted text; the form shows
     * the plain text and the pop-up edits the runs. Accepting
     * refreshes the outline text and the derived anchor, as a
     * typed title did.
     */
    void OnEditSectionTitle();

    /**
     * @brief Writes the edited section anchor into the document.
     *
     * Renaming an anchor moves every cross-reference to the
     * new anchor and refuses a duplicate; clearing it is
     * refused while the anchor is cited.
     */
    void OnSectionAnchorEdited();

    /**
     * @brief Writes the shown section's numbered attribute.
     *
     * Bug 562: a checked box is the schema default, so the
     * attribute is removed; an unchecked box writes
     * numbered="false".
     */
    void OnSectionNumberedChanged();

    /**
     * @brief Writes the shown section's toc attribute.
     *
     * Bug 562: Default is the schema default, so the attribute
     * is removed; Include writes toc="include" and Exclude
     * writes toc="exclude".
     */
    void OnSectionTocChanged();

    /**
     * @brief Writes the shown section's removeInRFC attribute.
     *
     * Bug 562: a checked box writes removeInRFC="true"; an
     * unchecked box removes the attribute (schema default).
     */
    void OnSectionRemoveInRFCChanged();

    /**
     * @brief Writes the shown section's xml:base attribute.
     *
     * Bug 363: the trimmed field text is written; an empty
     * field removes the attribute.
     */
    void OnSectionXmlBaseEdited();

    /**
     * @brief Writes the shown section's xml:lang attribute.
     *
     * Bug 363: the trimmed field text is written; an empty
     * field removes the attribute.
     */
    void OnSectionXmlLangEdited();

    /**
     * @brief Writes the edited section body into the document.
     */
    void OnSectionBodyEdited();

    /**
     * @brief Shows a message from a text editor on the status bar.
     * @param Message The message to show.
     */
    void OnStatusMessageRequested(const QString& Message);

    /**
     * @brief Follows a reference the user Ctrl+clicked (Bug 529).
     *
     * An internal reference (xref, relref) navigates the editor
     * to the element carrying its anchor. An external link
     * (eref) asks before opening its URL in the browser.
     * @param LinkName The link tag: "xref", "relref", or "eref".
     * @param Target The anchor for an internal reference, or the
     *        URL for an external link.
     */
    void OnLinkActivated(const QString& LinkName, const QString& Target);

private:
    /**
     * @brief The kinds of outline item, stored in Qt::UserRole.
     *
     * KindReferenceGroup is a <references> list. A <referencegroup>
     * element is a different thing — a group of references inside
     * a list — and has its own kind, KindReferenceGroupEntry.
     */
    enum OutlineKind {
        KindFront,
        KindAuthors,
        KindAuthor,
        KindAbstract,
        KindDate,
        KindBoilerplate,
        KindMiddle,
        KindSection,
        KindBack,
        KindReferences,
        KindReferenceGroup,
        KindReferenceEntry,
        KindReferenceGroupEntry,
        KindReferenceAuthor,
        KindReferenceInclude,
        KindDocumentSettings
    };

    /**
     * @brief Rebuilds the outline from the document, keeping the
     *        selection where the selected part still exists.
     */
    void RebuildOutline();

    /**
     * @brief Refreshes the document consensus checkbox from
     *        the <rfc> element.
     *
     * Bug 563: the box shows the effective value — the
     * explicit consensus attribute when one is present,
     * otherwise true for a Standards Track draft (category
     * "std") and false otherwise.
     */
    void RefreshDocumentConsensusCheck();

    /**
     * @brief Finishes changing an anchor from a gear menu or the
     *        section anchor field.
     *
     * A delete is refused when the anchor is cited: the
     * cross-references would dangle. A rename moves every
     * cross-reference to the new anchor, and the asking editor
     * is reloaded from the model so its markers match. A new
     * anchor must not collide with one already in use. This is
     * a plain method, not a slot: moc cannot parse a
     * std::function parameter, so it must not appear in the
     * slots section.
     * @param Editor The text editor that asked, borrowed.
     * @param OldAnchor The anchor now on the element, empty when none.
     * @param NewAnchor The anchor the user entered, empty to clear it.
     * @param SetAnchor Writes the anchor (or clears it when the
     *        value is empty) onto the element.
     * @return False when the change was refused (a cited anchor
     *         cannot be deleted, or the new anchor is in use);
     *         true when it was applied, or nothing changed.
     */
    bool HandleAnchorChange(TextEditor* Editor, const QString& OldAnchor,
                            const QString& NewAnchor,
                            const std::function<void(const QString&)>& SetAnchor);

    /**
     * @brief Applies pending XML edits on the section, abstract,
     *        and settings-note editors (Bug 520).
     *
     * Called before a save and before switching outline items,
     * so an XML paste is not lost. Each editor's ApplyXmlEdits
     * shows its own error on a parse failure.
     * @return False when an editor refused to apply (parse error).
     */
    bool ApplyPendingXmlEdits();

    /**
     * @brief Rebuilds the recent-files entries in the File menu
     *        from the remembered list, dropping files that are
     *        no longer there.
     */
    void RebuildRecentMenu();

    /**
     * @brief Adds one section, with its children, to the outline.
     * @param Parent The outline item to add under.
     * @param Section The section node to add (borrowed).
     * @param Path The section's path (dot-separated indices).
     */
    void AddSectionItem(QTreeWidgetItem* Parent, xmlNodePtr Section,
                        const QString& Path);

    /**
     * @brief Adds one reference list, with its nested lists, entries,
     *        and their authors, to the outline.
     * @param Parent The outline item to add under.
     * @param Group The <references> node to add (borrowed).
     * @param Path The list's path (dot-separated indices).
     */
    void AddReferenceGroupItem(QTreeWidgetItem* Parent, xmlNodePtr Group,
                               const QString& Path);

    /**
     * @brief Shows the details pane for one outline item.
     * @param Item The outline item, or nullptr for the empty pane.
     */
    void ShowDetailsFor(QTreeWidgetItem* Item);

    /**
     * @brief Selects the outline item for the element carrying an anchor (Bug 529).
     *
     * Ctrl+click on an internal reference navigates here: a
     * section anchor selects its section, a reference entry
     * anchor selects that entry, and anything else selects
     * its containing section. An anchor no element carries
     * selects nothing.
     * @param Anchor The anchor to navigate to.
     */
    void NavigateToAnchor(const QString& Anchor);

    /**
     * @brief The outline key for the element carrying an anchor (Bug 529).
     * @param Anchor The anchor to look for.
     * @return The outline key ("section:0.1", "refentry:0.2", ...),
     *         or empty when no element carries the anchor or it
     *         has no outline item.
     */
    QString OutlineKeyForAnchor(const QString& Anchor) const;

    /**
     * @brief Fills the document settings form with the document's
     *        title settings, series info, lists, and first note.
     */
    void FillDocumentSettingsForm();

    /**
     * @brief Fills the Abstract page attribute fields (anchor,
     *        xml:base, xml:lang) from the <abstract> element.
     *
     * The fields are disabled while the document has no
     * <abstract> element.
     */
    void FillAbstractAttributes();

    /**
     * @brief Fills the Boilerplate page: the section list, the
     *        selected section's title, anchor, and body, and
     *        the Add/Remove buttons.
     *
     * A document with no boilerplate shows the empty state
     * and only Add.
     */
    void FillBoilerplateForm();

    /**
     * @brief Fills the Boilerplate page's selected section:
     *        its title, anchor, body, and preserved label.
     */
    void FillBoilerplateSection();

    /**
     * @brief The boilerplate section at an index, borrowed.
     * @param Index The section index, or -1 for none.
     * @return The section node, or nullptr.
     */
    xmlNodePtr BoilerplateSectionNode(int Index) const;

    /**
     * @brief Fills the Settings page comment and processing
     *        instruction tables from the document, and the
     *        place box (whose Boilerplate entry only shows
     *        while a boilerplate exists).
     */
    void FillSettingsCommentTables();

    /**
     * @brief The selected row's index into _CommentItems, or -1.
     * @param Table The comments table or the PIs table.
     * @return The item index, or -1 when none is selected.
     */
    int SelectedSettingsComment(QTableWidget* Table) const;

    /**
     * @brief Where a new comment or PI goes for a place and a
     *        table: the parent to append to, or the node to
     *        insert after.
     * @param Place The place box value (0 Document, 1 Front,
     *        2 Middle, 3 Back, 4 Boilerplate, 5 after the
     *        selected row).
     * @param Table The comments table or the PIs table.
     * @param Parent Receives the parent to append to.
     * @param After Receives the node to insert after.
     * @return False when the place names nothing to add to.
     */
    bool ResolveSettingsCommentPlace(int Place, QTableWidget* Table,
                                     xmlNodePtr& Parent, xmlNodePtr& After);

    /**
     * @brief Fills the author form with the shown author.
     */
    void FillAuthorForm();

    /**
     * @brief Fills the reference list form with the shown list.
     */
    void FillReferenceGroupForm();

    /**
     * @brief The anchor an xi:include carries: the cached file's
     *        own anchor, or the anchor derived from its file name
     *        until it is fetched.
     * @param Include The <xi:include> node, borrowed.
     * @return The anchor, or empty.
     */
    QString IncludeAnchor(xmlNodePtr Include);

    /**
     * @brief The label for an xi:include: its title and anchor,
     *        with the words that cite it first.
     * @param Include The <xi:include> node, borrowed.
     * @return The label.
     */
    QString IncludeLabel(xmlNodePtr Include);

    /**
     * @brief The cited-words prefix for a reference label.
     *
     * The distinct words that cite the anchor, up to three, plus
     * " - "; empty when nothing cites the anchor.
     * @param Anchor The anchor the xrefs point at.
     * @return The prefix, or empty.
     */
    QString CitedLabelPrefix(const QString& Anchor);

    /**
     * @brief True when no cross-reference cites the anchor.
     *
     * When the anchor is still cited, warns the author how many
     * citations stand and returns false: a cited reference must
     * not be removed while the citations stand.
     * @param Anchor The anchor to check.
     * @return True when nothing cites the anchor.
     */
    bool ReferenceAnchorUnused(const QString& Anchor);

    /**
     * @brief Fills the reference entry form with the shown entry.
     */
    void FillReferenceEntryForm();

    /**
     * @brief Fills the author fields on the reference entry form
     *        with the selected author of the shown entry.
     */
    void FillReferenceAuthorFields();

    /**
     * @brief Returns the selected author of the shown reference
     *        entry.
     * @return The author node (borrowed), or nullptr when none is
     *         selected.
     */
    xmlNodePtr ShownReferenceAuthor();

    /**
     * @brief Returns the author the author form shows: a draft
     *        author, or an author of a reference entry.
     * @return The author node (borrowed), or nullptr when the
     *         shown author is gone.
     */
    xmlNodePtr ShownAuthor();

    /**
     * @brief Finds the reference list at a dotted path.
     * @param Group The list path, such as "0" or "0.1".
     * @return The list node (borrowed), or nullptr when the path
     *         is bad.
     */
    xmlNodePtr FindReferenceGroup(const QString& Group);

    /**
     * @brief Finds the reference entry at a list path and entry index.
     * @param Group The list path, such as "0" or "0.1".
     * @param Entry The entry index in that list.
     * @return The entry node (borrowed), or nullptr when an index
     *         is bad.
     */
    xmlNodePtr FindReferenceEntry(const QString& Group, int Entry);

    /**
     * @brief Finds the top-level reference at a list path and shared position.
     * @param Group The list path, such as "0" or "0.1".
     * @param Position The shared position among all the list's
     *        references (Bug 617): direct entries and included
     *        references in document order.
     * @return The reference node (borrowed), or nullptr when an
     *         index is bad.
     */
    xmlNodePtr FindReferenceItem(const QString& Group, int Position);

    /**
     * @brief Finds the reference group at a list path and group index.
     * @param Group The list path, such as "0" or "0.1".
     * @param GroupIndex The index of the <referencegroup> in that list.
     * @return The group node (borrowed), or nullptr when an index
     *         is bad.
     */
    xmlNodePtr FindReferenceGroupEntry(const QString& Group, int GroupIndex);

    /**
     * @brief Finds the reference entry in a group, at a list path,
     *        group index, and entry index.
     * @param Group The list path, such as "0" or "0.1".
     * @param GroupIndex The index of the <referencegroup> in that list.
     * @param Entry The entry index in that group.
     * @return The entry node (borrowed), or nullptr when an index
     *         is bad.
     */
    xmlNodePtr FindReferenceEntryInGroup(const QString& Group, int GroupIndex,
                                         int Entry);

    /**
     * @brief Returns the reference entry the entry form shows.
     *
     * A plain entry in the shown list, or an entry inside the
     * shown list's reference group when _ReferenceEntryGroupIndex
     * names one.
     * @return The entry node (borrowed), or nullptr when none is shown.
     */
    xmlNodePtr ShownReferenceEntry();

    /**
     * @brief Returns the outline key of the reference entry the
     *        entry form shows, group-aware.
     * @return The key, such as "refentry:0.2" or "refentry:0.g1.2".
     */
    QString ShownReferenceEntryKey() const;

    /**
     * @brief Fills the section form with the shown section.
     */
    void FillSectionForm();

    /**
     * @brief Refreshes the section controls for one outline item:
     *        the title edit, the required-section note, and the
     *        Insert, Remove, Up, and Down enablement (Bug 422).
     *
     * A required section (a top-level section whose title is one
     * of the three required titles) cannot be renamed, removed,
     * or moved, and no free section can move across one. Add and
     * Insert stay enabled: adding a section never moves a
     * required section relative to an existing one. Called on
     * every selection change and after every title edit, so a
     * section renamed to a required title locks at once.
     * @param Item The outline item, or nullptr when none is
     *        selected.
     */
    void RefreshSectionControls(QTreeWidgetItem* Item);

    /**
     * @brief Finds the section at a dot-separated index path.
     * @param Path The path, for example "0" or "0.2".
     * @return The section node (borrowed), or nullptr when the
     *         path is bad.
     */
    xmlNodePtr FindSection(const QString& Path);

    /**
     * @brief Returns the selection key for an outline item, used to
     *        keep the selection across outline rebuilds.
     * @param Item The outline item.
     * @return The key, for example "section:0.1" or "author:0".
     */
    QString SelectionKey(QTreeWidgetItem* Item) const;

    /**
     * @brief Finds the outline item for a selection key.
     * @param Parent The item to search under.
     * @param Key The key to find.
     * @return The item, or nullptr when not found.
     */
    QTreeWidgetItem* FindItemByKey(QTreeWidgetItem* Parent, const QString& Key) const;

    /**
     * @brief What a Find step found (Bug 592).
     *
     * FindFound is a match without wrapping; FindWrapped is a
     * match reached by wrapping around the end of the section
     * or the document.
     */
    enum FindResult {
        FindNotFound,
        FindFound,
        FindWrapped
    };

    /**
     * @brief The first section item in the outline, in outline order (Bug 592).
     * @param Parent The item to search under.
     * @return The item, or nullptr when the document has no section.
     */
    QTreeWidgetItem* FindFirstSectionItem(QTreeWidgetItem* Parent) const;

    /**
     * @brief The section paths in document order: middle sections,
     *        then back sections, each depth-first (Bug 592).
     * @return The dotted paths, middle first.
     */
    QStringList FindSectionPaths() const;

    /**
     * @brief True when a section's body text holds the term (Bug 592).
     *
     * The section's model text decides, case-insensitively, so
     * sections are never loaded just to look. The current
     * section is never asked this way: its live editor text
     * is searched instead.
     * @param Path The section's dotted path.
     * @param Term The text to look for.
     * @return True when the model text contains the term.
     */
    bool FindSectionContains(const QString& Path, const QString& Term) const;

    /**
     * @brief Selects a section in the outline, loading it into
     *        the section page (Bug 592).
     *
     * The switch goes through the outline selection, so the
     * pending-edits guard runs and may refuse it on a parse
     * error, exactly as a click would.
     * @param Path The section's dotted path.
     * @return False when the section could not be selected.
     */
    bool JumpToSection(const QString& Path);

    /**
     * @brief Finds from the cursor in the shown section, without
     *        wrapping (Bug 592).
     * @param Term The text to find.
     * @param Forward True to search forward, false backward.
     * @return True when a match was found and selected.
     */
    bool FindFromCursor(const QString& Term, bool Forward);

    /**
     * @brief Where a Find step starts from in the shown section (Bug 592).
     *
     * The search starts after the selection going forward and
     * before it going backward, so a selection's far end is
     * the origin, not the cursor position alone. With no
     * selection the origin is the cursor position.
     * @param Forward True for a forward search, false backward.
     * @return The character offset the search starts from.
     */
    int FindSearchOrigin(bool Forward) const;

    /**
     * @brief Finds in the shown section, wrapping within it (Bug 592).
     * @param Term The text to find.
     * @param Forward True to search forward, false backward.
     * @return What the search found.
     */
    FindResult FindInCurrentSection(const QString& Term, bool Forward);

    /**
     * @brief Finds across all sections, wrapping across them (Bug 592).
     *
     * The shown section is searched from the cursor first; then
     * each following section in document order, by its model
     * text, loading only the first section that holds a match;
     * then the sections before it, and the start of the shown
     * section up to the cursor, for the wrap. A search that
     * finds nothing leaves the user in the section it started
     * in, with the cursor where it was.
     * @param Term The text to find.
     * @param Forward True to search forward, false backward.
     * @return What the search found.
     */
    FindResult FindInDocument(const QString& Term, bool Forward);

    /**
     * @brief Shows the Find bar, prefilling it with the current
     *        selection when there is one (Bug 592).
     */
    void ShowFindBar();

    /**
     * @brief Marks the document modified or not, updating the title.
     * @param Modified True when the document has unsaved changes.
     */
    void SetModified(bool Modified);

    /**
     * @brief Updates the window title from the draft name and the
     *        modified state.
     */
    void UpdateWindowTitle();

    /**
     * @brief Points the spell checker at the open draft's project
     *        dictionary.
     *
     * The project dictionary lives beside the draft file (same
     * name, .dic extension). With no draft file open, the
     * project list is cleared. The text panes re-check their
     * underlines afterwards, since the project words changed.
     */
    void UpdateProjectDictionary();

    /**
     * @brief Asks about unsaved changes: save, discard, or cancel.
     * @return True when the caller may go on (saved or discarded).
     */
    bool ConfirmDiscard();

    /**
     * @brief Writes the document to a file, warning about problems,
     *        about content the reader skipped, and about literal
     *        lines longer than 69 characters.
     * @param Path The file to write.
     * @return True when the file was written.
     */
    bool SaveToFile(const QString& Path);

    /**
     * @brief Writes the deprecated-items list to a text file.
     *
     * One item per line, with its element name and its line number
     * in the source file, under a short header naming the draft and
     * saying the items cannot be edited but will be preserved on
     * save, so the file is usable on its own as a work list.
     * Doug, 2026-11-29: on open, a document holding deprecated
     * items offers to save this list to a text file.
     * @param FileName The text file to write.
     * @param DraftPath The draft the list is about.
     * @param Items The deprecated-item descriptions, in document order.
     * @return True when the file was written.
     */
    bool SaveDeprecatedList(const QString& FileName, const QString& DraftPath,
                            const QStringList& Items);

    /**
     * @brief Returns the remembered xml2rfc program path.
     * @return The path, or "xml2rfc" when none is remembered.
     */
    QString Xml2rfcPath() const;

    /**
     * @brief Returns the xml2rfc version for the published marker (Bug 436).
     *
     * Runs the configured xml2rfc with --version and reads the
     * version number from its output, with a short timeout so
     * the UI never blocks indefinitely. The result is cached
     * for the session, so the lookup runs at most once. On any
     * failure (not configured, not found, timeout, unparseable
     * output) returns "unknown".
     * @return The version number, or "unknown".
     */
    QString Xml2rfcVersion();

    /**
     * @brief Locks or unlocks the UI for a published draft (Bug 436).
     *
     * Locking sets the four text editors read-only, disables
     * every editing control in the details pages and the
     * outline panel (section form controls, outline buttons,
     * author/reference/settings/boilerplate/comment controls),
     * and disables the Mark as Published and Generate SVG
     * actions. Viewing stays live: scrolling, switching
     * sections, the figure version picker, the format choices,
     * the View buttons, and Run xml2rfc. Save follows the
     * modified flag (see SetModified), so it stays enabled
     * right after marking until the marker is saved. The
     * window title carries "(published, read-only)" while
     * locked. Unlocking restores the editors and the controls;
     * the fill functions that own context-sensitive enablement
     * re-run when their page is shown, so their states come
     * back right. Call after every document load and after
     * marking, before the outline rebuild, so the rebuild's
     * fill functions compute their enablement on the locked
     * or unlocked state.
     * @param Published True when the shown draft carries the published marker.
     */
    void ApplyPublishedReadOnly(bool Published);

    /**
     * @brief True when the widget sits inside one of the four text editors (Bug 436).
     *
     * The read-only walk in ApplyPublishedReadOnly skips those
     * subtrees: TextEditor::SetReadOnly owns their internals.
     * @param Widget The widget to test.
     * @return True when the widget is a text editor or inside one.
     */
    bool IsInTextEditor(QWidget* Widget) const;

    /**
     * @brief Finds the v3 schema file next to the program.
     * @return The schema path, or empty when not found.
     */
    QString FindSchemaPath() const;

    /**
     * @brief Returns the output file for a format, beside the
     *        saved draft and sharing its base name.
     * @param Extension The output extension, without the dot.
     * @return The output path, or empty when the draft has no
     *         saved file yet.
     */
    QString OutputFilePath(const QString& Extension) const;

    /**
     * @brief Probes the checked formats' existing output files
     *        for locks before xml2rfc runs (Bug 542).
     *
     * A checked format's output file that already exists is
     * opened for append and closed at once; when the open
     * fails the file is locked or read-only. When any output
     * cannot be written, one message names the locked or
     * read-only files and the run is refused, so xml2rfc does
     * not fail at the last step. A format that is unchecked
     * and an output that does not exist yet are not probed.
     * @return True when no checked output is locked or
     *         read-only and the run may go ahead.
     */
    bool CheckOutputFilesForLocks();

    /**
     * @brief Enables each View button only when its format is
     *        checked and its output file exists.
     */
    void UpdateViewButtons();

    /**
     * @brief Opens an output file in its viewer: Notepad for
     *        text, the default browser for HTML, the default PDF
     *        viewer for PDF.
     * @param Extension The output extension, without the dot.
     */
    void ViewOutput(const QString& Extension);

    /**
     * @brief Validates a file and reports the result.
     * @param Path The file to validate.
     * @param AlwaysShow True to show the results dialog even when
     *        the file is valid; otherwise it shows only on problems.
     * @return The validation result.
     */
    DocValidationResult ValidateAndReport(const QString& Path, bool AlwaysShow);

    /**
     * @brief Validates an edited XML text and reports the result (Bug 449).
     *
     * The check behind the XML tab's Edit XML box: the candidate
     * text is validated in memory, before it is applied, so a
     * schema-invalid edit never reaches the model. The schema is
     * found the same way ValidateAndReport finds it; when it is
     * missing the result says so and Checked is false, the same
     * wording as ValidateAndReport. The candidate IS the
     * document's next state, so the include filter runs on it
     * directly: the ValidateAndReport Path gate (Path ==
     * _FilePath) does not apply here, since the candidate has no
     * file path yet. Anchor collisions are NOT reported here:
     * they read the old document, and the post-save check still
     * covers them. On a schema failure the Validate dialog shows
     * the errors, in the same report format as ValidateAndReport
     * ("Validating the edited XML"), and the result is returned
     * so the caller can refuse the apply. A per-section
     * candidate carries a header note: its line numbers are for
     * the whole document, not for the XML tab text.
     * @param XmlText The candidate XML text.
     * @param WholeDocument True when the text is the whole
     *        document, so its line numbers are the pane's own;
     *        false for a per-section splice.
     * @return The validation result.
     */
    DocValidationResult ValidateEditedXmlText(const QString& XmlText,
                                              bool WholeDocument = true);

    /**
     * @brief Replaces the open document with an edited whole document (Bug 449).
     *
     * The full-document half of the XML tab's Edit XML box. The
     * text is parsed into a throwaway document first: a parse
     * error returns false with Error carrying the reason (its
     * line included), and the open document is untouched. The
     * text is then validated in memory; on a schema failure the
     * Validate dialog already showed the errors, so Error stays
     * empty, which tells the caller not to pop a second box.
     * On a pass the editors are cleared first (while the old
     * document still lives, so their refreshes are safe), the
     * new document is moved in, the published lock follows the
     * new marker, the outline is rebuilt on the current page
     * (the same section when it survived the edit, else the
     * first section, or the document settings), and the visible
     * editor is reloaded from the new tree. A reload that
     * dropped content the reader could not keep warns the same
     * way a save does (Bug 546).
     * @param XmlText The edited whole-document XML.
     * @param Error Set to the parse reason on a parse failure;
     *        left empty when the Validate dialog already showed
     *        the schema errors.
     * @return True when the document was replaced.
     */
    bool ApplyFullDocumentXml(const QString& XmlText, QString& Error);

    /**
     * @brief Saves the draft before an XML edit session starts (Bug 449).
     *
     * The XML tab's Edit XML box asks for this when it is
     * checked on: the model as it stands is saved first, so
     * aborting the edit returns to the saved state and no
     * unsaved model work is at risk when the edit reloads the
     * document. The save is best-effort, not a gate: when it
     * fails (a save gate, a cancelled dialog, or a never-saved
     * draft whose Save As was cancelled) edit mode still starts,
     * with a status-bar warning that the file on disk is not
     * the pre-edit state. A clean draft needs no save.
     */
    void OnEditXmlRequested();

    /**
     * @brief Leaves out the validation errors a resolved include explains.
     *
     * The report stays about the file itself, so its line numbers
     * match the file: an include the bibliography cache resolved
     * explains its own "did not expect element include there" and
     * the unknown-ID errors for the anchor it carries. An include
     * that did not resolve keeps its errors, and a failed download
     * gets a plain note. Returns how many includes were resolved.
     * @param Result The validation result to filter, in place.
     * @return The number of resolved includes.
     */
    int FilterIncludeErrors(DocValidationResult& Result);

    /**
     * @brief Reports the anchors more than one reference provides.
     *
     * A group include and another reference can both provide the
     * same anchor (BCP14 provides RFC2119, and so does the RFC2119
     * include); the duplicate fails validation after expansion, so
     * it is reported plainly here instead of as a bare duplicate-ID
     * error.
     * @param Result The validation result to append to, in place.
     */
    void ReportAnchorCollisions(DocValidationResult& Result);

    /**
     * @brief Appends text to the run log dialog.
     * @param Text The text to append.
     */
    void AppendRunLog(const QString& Text);

    DocDocument _Document;
    BibCache _BibCache;
    QString _FilePath;
    bool _Modified;
    // Bug 502 fix: true only while the abstract editor holds content
    // filled from the current document. A sync from an editor that
    // has not been filled for this document must not overwrite the
    // loaded abstract.
    bool _AbstractEditCurrent;
    // Bug 528 fix: true only while the section body editor holds
    // content filled from the current document. A sync from an
    // editor that has not been filled for this document must not
    // overwrite the loaded section body.
    bool _SectionBodyCurrent;
    // True only while the boilerplate editor holds content
    // filled from the current document, as for the abstract
    // and section editors above.
    bool _BoilerplateEditCurrent;
    // The boilerplate section the Boilerplate page shows, as its
    // index in BoilerplateSectionNodes, or -1 when none is shown.
    int _BoilerplateSectionIndex;
    std::unique_ptr<SpellChecker> _SpellChecker;
    QString _SelectedKey;
    int _AuthorIndex;
    QString _AuthorGroupPath;
    int _AuthorEntry;
    QString _ReferenceGroupPath;
    int _ReferenceEntryIndex;
    // The <referencegroup> holding the shown entry, or -1 for a
    // plain entry in the list. An entry inside a group is
    // addressed by list path, group index, and entry index.
    int _ReferenceEntryGroupIndex;
    // The <referencegroup> the group form shows, as its index
    // in the shown list, or -1 when no group is shown.
    int _ReferenceGroupEntryIndex;
    int _ReferenceAuthorIndex;
    int _ReferenceIncludeIndex;
    QString _SectionPath;
    bool _RunFailed;
    // Bug 419 (xml2rfc, Doug 2026-12-04): xml2rfc runs once per
    // selected format, sequentially, so a failure in one format
    // does not block the others. _RunQueue holds the format
    // arguments still to run ("--text", "--pdf", "--html", in
    // that order); _RunCurrentFormat is the format of the run
    // in progress (empty when no set is running); _RunAnyFailed
    // records whether any run in the set failed.
    QStringList _RunQueue;
    QString _RunCurrentFormat;
    bool _RunAnyFailed;

    QMenu* _FileMenu;
    QAction* _SaveAction;
    // Bug 436: the File-menu Mark as Published action and the
    // Generate SVG action (both disabled while the draft is
    // published and read-only), and the formats page's Save and
    // Run xml2rfc buttons. The bottom Save button follows the
    // modified flag with the menu Save (see SetModified); the
    // Run button stays enabled while published, so xml2rfc can
    // still run on a published draft.
    QAction* _MarkPublishedAction;
    QAction* _GenerateSvgAction;
    QPushButton* _BottomSaveButton;
    QPushButton* _RunXml2rfcButton;
    // Bug 436: true while the shown draft carries the published
    // marker and the UI is locked read-only; _DocumentLoaded
    // says a document has been loaded into the window at all
    // (before that the Mark as Published action stays disabled).
    bool _PublishedReadOnly;
    bool _DocumentLoaded;
    // Bug 436: the xml2rfc version found by Xml2rfcVersion, or
    // "unknown"; _Xml2rfcVersionKnown says the lookup has run
    // once this session, so it is not repeated.
    QString _Xml2rfcVersion;
    bool _Xml2rfcVersionKnown;
    QList<QAction*> _RecentActions;

    QTreeWidget* _Outline;
    QStackedWidget* _Details;
    QPushButton* _AddSectionButton;
    QPushButton* _InsertSectionButton;
    QPushButton* _RemoveSectionButton;
    QPushButton* _MoveUpButton;
    QPushButton* _MoveDownButton;

    QLabel* _GroupLabel;
    TextEditor* _AbstractEdit;
    QLineEdit* _AbstractAnchorEdit;
    QLineEdit* _AbstractBaseEdit;
    QLineEdit* _AbstractLangEdit;
    QLabel* _AbstractPreservedLabel;
    QLabel* _DateLabel;
    QLabel* _ReferencesLabel;
    QLineEdit* _AuthorFullnameEdit;
    QLineEdit* _AuthorInitialsEdit;
    QLineEdit* _AuthorSurnameEdit;
    QLineEdit* _AuthorOrganizationEdit;
    QLineEdit* _AuthorEmailEdit;
    QLineEdit* _AuthorPhoneEdit;
    QLineEdit* _AuthorUriEdit;
    QLineEdit* _AuthorPostalStreetEdit;
    QLineEdit* _AuthorPostalCityareaEdit;
    QLineEdit* _AuthorPostalExtaddrEdit;
    QLineEdit* _AuthorPostalPoboxEdit;
    QLineEdit* _AuthorPostalCityEdit;
    QLineEdit* _AuthorPostalRegionEdit;
    QLineEdit* _AuthorPostalCodeEdit;
    QLineEdit* _AuthorPostalCountryEdit;
    QLineEdit* _AuthorPostalSortingcodeEdit;
    QComboBox* _AuthorPostalModeCombo;
    QStackedWidget* _AuthorPostalStack;
    QPlainTextEdit* _AuthorPostalLinesEdit;
    QRadioButton* _AuthorRadio;
    QRadioButton* _EditorRadio;
    QLabel* _AuthorPreservedLabel;
    QLineEdit* _SectionTitleEdit;
    QPushButton* _EditSectionTitleButton;
    QLineEdit* _SectionAnchorEdit;
    QCheckBox* _SectionNumberedCheck;
    QComboBox* _SectionTocCombo;
    QCheckBox* _SectionRemoveInRFC;
    QLineEdit* _SectionXmlBaseEdit;
    QLineEdit* _SectionXmlLangEdit;
    TextEditor* _SectionBodyEdit;
    QLabel* _SectionPreservedLabel;
    QLabel* _SectionRequiredLabel;
    // The Find bar (Bug 592): hidden until Ctrl+F or Edit > Find
    // shows it, on the section page under the body editor.
    QWidget* _FindBar;
    QLineEdit* _FindEdit;
    QCheckBox* _FindEntireCheck;
    QPushButton* _FindPreviousButton;
    QPushButton* _FindNextButton;
    QLabel* _FindStatusLabel;
    QLineEdit* _ReferenceGroupNameEdit;
    QPushButton* _AddReferenceEntryButton;
    QPushButton* _AddReferenceGroupButton;
    QPushButton* _AddNestedListButton;
    QPushButton* _MoveGroupUpButton;
    QPushButton* _MoveGroupDownButton;
    QLabel* _ReferenceGroupPositionLabel;
    QLabel* _ReferenceGroupPreservedLabel;
    QLabel* _ReferenceIncludeLabel;
    QLabel* _ReferenceIncludeExplanationLabel;
    QPushButton* _RemoveReferenceIncludeButton;
    QPushButton* _MoveReferenceIncludeUpButton;
    QPushButton* _MoveReferenceIncludeDownButton;
    QRadioButton* _ReferenceIncludeNormativeRadio;
    QRadioButton* _ReferenceIncludeInformativeRadio;
    QTableWidget* _DisplayReferenceTable;
    QLineEdit* _ReferenceAnchorEdit;
    QLineEdit* _ReferenceTargetEdit;
    QLineEdit* _ReferenceTitleEdit;
    QLineEdit* _ReferenceDateDayEdit;
    QLineEdit* _ReferenceDateMonthEdit;
    QLineEdit* _ReferenceDateYearEdit;
    QComboBox* _ReferenceStreamCombo;
    QTableWidget* _ReferenceSeriesTable;
    QLineEdit* _ReferenceAnnotationEdit;
    QLineEdit* _ReferenceRefContentEdit;
    QComboBox* _ReferenceMoveToCombo;
    QRadioButton* _ReferenceNormativeRadio;
    QRadioButton* _ReferenceInformativeRadio;
    QListWidget* _ReferenceAuthorList;
    QLineEdit* _ReferenceAuthorFullnameEdit;
    QLineEdit* _ReferenceAuthorInitialsEdit;
    QLineEdit* _ReferenceAuthorSurnameEdit;
    QLineEdit* _ReferenceAuthorOrganizationEdit;
    QLineEdit* _ReferenceAuthorEmailEdit;
    QLineEdit* _ReferenceAuthorPhoneEdit;
    QLineEdit* _ReferenceAuthorUriEdit;
    QRadioButton* _ReferenceAuthorRadio;
    QRadioButton* _ReferenceEditorRadio;
    QPushButton* _RemoveReferenceAuthorButton;
    QPushButton* _MoveEntryUpButton;
    QPushButton* _MoveEntryDownButton;
    QLabel* _ReferenceEntryPositionLabel;
    QLabel* _ReferenceEntryPreservedLabel;
    QLineEdit* _ReferenceGroupAnchorEdit;
    QLineEdit* _ReferenceGroupTargetEdit;
    QLineEdit* _ReferenceGroupDerivedAnchorEdit;
    QLabel* _ReferenceGroupEntryPreservedLabel;
    QLineEdit* _SettingsTitleEdit;
    QLineEdit* _SettingsTitleAbbrevEdit;
    QLineEdit* _SettingsTitleAsciiEdit;
    QLabel* _SettingsTitleBreaksLabel;
    QTableWidget* _SettingsSeriesTable;
    QLabel* _SettingsSeriesNoteLabel;
    QTableWidget* _SettingsLinksTable;
    QPlainTextEdit* _SettingsAreasEdit;
    QPlainTextEdit* _SettingsWorkgroupsEdit;
    QPlainTextEdit* _SettingsKeywordsEdit;
    QGroupBox* _SettingsNoteGroup;
    QLineEdit* _SettingsNoteNameEdit;
    QLineEdit* _SettingsNoteBaseEdit;
    QLineEdit* _SettingsNoteLangEdit;
    QCheckBox* _SettingsNoteRemoveCheck;
    TextEditor* _SettingsNoteEdit;
    QPushButton* _SettingsAddNoteButton;
    QLabel* _SettingsNoteExtraLabel;
    QLabel* _SettingsNotePreservedLabel;
    QLabel* _SettingsPreservedLabel;
    QComboBox* _DocumentCategoryCombo;
    QComboBox* _DocumentIprCombo;
    QComboBox* _DocumentSubmissionCombo;
    QCheckBox* _DocumentConsensusCheck;
    QCheckBox* _DocumentSortRefsCheck;
    QCheckBox* _DocumentSymRefsCheck;
    QCheckBox* _DocumentTocIncludeCheck;
    QSpinBox* _DocumentTocDepthSpin;
    QCheckBox* _DocumentIndexIncludeCheck;
    QLineEdit* _DocumentObsoletesEdit;
    QLineEdit* _DocumentUpdatesEdit;
    QLineEdit* _DocumentNameEdit;
    QLabel* _DocumentVersionLabel;
    QLineEdit* _DocumentLangEdit;
    QLabel* _BoilerplateLabel;
    QPushButton* _AddBoilerplateButton;
    QPushButton* _RemoveBoilerplateButton;
    QListWidget* _BoilerplateList;
    QLineEdit* _BoilerplateTitleEdit;
    QPushButton* _EditBoilerplateTitleButton;
    QLineEdit* _BoilerplateAnchorEdit;
    QCheckBox* _BoilerplateNumberedCheck;
    QComboBox* _BoilerplateTocCombo;
    QCheckBox* _BoilerplateRemoveInRFC;
    QLineEdit* _BoilerplateXmlBaseEdit;
    QLineEdit* _BoilerplateXmlLangEdit;
    TextEditor* _BoilerplateEdit;
    QLabel* _BoilerplateEmptyLabel;
    QWidget* _BoilerplateSectionsWidget;
    QLabel* _BoilerplatePreservedLabel;
    QPushButton* _AddBoilerplateSectionButton;
    QPushButton* _RemoveBoilerplateSectionButton;
    QComboBox* _CommentsPlaceCombo;
    QTableWidget* _CommentsTable;
    QTableWidget* _PisTable;
    QVector<DocCommentItem> _CommentItems;

    QCheckBox* _TextFormatCheck;
    QCheckBox* _PdfFormatCheck;
    QCheckBox* _HtmlFormatCheck;
    QPushButton* _TextViewButton;
    QPushButton* _PdfViewButton;
    QPushButton* _HtmlViewButton;

    QProcess* _RunProcess;
    QDialog* _RunDialog;
    QPlainTextEdit* _RunLog;
    // Bug 541: a trailing partial line held by AppendRunLog
    // while it filters GLib-GIO-WARNING noise out of the run
    // log. Process output arrives in chunks that can split a
    // line, so only complete lines are judged.
    QString _RunLogPending;
    QPushButton* _RunCloseButton;

    QDialog* _ValidateDialog;
    QPlainTextEdit* _ValidateLog;
    QPushButton* _ValidateCloseButton;

    // The Bibliography window (Bug 585): modeless, so the main
    // window stays usable while it is open. A QPointer, so it
    // goes null by itself when the dialog deletes itself on
    // close (WA_DeleteOnClose); a raw pointer would dangle.
    QPointer<QDialog> _BibliographyDialog;

    // Checks GitHub for a newer release: on startup (at most
    // once every 7 days) and from Help > Check for Updates.
    // Owned by Qt: created with this window as its parent.
    UpdateChecker* _UpdateChecker;
};

#endif // DOCEDITOR_MAINWINDOW_H
