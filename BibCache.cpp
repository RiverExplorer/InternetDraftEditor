// Copyright (c) 2026 RiverExplorer LLC
// RiverExplorer is a registered trademark of Douglas Mark Royer.
//
// This software is released under the MIT License.
// See LICENSE.md for the full license text.

/**
 * @file BibCache.cpp
 * @brief A local cache of fetched bibliography files (bibxml).
 */

#include "BibCache.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QXmlStreamReader>

// How long one download may run before it is given up on (15 seconds).
// A bibliography file is about a kilobyte; anything slower is a dead
// connection, and the interface must not wait on it forever.
static const int FetchTimeoutMs = 15000;

// The QSettings key holding the cache folder the author picked.
static const char* CacheLocationKey = "bibliography/cacheLocation";

// The index file name inside the cache folder.
static const char* IndexFileName = "index.json";

BibCache::BibCache(QObject* Parent)
    : QObject(Parent)
    , _Network(new QNetworkAccessManager(this))
    , _Location(Location())
    , _Pending(0)
{
    // The default moved out of the CoOp app's folder (2026-11-23):
    // a cache the author never moved still lives at the old
    // default, so carry it over once instead of leaving it behind
    // to re-fetch. Only when no location was ever picked (the
    // default is never written to settings, only a picked folder
    // is), the new folder is still empty, and the old folder holds
    // an index: then the move reuses MoveLocation, which copies
    // the files and leaves the old folder empty.
    QSettings Settings;
    if (!Settings.contains(QString::fromLatin1(CacheLocationKey))) {
        QString OldDefault = QDir(QStandardPaths::writableLocation(
            QStandardPaths::GenericConfigLocation)).filePath(
                QStringLiteral("RiverExplorer/CoOp/Bibliography"));
        QString NewDefault = DefaultLocation();
        if (QDir::cleanPath(_Location) == QDir::cleanPath(NewDefault)
            && !QFile::exists(QDir(NewDefault).filePath(
                    QString::fromLatin1(IndexFileName)))
            && QFile::exists(QDir(OldDefault).filePath(
                    QString::fromLatin1(IndexFileName)))) {
            _Location = OldDefault;
            MoveLocation(NewDefault, true);
        }
    }
    EnsureLocation();
    LoadIndex();
}

QString BibCache::DefaultLocation()
{
    QString Config = QStandardPaths::writableLocation(
        QStandardPaths::GenericConfigLocation);
    return QDir(Config).filePath(
        QStringLiteral("RiverExplorer/InternetDraftEditor/Bibliography"));
}

QString BibCache::Location() const
{
    QSettings Settings;
    return Settings.value(QString::fromLatin1(CacheLocationKey),
                          DefaultLocation()).toString();
}

QVector<BibCacheEntry> BibCache::Entries() const
{
    return _Entries;
}

bool BibCache::IsCached(const QString& Url) const
{
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.Url != Url) {
            continue;
        }
        QString Path = QDir(_Location).filePath(Entry.File);
        if (!QFile::exists(Path)) {
            return false;
        }
        QString Anchor;
        QString Title;
        QStringList Anchors;
        return ParseReferenceFile(Path, Anchor, Title, Anchors);
    }
    return false;
}

QString BibCache::CachedTitle(const QString& Url) const
{
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.Url == Url) {
            return Entry.Title;
        }
    }
    return QString();
}

QString BibCache::CachedAnchor(const QString& Url) const
{
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.Url == Url) {
            return Entry.Anchor;
        }
    }
    return QString();
}

QStringList BibCache::CachedAnchors(const QString& Url) const
{
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.Url == Url) {
            return Entry.Anchors;
        }
    }
    return QStringList();
}

QString BibCache::TargetForAnchor(const QString& Anchor) const
{
    for (const BibCacheEntry& Entry : _Entries) {
        if (!Entry.Anchors.contains(Anchor)) {
            continue;
        }
        QString Path = QDir(_Location).filePath(Entry.File);
        QFile File(Path);
        if (!File.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return QString();
        }
        QXmlStreamReader Reader(&File);
        while (!Reader.atEnd()) {
            Reader.readNext();
            if (!Reader.isStartElement()) {
                continue;
            }
            if (Reader.name() != QStringLiteral("reference")) {
                continue;
            }
            if (Reader.attributes()
                    .value(QStringLiteral("anchor")).toString() != Anchor) {
                continue;
            }
            return Reader.attributes().value(QStringLiteral("target")).toString().trimmed();
        }
        return QString();
    }
    return QString();
}

void BibCache::EnsureCached(const QStringList& Urls)
{
    QStringList Wanted = Urls;
    Wanted.removeDuplicates();
    for (const QString& Url : Wanted) {
        if (IsCached(Url)) {
            continue;
        }
        QUrl Address(Url);
        if (Address.scheme() != QStringLiteral("http") &&
            Address.scheme() != QStringLiteral("https")) {
            _Failed[Url] = tr("The address is not a web address "
                              "the cache can fetch.");
            continue;
        }
        FetchOne(Url);
    }
    if (_Pending == 0) {
        // Nothing to fetch: answer at once, queued, so the caller
        // always hears back the same way.
        QMetaObject::invokeMethod(this, [this]() { emit FetchFinished(); },
                                  Qt::QueuedConnection);
    }
}

QString BibCache::LocalUrlForAnchor(const QString& Anchor)
{
    return QStringLiteral("local:") + Anchor.trimmed();
}

bool BibCache::IsLocalUrl(const QString& Url)
{
    return Url.startsWith(QStringLiteral("local:"),
                          Qt::CaseInsensitive);
}

bool BibCache::ImportReference(const QString& Anchor, const QString& Title,
                               const QString& XmlText)
{
    QString Wanted = Anchor.trimmed();
    if (Wanted.isEmpty()) {
        _LastError = tr("The reference has no anchor to import it by.");
        return false;
    }
    if (XmlText.trimmed().isEmpty()) {
        _LastError = tr("The reference has no text to import.");
        return false;
    }
    QString Url = LocalUrlForAnchor(Wanted);
    if (IsCached(Url)) {
        _LastError = tr("%1 is already in the cache.").arg(Url);
        return false;
    }
    if (!EnsureLocation()) {
        return false;
    }
    // The file name comes from the anchor, with the same collision
    // rule as CacheFileName: when another entry already owns a file
    // of that name, a hash of this address is added before the
    // extension. The anchor is sanitised first — an anchor may
    // hold a colon, which Windows does not allow in a file name.
    // CacheFileName is not reused here: it derives the name from
    // the address path, and a local: address has no .xml in it,
    // so it would name the file with no extension.
    QString Safe;
    for (QChar Ch : Wanted) {
        if (Ch.isLetterOrNumber() || Ch == QLatin1Char('.') ||
            Ch == QLatin1Char('-') || Ch == QLatin1Char('_')) {
            Safe.append(Ch);
        } else {
            Safe.append(QLatin1Char('-'));
        }
    }
    if (Safe.isEmpty()) {
        Safe = QStringLiteral("reference");
    }
    QString Base = Safe + QStringLiteral(".xml");
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.File != Base || Entry.Url == Url) {
            continue;
        }
        QString Stem = Base;
        QString Suffix;
        int Dot = Base.lastIndexOf(QLatin1Char('.'));
        if (Dot > 0) {
            Stem = Base.left(Dot);
            Suffix = Base.mid(Dot);
        }
        Base = Stem + QStringLiteral("-") +
            QString::fromLatin1(
                QCryptographicHash::hash(Url.toUtf8(),
                                         QCryptographicHash::Sha1)
                    .toHex().left(8)) +
            Suffix;
        break;
    }
    if (_FetchingFiles.contains(Base)) {
        // A download already in flight claimed this name; give
        // this one a name of its own rather than overwriting it.
        QString Stem = Base;
        QString Suffix;
        int Dot = Base.lastIndexOf(QLatin1Char('.'));
        if (Dot > 0) {
            Stem = Base.left(Dot);
            Suffix = Base.mid(Dot);
        }
        Base = Stem + QStringLiteral("-") +
            QString::fromLatin1(
                QCryptographicHash::hash(Url.toUtf8(),
                                         QCryptographicHash::Sha1)
                    .toHex().left(8)) +
            Suffix;
    }
    QString Path = QDir(_Location).filePath(Base);
    // The file is a standalone reference document, so it carries
    // an XML declaration; the cache reader does not need it, but
    // an editor opening the file does.
    QByteArray Data = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n").toUtf8() +
        XmlText.toUtf8();
    QFile File(Path);
    bool Written = File.open(QIODevice::WriteOnly | QIODevice::Truncate);
    if (Written && File.write(Data) != Data.size()) {
        Written = false;
    }
    if (Written) {
        File.close();
    }
    if (!Written) {
        _LastError = tr("Could not write the cached file.");
        File.close();
        File.remove();
        return false;
    }
    // Read it back through the cache's own reader, the way a
    // download is checked: an entry is only created when the
    // file parses as a reference carrying this anchor.
    QString ParsedAnchor;
    QString ParsedTitle;
    QStringList ParsedAnchors;
    if (!ParseReferenceFile(Path, ParsedAnchor, ParsedTitle,
                            ParsedAnchors) ||
        ParsedAnchor != Wanted) {
        _LastError = tr("The imported file is not a reference.");
        QFile::remove(Path);
        return false;
    }
    BibCacheEntry Entry;
    Entry.Url = Url;
    Entry.File = Base;
    Entry.Anchor = ParsedAnchor;
    Entry.Title = ParsedTitle.isEmpty() ? Title.trimmed() : ParsedTitle;
    Entry.Anchors = ParsedAnchors;
    Entry.Fetched = QDate::currentDate().toString(Qt::ISODate);
    Entry.Size = QFileInfo(Path).size();
    _Entries.append(Entry);
    if (!SaveIndex()) {
        // The file is written but the index is not: drop the file
        // rather than leaving an entry the cache cannot see.
        QFile::remove(Path);
        _Entries.removeLast();
        return false;
    }
    emit EntriesChanged();
    return true;
}

void BibCache::RefreshEntry(const QString& Url)
{
    _Failed.remove(Url);
    if (IsLocalUrl(Url)) {
        // A local (imported) entry has no web address to fetch
        // again: it is the document's own reference, so there is
        // nothing to refresh. Record no failure, and answer at
        // once, queued, the way the no-work path does.
        if (_Pending == 0) {
            QMetaObject::invokeMethod(this, [this]() { emit FetchFinished(); },
                                      Qt::QueuedConnection);
        }
        return;
    }
    QUrl Address(Url);
    if (Address.scheme() != QStringLiteral("http") &&
        Address.scheme() != QStringLiteral("https")) {
        _Failed[Url] = tr("The address is not a web address "
                          "the cache can fetch.");
        if (_Pending == 0) {
            // Nothing running: answer at once, queued, so the
            // caller always hears back the same way. When a batch
            // is already running its finish covers this too.
            QMetaObject::invokeMethod(this, [this]() { emit FetchFinished(); },
                                      Qt::QueuedConnection);
        }
        return;
    }
    FetchOne(Url);
}

bool BibCache::DeleteEntry(const QString& Url)
{
    for (int i = 0; i < _Entries.size(); ++i) {
        if (_Entries[i].Url != Url) {
            continue;
        }
        QFile::remove(QDir(_Location).filePath(_Entries[i].File));
        _Entries.removeAt(i);
        _Failed.remove(Url);
        SaveIndex();
        emit EntriesChanged();
        return true;
    }
    return false;
}

bool BibCache::ClearAll()
{
    for (const BibCacheEntry& Entry : _Entries) {
        QFile::remove(QDir(_Location).filePath(Entry.File));
    }
    _Entries.clear();
    _Failed.clear();
    SaveIndex();
    emit EntriesChanged();
    return _Entries.isEmpty();
}

bool BibCache::MoveLocation(const QString& NewPath, bool CopyOld)
{
    QString New = QDir::cleanPath(NewPath);
    QString Old = QDir::cleanPath(_Location);
    if (New.isEmpty()) {
        _LastError = tr("Pick a folder first.");
        return false;
    }
    if (New == Old) {
        _LastError = tr("That is already the cache folder.");
        return false;
    }
    if (New.startsWith(Old + QStringLiteral("/")) ||
        Old.startsWith(New + QStringLiteral("/"))) {
        _LastError = tr("The new folder cannot sit inside the old one, "
                        "or the other way round.");
        return false;
    }
    QDir NewDir(New);
    if (!NewDir.mkpath(QStringLiteral("."))) {
        _LastError = tr("Could not create the folder.");
        return false;
    }
    QDir OldDir(Old);
    if (OldDir.exists()) {
        if (CopyOld) {
            for (const QFileInfo& Info :
                 OldDir.entryInfoList(QDir::Files)) {
                QString Target = NewDir.filePath(Info.fileName());
                if (QFile::exists(Target)) {
                    QFile::remove(Target);
                }
                if (!QFile::copy(Info.absoluteFilePath(), Target)) {
                    _LastError = tr("Could not copy %1.")
                        .arg(Info.fileName());
                    return false;
                }
            }
        }
        // Either way the old folder is left empty: there is no
        // reason to keep data the program can no longer use and
        // would not remember.
        if (!OldDir.removeRecursively()) {
            _LastError = tr("Could not remove the old cache folder.");
            return false;
        }
    }
    QSettings Settings;
    Settings.setValue(QString::fromLatin1(CacheLocationKey), New);
    _Location = New;
    _Failed.clear();
    LoadIndex();
    emit EntriesChanged();
    return true;
}

QString BibCache::FailedError(const QString& Url) const
{
    return _Failed.value(Url);
}

QMap<QString, QString> BibCache::FailedFetches() const
{
    return _Failed;
}

QString BibCache::LastError() const
{
    return _LastError;
}

void BibCache::LoadIndex()
{
    _Entries.clear();
    QFile File(IndexPath());
    if (!File.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    QJsonDocument Document = QJsonDocument::fromJson(File.readAll());
    File.close();
    if (Document.isNull() || !Document.isObject()) {
        return;
    }
    QJsonArray Rows = Document.object()
        .value(QStringLiteral("entries")).toArray();
    for (const QJsonValue& Value : Rows) {
        if (!Value.isObject()) {
            continue;
        }
        QJsonObject Row = Value.toObject();
        BibCacheEntry Entry;
        Entry.Url = Row.value(QStringLiteral("url")).toString();
        Entry.File = Row.value(QStringLiteral("file")).toString();
        Entry.Anchor = Row.value(QStringLiteral("anchor")).toString();
        Entry.Title = Row.value(QStringLiteral("title")).toString();
        Entry.Fetched = Row.value(QStringLiteral("fetched")).toString();
        for (const QJsonValue& AnchorValue :
             Row.value(QStringLiteral("anchors")).toArray()) {
            Entry.Anchors.append(AnchorValue.toString());
        }
        if (Entry.Url.isEmpty() || Entry.File.isEmpty()) {
            continue;
        }
        Entry.Size = QFileInfo(QDir(_Location).filePath(Entry.File)).size();
        _Entries.append(Entry);
    }
    // An entry whose file is gone is not an entry any more.
    bool Pruned = false;
    for (int i = _Entries.size() - 1; i >= 0; --i) {
        if (!QFile::exists(QDir(_Location).filePath(_Entries[i].File))) {
            _Entries.removeAt(i);
            Pruned = true;
        }
    }
    // An entry written by an older index has no anchors list:
    // read it from the file itself, so the clash check works
    // without re-fetching.
    bool Refilled = false;
    for (BibCacheEntry& Entry : _Entries) {
        if (!Entry.Anchors.isEmpty()) {
            continue;
        }
        QString Anchor;
        QString Title;
        QStringList Anchors;
        if (ParseReferenceFile(
                QDir(_Location).filePath(Entry.File),
                Anchor, Title, Anchors)) {
            Entry.Anchors = Anchors;
            Refilled = true;
        }
    }
    if (Pruned || Refilled) {
        SaveIndex();
    }
}

bool BibCache::SaveIndex()
{
    QJsonArray Rows;
    for (const BibCacheEntry& Entry : _Entries) {
        QJsonObject Row;
        Row[QStringLiteral("url")] = Entry.Url;
        Row[QStringLiteral("file")] = Entry.File;
        Row[QStringLiteral("anchor")] = Entry.Anchor;
        Row[QStringLiteral("title")] = Entry.Title;
        Row[QStringLiteral("fetched")] = Entry.Fetched;
        Row[QStringLiteral("anchors")] =
            QJsonArray::fromStringList(Entry.Anchors);
        Rows.append(Row);
    }
    QJsonObject Root;
    Root[QStringLiteral("entries")] = Rows;
    QJsonDocument Document(Root);
    if (!EnsureLocation()) {
        return false;
    }
    QFile File(IndexPath());
    if (!File.open(QIODevice::WriteOnly | QIODevice::Truncate |
                   QIODevice::Text)) {
        _LastError = tr("Could not write the cache index.");
        return false;
    }
    File.write(Document.toJson(QJsonDocument::Indented));
    File.close();
    return true;
}

bool BibCache::EnsureLocation()
{
    if (QDir().mkpath(_Location)) {
        return true;
    }
    _LastError = tr("Could not create the cache folder.");
    return false;
}

QString BibCache::IndexPath() const
{
    return QDir(_Location).filePath(QString::fromLatin1(IndexFileName));
}

QString BibCache::CacheFileName(const QString& Url) const
{
    QString Base = QFileInfo(QUrl(Url).path()).fileName();
    if (Base.isEmpty()) {
        Base = QStringLiteral("reference.xml");
    }
    for (const BibCacheEntry& Entry : _Entries) {
        if (Entry.File == Base && Entry.Url != Url) {
            QString Stem = Base;
            QString Suffix;
            int Dot = Base.lastIndexOf(QLatin1Char('.'));
            if (Dot > 0) {
                Stem = Base.left(Dot);
                Suffix = Base.mid(Dot);
            }
            Base = Stem + QStringLiteral("-") +
                QString::fromLatin1(
                    QCryptographicHash::hash(Url.toUtf8(),
                                             QCryptographicHash::Sha1)
                        .toHex().left(8)) +
                Suffix;
            break;
        }
    }
    if (_FetchingFiles.contains(Base)) {
        // A download already in flight claimed this name; give
        // this one a name of its own rather than overwriting it.
        QString Stem = Base;
        QString Suffix;
        int Dot = Base.lastIndexOf(QLatin1Char('.'));
        if (Dot > 0) {
            Stem = Base.left(Dot);
            Suffix = Base.mid(Dot);
        }
        Base = Stem + QStringLiteral("-") +
            QString::fromLatin1(
                QCryptographicHash::hash(Url.toUtf8(),
                                         QCryptographicHash::Sha1)
                    .toHex().left(8)) +
            Suffix;
    }
    return Base;
}

void BibCache::FetchOne(const QString& Url)
{
    QUrl Address(Url);
    QNetworkRequest Request(Address);
    Request.setTransferTimeout(FetchTimeoutMs);
    Request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("InternetDraftsEditor/1.1 "
                                     "(bibliography cache)"));
    QNetworkReply* Reply = _Network->get(Request);
    ++_Pending;
    QString FileName = CacheFileName(Url);
    _FetchingFiles.insert(FileName);
    connect(Reply, &QNetworkReply::finished, this,
            [this, Reply, Url, FileName]() {
                OnReplyFinished(Reply, Url, FileName);
            });
}

void BibCache::OnReplyFinished(QNetworkReply* Reply, const QString& Url,
                               const QString& FileName)
{
    Reply->deleteLater();
    _FetchingFiles.remove(FileName);
    QString Path = QDir(_Location).filePath(FileName);
    if (Reply->error() != QNetworkReply::NoError) {
        _Failed[Url] = Reply->errorString();
    } else if (Reply->attribute(
                   QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
        _Failed[Url] = tr("The server answered %1.")
            .arg(Reply->attribute(
                     QNetworkRequest::HttpStatusCodeAttribute).toInt());
    } else if (!EnsureLocation()) {
        _Failed[Url] = _LastError;
    } else {
        QByteArray Data = Reply->readAll();
        QFile File(Path);
        bool Written = File.open(QIODevice::WriteOnly |
                                 QIODevice::Truncate);
        if (Written && File.write(Data) != Data.size()) {
            Written = false;
        }
        if (Written) {
            File.close();
        }
        if (!Written) {
            _Failed[Url] = tr("Could not write the cached file.");
            File.close();
            File.remove();
        } else {
            QString Anchor;
            QString Title;
            QStringList Anchors;
            if (!ParseReferenceFile(Path, Anchor, Title, Anchors)) {
                _Failed[Url] = tr("The downloaded file is not a reference.");
                QFile::remove(Path);
            } else {
                bool Found = false;
                for (BibCacheEntry& Entry : _Entries) {
                    if (Entry.Url != Url) {
                        continue;
                    }
                    if (Entry.File != FileName) {
                        QFile::remove(
                            QDir(_Location).filePath(Entry.File));
                    }
                    Entry.File = FileName;
                    Entry.Anchor = Anchor;
                    Entry.Title = Title;
                    Entry.Anchors = Anchors;
                    Entry.Fetched =
                        QDate::currentDate().toString(Qt::ISODate);
                    Entry.Size = QFileInfo(Path).size();
                    Found = true;
                    break;
                }
                if (!Found) {
                    BibCacheEntry Entry;
                    Entry.Url = Url;
                    Entry.File = FileName;
                    Entry.Anchor = Anchor;
                    Entry.Title = Title;
                    Entry.Anchors = Anchors;
                    Entry.Fetched =
                        QDate::currentDate().toString(Qt::ISODate);
                    Entry.Size = QFileInfo(Path).size();
                    _Entries.append(Entry);
                }
                _Failed.remove(Url);
                SaveIndex();
                emit EntriesChanged();
            }
        }
    }
    --_Pending;
    if (_Pending == 0) {
        emit FetchFinished();
    }
}

bool BibCache::ParseReferenceFile(const QString& Path, QString& Anchor,
                                  QString& Title, QStringList& Anchors) const
{
    Anchor.clear();
    Title.clear();
    Anchors.clear();
    QFile File(Path);
    if (!File.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    QXmlStreamReader Reader(&File);
    bool SawRoot = false;
    bool IsGroup = false;
    while (!Reader.atEnd()) {
        Reader.readNext();
        if (!Reader.isStartElement()) {
            continue;
        }
        if (!SawRoot) {
            QString Root = Reader.name().toString();
            if (Root != QStringLiteral("reference") &&
                Root != QStringLiteral("referencegroup")) {
                return false;
            }
            Anchor = Reader.attributes()
                .value(QStringLiteral("anchor")).toString();
            if (Anchor.isEmpty()) {
                return false;
            }
            Anchors.append(Anchor);
            SawRoot = true;
            IsGroup = Root == QStringLiteral("referencegroup");
        } else if (IsGroup &&
                   (Reader.name() == QStringLiteral("reference") ||
                    Reader.name() == QStringLiteral("referencegroup"))) {
            // A group provides its own anchor and the anchors of
            // the references inside it: BCP14 provides BCP14 and
            // RFC2119. They are all needed to spot a clash.
            QString Inner = Reader.attributes()
                .value(QStringLiteral("anchor")).toString();
            if (!Inner.isEmpty() && !Anchors.contains(Inner)) {
                Anchors.append(Inner);
            }
        } else if (!IsGroup && Reader.name() == QStringLiteral("title")) {
            Title = Reader.readElementText().trimmed();
            return !Reader.hasError();
        }
    }
    return SawRoot && !Reader.hasError();
}
