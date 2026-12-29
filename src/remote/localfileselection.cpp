#include "localfileselection.h"
#include "filebundlepolicy.h"
#include "core/diagnosticlogging.h"

#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#include <QUuid>
#include <QUrl>
#include <QStringList>
#include <utility>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/val.h>
#include <private/qstdweb_p.h>
#include <private/qwasmlocalfileengine_p.h>
#else
#include <QApplication>
#include <QFileDialog>
#include <QSaveFile>
#include <QWindow>
#include <QStandardPaths>
#endif

namespace {
constexpr qint64 MaxFileBytes = 64LL * 1024 * 1024;
constexpr qsizetype MaxFilesPerSelection = 256;
constexpr qsizetype ChunkBytes = 48 * 1024;
constexpr qsizetype MaxOpenFiles = 2;
constexpr qint64 MaxDownloadBytes = ServiceValue::MaximumExactInteger;
constexpr int MaxDirectoryEntriesVisited = 10000;
constexpr int MaxConcurrentNativeInspections = 2;

bool isBrowserPath(const QString& path)
{
    return path.startsWith(QLatin1String("weblocalfile:/"));
}

// Since Qt 6.12.1 a browser file cannot be opened without JSPI or asyncify
// (qwasmlocalfileengine.cpp:151-158). It needs no opening here: size() comes from the
// browser's File, and readNextChunk() reads the File directly.
bool openForReading(QFile& file)
{
    return isBrowserPath(file.fileName()) ? file.exists() : file.open(QIODevice::ReadOnly);
}

QString displayName(const QString& path)
{
    // QFileInfo parses a browser path as a URL, which cuts the name at '#' or '?'.
    return (isBrowserPath(path) ? path.section(QLatin1Char('/'), 2)
                                : QFileInfo(path).fileName()).left(255);
}

bool validSaveFormat(const QString& name, qint64 bytes, const QString& mimeType,
                     const QString& filter)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    return bytes > 0 && ((suffix == QLatin1String("zip") && bytes <= MaxDownloadBytes
            && mimeType == QLatin1String("application/zip") && filter == QLatin1String("ZIP archives (*.zip)"))
        || (suffix == QLatin1String("json") && bytes <= MaxDownloadBytes
            && mimeType == QLatin1String("application/json") && filter == QLatin1String("JSON files (*.json)"))
        || (suffix == QLatin1String("txt") && bytes <= MaxDownloadBytes
            && mimeType == QLatin1String("text/plain") && filter == QLatin1String("Text files (*.txt)"))
        || (suffix == QLatin1String("log") && bytes <= FileBundlePolicy::MaximumLogBytes
            && mimeType == QLatin1String("text/plain") && filter == QLatin1String("Log files (*.log)")));
}

#ifndef __EMSCRIPTEN__
// The Android save picker returns a content:// document it has just created, empty. QSaveFile
// cannot rename onto one and refuses it without direct write (qtbase/src/corelib/io/qsavefile.cpp,
// the Q_OS_ANDROID "content:// virtual file" branch, Qt 6.12.1). Being new, it is ours to delete
// when the save does not complete.
bool isPickerDocument(const QString& path)
{
    return path.startsWith(QLatin1String("content://"));
}
#endif
}

#ifdef __EMSCRIPTEN__
class LocalFileSelection::BrowserParts
{
public:
    bool append(const QByteArray& bytes)
    {
        return EM_ASM_INT({
            try {
                const parts = Emval.toValue($0);
                // Blob captures this bounded chunk before the Wasm buffer can move.
                parts.push(new Blob([HEAPU8.subarray($1, $1 + $2)]));
                return 1;
            } catch (error) {
                return 0;
            }
        }, m_parts.as_handle(), bytes.constData(), bytes.size()) != 0;
    }

    bool save(const QString& displayName, const QString& mimeType)
    {
        const QByteArray name = displayName.toUtf8();
        const QByteArray mime = mimeType.toUtf8();
        return EM_ASM_INT({
            let url;
            let link;
            try {
                const parts = Emval.toValue($0);
                const blob = new Blob(parts, {type: UTF8ToString($2)});
                url = URL.createObjectURL(blob);
                link = document.createElement("a");
                link.href = url;
                link.download = UTF8ToString($1);
                link.style.display = "none";
                document.body.appendChild(link);
                link.click();
                parts.length = 0;
                return 1;
            } catch (error) {
                return 0;
            } finally {
                if (link) link.remove();
                // Match Qt 6.12's download link lifetime (qtbase/src/gui/platform/
                // wasm/qwasmlocalfileaccess.cpp:155-175).
                if (url) URL.revokeObjectURL(url);
            }
        }, m_parts.as_handle(), name.constData(), mime.constData()) != 0;
    }

private:
    emscripten::val m_parts = emscripten::val::array();
};

class LocalFileSelection::DirectoryPicker
{
public:
    emscripten::val input = emscripten::val::undefined();
    std::unique_ptr<qstdweb::EventCallback> changed;
    std::unique_ptr<qstdweb::EventCallback> cancelled;
    ~DirectoryPicker()
    {
        if (!input.isUndefined() && !input.isNull()) {
            const emscripten::val parent = input["parentNode"];
            if (!parent.isUndefined() && !parent.isNull())
                parent.call<void>("removeChild", input);
        }
    }
};
#endif

LocalFileSelection::~LocalFileSelection()
{
#ifndef __EMSCRIPTEN__
    const auto dialogs = std::exchange(m_saveDialogs, {});
    for (const auto& dialog : dialogs) {
        if (!dialog) continue;
        disconnect(dialog, nullptr, this, nullptr);
        delete dialog.data();
    }
#endif
    m_saveGenerations.clear();
    const auto ids = m_openFiles.keys();
    for (const QString& id : ids) finishFile(id);
    const auto saveIds = m_saveFiles.keys();
    for (const QString& id : saveIds) cancelSaveFile(id);
    const auto selectionIds = m_selections.keys();
    for (const QString& id : selectionIds) closeSelection(id);
#ifdef __EMSCRIPTEN__
    const auto pickerIds = m_directoryPickers.keys();
    for (const QString& id : pickerIds) {
        auto* picker = m_directoryPickers.take(id);
        delete picker;
    }
#endif
}

QString LocalFileSelection::newRequestId() const
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString LocalFileSelection::pathForUrl(const QUrl& url)
{
    if (url.isLocalFile()) return url.toLocalFile();
    // Qt 6.12 WebAssembly's file dialog returns `weblocalfile:/<id>/<name>`.
    // Its file engine looks the file up by that exact string with <name> unencoded
    // (qwasmlocalfileengine.cpp:38-54, :63-68, Qt 6.12.1), so undo QUrl's encoding or a
    // name with a space or accent is never found.
    if (url.scheme() == QLatin1String("weblocalfile"))
        return QUrl::fromPercentEncoding(url.toEncoded());
#ifdef Q_OS_ANDROID
    // Android's open picker returns a content:// document. Qt's content file engine opens it
    // for reading and reports its display name as fileName() (qfileinfo.cpp:829,
    // androidcontentfileengine.cpp:246-248, Qt 6.12.1), so the type check still sees ".jpg".
    if (url.scheme() == QLatin1String("content"))
        return url.toString(QUrl::FullyEncoded);
#endif
    return {};
}

bool LocalFileSelection::allowedFile(const QString& kind, const QString& name)
{
    return FileBundlePolicy::validUploadFilename(kind, name);
}

void LocalFileSelection::inspectFiles(const QString& requestId, const QVariantList& urls,
                                      const QString& kind)
{
    closeSelection(requestId);
    if (requestId.isEmpty() || requestId.size() > 128 || urls.isEmpty()
        || urls.size() > MaxFilesPerSelection) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("invalidSelection"));
        }, Qt::QueuedConnection);
        return;
    }
    if (kind == QLatin1String("shotZip") && urls.size() != 1) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("selectOneArchive"));
        }, Qt::QueuedConnection);
        return;
    }
    if (FileBundlePolicy::maximumUploadFiles(kind) == 1 && urls.size() != 1) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("invalidSelection"));
        }, Qt::QueuedConnection);
        return;
    }
    if (FileBundlePolicy::maximumUploadFiles(kind) == 0) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("unsupportedFileType"));
        }, Qt::QueuedConnection);
        return;
    }

#ifndef __EMSCRIPTEN__
    if (m_activeInspectionThreads >= MaxConcurrentNativeInspections) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("inspectionBusy"));
        }, Qt::QueuedConnection);
        return;
    }
#endif
    const quint64 generation = m_nextSelectionGeneration++;
    m_selectionGenerations.insert(requestId, generation);
#ifndef __EMSCRIPTEN__
    ++m_activeInspectionThreads;
    const QPointer<LocalFileSelection> guard(this);
    QCoreApplication* const app = QCoreApplication::instance();
    QThread* thread = QThread::create([guard, app, requestId, kind, urls, generation] {
        QString reason;
        QVector<SelectedFile> files = LocalFileSelection::inspectFileUrls(urls, kind, &reason);
        if (!app) return;
        QMetaObject::invokeMethod(app, [guard, requestId, kind, files, reason, generation] {
            if (guard) {
                --guard->m_activeInspectionThreads;
                guard->inspectResolvedFiles(requestId, kind, files, reason, generation);
            }
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
#else
    QString reason;
    const QVector<SelectedFile> files = inspectFileUrls(urls, kind, &reason);
    inspectResolvedFiles(requestId, kind, files, reason, generation);
#endif
}

QVector<LocalFileSelection::SelectedFile> LocalFileSelection::inspectFileUrls(
    const QVariantList& urls, const QString& kind, QString* reason)
{
    QVector<SelectedFile> files;
    const qint64 maximumFileBytes = FileBundlePolicy::maximumUploadFileBytes(kind);
    qint64 totalBytes = 0;
    for (const QVariant& item : urls) {
        const QString path = pathForUrl(item.toUrl());
        if (path.isEmpty()) { *reason = QStringLiteral("unsupportedLocation"); break; }
        const QFileInfo info(path);
        QStringList candidates;
        if (info.isDir()) {
            if (kind != QLatin1String("shotFiles") && kind != QLatin1String("profileFiles")) {
                *reason = QStringLiteral("unsupportedFileType");
                break;
            }
            QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
            int visited = 0;
            while (it.hasNext()) {
                if (visited >= MaxDirectoryEntriesVisited) {
                    *reason = QStringLiteral("directoryEntryLimit");
                    break;
                }
                const QString candidate = it.next();
                ++visited;
                if (!allowedFile(kind, QFileInfo(candidate).fileName()))
                    continue;
                candidates.append(candidate);
                if (candidates.size() > MaxFilesPerSelection) {
                    *reason = QStringLiteral("selectionFileLimit");
                    break;
                }
            }
            if (!reason->isEmpty()) break;
            if (candidates.isEmpty()) {
                *reason = QStringLiteral("noSupportedFiles");
                break;
            }
        } else {
            candidates.append(path);
        }
        for (const QString& candidate : candidates) {
            QFile file(candidate);
            if (!openForReading(file)) { *reason = QStringLiteral("cannotReadFile"); break; }
            const qint64 size = file.size();
            const QString name = displayName(candidate);
            if (size <= 0 || size > maximumFileBytes || !allowedFile(kind, name)) {
                *reason = size <= 0 || size > maximumFileBytes
                    ? QStringLiteral("fileSizeLimit") : QStringLiteral("unsupportedFileType");
                break;
            }
            totalBytes += size;
            if (totalBytes > FileBundlePolicy::maximumUploadBytes(kind)) {
                *reason = QStringLiteral("selectionSizeLimit");
                break;
            }
            files.append(SelectedFile{candidate, name, size, false});
            if (files.size() > MaxFilesPerSelection) {
                *reason = QStringLiteral("selectionFileLimit");
                break;
            }
        }
        if (!reason->isEmpty()) break;
    }
    if (!reason->isEmpty()) files.clear();
    return files;
}

void LocalFileSelection::inspectResolvedFiles(const QString& requestId, const QString& kind,
                                               const QVector<SelectedFile>& files,
                                               const QString& initialReason, quint64 generation)
{
    if (m_selectionGenerations.value(requestId) != generation) {
#ifdef __EMSCRIPTEN__
        for (const SelectedFile& file : files)
            if (file.wasmRegistered) QWasmFileEngineHandler::removeFile(file.path);
#endif
        return;
    }
    QVariantList metadata;
    QString reason = initialReason;
    if (reason.isEmpty() && (requestId.isEmpty() || requestId.size() > 128 || files.isEmpty()))
        reason = QStringLiteral("invalidSelection");
    else if (reason.isEmpty() && files.size() > MaxFilesPerSelection)
        reason = QStringLiteral("selectionFileLimit");
    else if (reason.isEmpty() && kind == QLatin1String("shotZip") && files.size() != 1)
        reason = QStringLiteral("selectOneArchive");
    else if (reason.isEmpty() && FileBundlePolicy::maximumUploadFiles(kind) == 1 && files.size() != 1)
        reason = QStringLiteral("invalidSelection");
    const qint64 maximumFileBytes = FileBundlePolicy::maximumUploadFileBytes(kind);
    qint64 total = 0;
    for (const SelectedFile& file : std::as_const(files)) {
        if (!reason.isEmpty()) break;
        if (file.path.isEmpty() || file.size <= 0 || file.size > maximumFileBytes
            || !allowedFile(kind, file.displayName)) {
            reason = QStringLiteral("invalidSelection");
            break;
        }
        total += file.size;
        if (total > FileBundlePolicy::maximumUploadBytes(kind)) {
            reason = QStringLiteral("selectionSizeLimit");
            break;
        }
        metadata.append(QVariantMap{{QStringLiteral("name"), file.displayName},
                                    {QStringLiteral("size"), file.size}});
    }
    if (!reason.isEmpty()) {
        DIAG_WARN(APP, "LocalFileSelection") << "Selection refused:" << kind << reason;
#ifdef __EMSCRIPTEN__
        for (const SelectedFile& file : files)
            if (file.wasmRegistered) QWasmFileEngineHandler::removeFile(file.path);
#endif
    }
    if (reason.isEmpty()) m_selections.insert(requestId, files);
    else metadata.clear();
    QMetaObject::invokeMethod(this, [this, requestId, metadata, reason, generation] {
        if (m_selectionGenerations.value(requestId) != generation) return;
        m_selectionGenerations.remove(requestId);
        emit inspectionCompleted(requestId, reason.isEmpty(), metadata, reason);
    }, Qt::QueuedConnection);
}

void LocalFileSelection::selectDirectory(const QString& requestId, const QString& kind)
{
#ifdef __EMSCRIPTEN__
    if (requestId.isEmpty() || requestId.size() > 128
        || (kind != QLatin1String("shotFiles") && kind != QLatin1String("profileFiles"))
        || m_directoryPickers.contains(requestId)) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit inspectionCompleted(requestId, false, {}, QStringLiteral("invalidSelection"));
        }, Qt::QueuedConnection);
        return;
    }
    closeSelection(requestId);
    const quint64 generation = m_nextSelectionGeneration++;
    m_selectionGenerations.insert(requestId, generation);
    auto* picker = new DirectoryPicker;
    const emscripten::val document = emscripten::val::global("document");
    picker->input = document.call<emscripten::val>("createElement", std::string("input"));
    picker->input.set("type", std::string("file"));
    picker->input.set("multiple", true);
    picker->input.set("webkitdirectory", true);
    picker->input.set("directory", true);
    picker->input.set("accept", kind == QLatin1String("profileFiles")
        ? std::string(".json,.tcl") : std::string(".shot"));
    picker->input.set("style", std::string("display:none"));
    m_directoryPickers.insert(requestId, picker);
    const emscripten::val input = picker->input;
    picker->changed = std::make_unique<qstdweb::EventCallback>(input, "change",
        [this, requestId, kind, generation, input, picker](emscripten::val) {
            const auto list = qstdweb::FileList(input["files"]);
            QVector<SelectedFile> files;
            QString reason;
            qint64 total = 0;
            if (list.length() > MaxDirectoryEntriesVisited)
                reason = QStringLiteral("directoryEntryLimit");
            for (int i = 0; reason.isEmpty() && i < list.length(); ++i) {
                qstdweb::File file = list[i];
                const QString name = QString::fromStdString(file.name()).left(255);
                const qint64 size = qint64(file.size());
                if (!allowedFile(kind, name)) continue;
                if (files.size() >= MaxFilesPerSelection) {
                    reason = QStringLiteral("selectionFileLimit");
                    break;
                }
                if (size <= 0 || size > MaxFileBytes) {
                    reason = QStringLiteral("fileSizeLimit");
                    break;
                }
                total += size;
                if (total > FileBundlePolicy::MaximumBundleBytes) {
                    reason = QStringLiteral("selectionSizeLimit");
                    break;
                }
                const QString path = QWasmFileEngineHandler::addFile(std::move(file));
                files.append(SelectedFile{path, name, size, true});
            }
            if (files.isEmpty() && reason.isEmpty()) reason = QStringLiteral("noSupportedFiles");
            if (!reason.isEmpty()) {
                for (const SelectedFile& file : files)
                    if (file.wasmRegistered) QWasmFileEngineHandler::removeFile(file.path);
                files.clear();
            }
            inspectResolvedFiles(requestId, kind, files, reason, generation);
            QMetaObject::invokeMethod(this, [this, requestId, picker] {
                if (m_directoryPickers.value(requestId) == picker) {
                    m_directoryPickers.remove(requestId);
                    delete picker;
                }
            }, Qt::QueuedConnection);
        });
    picker->cancelled = std::make_unique<qstdweb::EventCallback>(input, "cancel",
        [this, requestId, generation, picker](emscripten::val) {
            QMetaObject::invokeMethod(this, [this, requestId, generation, picker] {
                if (m_selectionGenerations.value(requestId) == generation) {
                    m_selectionGenerations.remove(requestId);
                    emit inspectionCompleted(requestId, false, {}, QStringLiteral("cancelled"));
                }
                if (m_directoryPickers.value(requestId) == picker) {
                    m_directoryPickers.remove(requestId);
                    delete picker;
                }
            }, Qt::QueuedConnection);
        });
    const emscripten::val body = document["body"];
    body.call<void>("appendChild", input);
    input.call<void>("click");
#else
    Q_UNUSED(kind)
    QMetaObject::invokeMethod(this, [this, requestId] {
        emit inspectionCompleted(requestId, false, {}, QStringLiteral("directoryPickerUnavailable"));
    }, Qt::QueuedConnection);
#endif
}

void LocalFileSelection::openSelectedFile(const QString& selectionId, int fileIndex,
                                          const QString& readerId)
{
    const auto it = m_selections.constFind(selectionId);
    if (it == m_selections.cend() || fileIndex < 0 || fileIndex >= it->size()) {
        QMetaObject::invokeMethod(this, [this, readerId] {
            emit fileOpened(readerId, false, {}, 0, QStringLiteral("invalidSelection"));
        }, Qt::QueuedConnection);
        return;
    }
    const SelectedFile& selected = it->at(fileIndex);
    // A picker URL must retain its scheme when reopened for chunked upload.
    const QUrl selectedUrl = selected.wasmRegistered || isBrowserPath(selected.path)
#ifdef Q_OS_ANDROID
        || selected.path.startsWith(QStringLiteral("content://"))
#endif
        ? QUrl(selected.path) : QUrl::fromLocalFile(selected.path);
    openFileWithLimit(readerId, selectedUrl, selected.size);
}

void LocalFileSelection::closeSelection(const QString& selectionId)
{
    m_selectionGenerations.remove(selectionId);
    const auto files = m_selections.take(selectionId);
#ifdef __EMSCRIPTEN__
    for (const SelectedFile& file : files)
        if (file.wasmRegistered) QWasmFileEngineHandler::removeFile(file.path);
    auto* picker = m_directoryPickers.take(selectionId);
    delete picker;
#else
    Q_UNUSED(files)
#endif
}

void LocalFileSelection::openFile(const QString& requestId, const QUrl& url)
{
    openFileWithLimit(requestId, url, MaxFileBytes);
}

void LocalFileSelection::openFileWithLimit(const QString& requestId, const QUrl& url,
                                         qint64 maximumBytes)
{
    if (requestId.isEmpty() || m_openFiles.contains(requestId)
        || m_openFiles.size() >= MaxOpenFiles) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit fileOpened(requestId, false, {}, 0, QStringLiteral("tooManyOpenFiles"));
        }, Qt::QueuedConnection);
        return;
    }
    const QString path = pathForUrl(url);
    auto* file = path.isEmpty() ? nullptr : new QFile(path, this);
    const bool ok = file && openForReading(*file) && file->size() > 0
        && file->size() <= maximumBytes;
    if (!ok) {
        if (file) { file->close(); file->deleteLater(); }
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit fileOpened(requestId, false, {}, 0, QStringLiteral("cannotReadFile"));
        }, Qt::QueuedConnection);
        return;
    }
    m_openFiles.insert(requestId, OpenFile{file, 0, -1, 0});
    const QString name = displayName(path);
    const qint64 size = file->size();
    QMetaObject::invokeMethod(this, [this, requestId, name, size] {
        emit fileOpened(requestId, true, name, size, {});
    }, Qt::QueuedConnection);
}

void LocalFileSelection::readNextChunk(const QString& requestId)
{
    auto it = m_openFiles.find(requestId);
    if (it == m_openFiles.end() || !it->file || it->pendingOffset >= 0) {
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit chunkReady(requestId, 0, {}, false, QStringLiteral("invalidReaderState"));
        }, Qt::QueuedConnection);
        return;
    }
    const qint64 offset = it->nextOffset;
#ifdef __EMSCRIPTEN__
    const QString path = it->file->fileName();
    if (isBrowserPath(path)) {
        const qint64 length = qMin<qint64>(ChunkBytes, it->file->size() - offset);
        if (length <= 0) {
            QMetaObject::invokeMethod(this, [this, requestId, offset] {
                emit chunkReady(requestId, offset, {}, false, QStringLiteral("readFailed"));
            }, Qt::QueuedConnection);
            return;
        }

        // Qt 6.12's QWasmFileEngine wraps the selected File in BlobIODevice;
        // qstdweb.cpp:695-703 reads it via arrayBuffer_sync(), which suspends
        // the main thread. Use the registered File and an asynchronous Blob
        // slice instead (qtbase/src/corelib/platform/wasm/qwasmlocalfileengine.cpp:109-111).
        QWasmFileEngineHandler fileEngineHandler;
        const qstdweb::File browserFile = fileEngineHandler.getFile(path);
        const emscripten::val browserFileValue = browserFile.val();
        if (browserFileValue.isUndefined() || browserFileValue.isNull()
            || browserFile.size() != static_cast<uint64_t>(it->file->size())) {
            QMetaObject::invokeMethod(this, [this, requestId, offset] {
                emit chunkReady(requestId, offset, {}, false, QStringLiteral("readFailed"));
            }, Qt::QueuedConnection);
            return;
        }

        it->pendingOffset = offset;
        it->pendingSize = 0;
        const bool last = offset + length >= it->file->size();
        const QPointer<LocalFileSelection> owner(this);
        const QPointer<QFile> file(it->file);
        const auto isCurrent = [owner, file, requestId, offset] {
            if (!owner || !file) return false;
            const auto current = owner->m_openFiles.constFind(requestId);
            return current != owner->m_openFiles.cend() && current->file == file
                && current->pendingOffset == offset;
        };
        const qstdweb::Blob slice = browserFile.slice(offset, offset + length);
        qstdweb::Promise::make(slice.val(), QStringLiteral("arrayBuffer"), {
            .thenFunc = [owner, file, requestId, offset, length, last, isCurrent]
                        (emscripten::val arrayBuffer) {
                if (!isCurrent()) return;
                const qstdweb::ArrayBuffer buffer(arrayBuffer);
                if (buffer.byteLength() != static_cast<uint32_t>(length)) {
                    emit owner->chunkReady(requestId, offset, {}, false,
                                           QStringLiteral("readFailed"));
                    return;
                }
                const QByteArray data = qstdweb::Uint8Array(buffer).copyToQByteArray();
                auto current = owner->m_openFiles.find(requestId);
                if (current == owner->m_openFiles.end() || current->file != file
                    || current->pendingOffset != offset) return;
                current->pendingSize = data.size();
                emit owner->chunkReady(requestId, offset, data, last, {});
            },
            .catchFunc = [owner, requestId, offset, isCurrent](emscripten::val) {
                if (!isCurrent()) return;
                emit owner->chunkReady(requestId, offset, {}, false,
                                       QStringLiteral("readFailed"));
            }
        });
        return;
    }
#endif
    const QByteArray data = it->file->read(ChunkBytes);
    const bool ok = !data.isEmpty() || it->file->atEnd();
    if (!ok || data.size() > ChunkBytes) {
        QMetaObject::invokeMethod(this, [this, requestId, offset] {
            emit chunkReady(requestId, offset, {}, false, QStringLiteral("readFailed"));
        }, Qt::QueuedConnection);
        return;
    }
    it->pendingOffset = offset;
    it->pendingSize = data.size();
    const bool last = it->file->atEnd();
    QMetaObject::invokeMethod(this, [this, requestId, offset, data, last] {
        emit chunkReady(requestId, offset, data, last, {});
    }, Qt::QueuedConnection);
}

void LocalFileSelection::acknowledgeChunk(const QString& requestId)
{
    auto it = m_openFiles.find(requestId);
    if (it == m_openFiles.end() || it->pendingOffset < 0 || it->pendingSize <= 0) return;
    it->nextOffset += it->pendingSize;
    it->pendingOffset = -1;
    it->pendingSize = 0;
}

void LocalFileSelection::closeFile(const QString& requestId) { finishFile(requestId); }

bool LocalFileSelection::beginSaveFile(const QString& requestId, const QString& displayName,
                                       qint64 totalBytes, const QString& mimeType, const QString& filter,
                                       bool downloadToDefaultLocation)
{
    Q_UNUSED(downloadToDefaultLocation)
    const QString safeName = QFileInfo(displayName).fileName();
    if (requestId.trimmed().isEmpty() || requestId.size() > 128 || safeName.isEmpty()
        || safeName.size() > 128 || safeName.contains(QChar::Null)
        || !validSaveFormat(safeName, totalBytes, mimeType, filter)
        || totalBytes <= 0 || totalBytes > MaxDownloadBytes
        || !m_saveGenerations.isEmpty() || !m_saveFiles.isEmpty())
        return false;

    const quint64 generation = m_nextSaveGeneration++;
    m_saveGenerations.insert(requestId, generation);
#ifdef __EMSCRIPTEN__
    m_saveFiles.insert(requestId, SaveFile{safeName, mimeType, totalBytes, 0,
                                        std::make_shared<BrowserParts>(), nullptr});
    queueSaveFileReady(requestId, generation, true, {});
    return true;
#else
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    if (downloadToDefaultLocation) {
        const bool ready = beginDownloadInDirectory(requestId, safeName, totalBytes,
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), mimeType, filter);
        queueSaveFileReady(requestId, generation, ready,
                           ready ? QString() : QStringLiteral("saveFailed"));
        return true;
    }
#endif
    const QPointer<QWindow> ownerWindow = QGuiApplication::focusWindow();
    auto* dialog = new QFileDialog(QApplication::activeWindow(),
        mimeType == QLatin1String("application/json") ? tr("Save JSON file")
            : mimeType == QLatin1String("text/plain") ? tr("Save text file") : tr("Save ZIP archive"),
        safeName, mimeType == QLatin1String("application/json") ? tr("JSON files (*.json)")
            : filter == QLatin1String("Text files (*.txt)") ? tr("Text files (*.txt)")
            : mimeType == QLatin1String("text/plain") ? tr("Log files (*.log)") : tr("ZIP archives (*.zip)"));
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setFileMode(QFileDialog::AnyFile);
    dialog->setWindowModality(Qt::WindowModal);
    m_saveDialogs.insert(requestId, dialog);
    const auto complete = [this, requestId, generation, dialog, safeName, totalBytes, mimeType, filter](bool accepted) {
        if (m_saveGenerations.value(requestId) != generation || m_saveDialogs.value(requestId) != dialog)
            return;
        m_saveDialogs.remove(requestId);
        const QString path = accepted ? dialog->selectedFiles().value(0) : QString();
        dialog->deleteLater();
        const bool ready = accepted && !path.isEmpty()
            && beginSaveFileAtPath(requestId, safeName, totalBytes, path, mimeType, filter);
        if (accepted && !ready && isPickerDocument(path))
            QFile::remove(path);
        queueSaveFileReady(requestId, generation, ready,
            ready ? QString() : accepted ? QStringLiteral("saveFailed") : QStringLiteral("saveCancelled"));
    };
    connect(dialog, &QDialog::accepted, this, [complete] { complete(true); });
    connect(dialog, &QDialog::rejected, this, [complete] { complete(false); });
    connect(dialog, &QObject::destroyed, this, [this, requestId, generation] {
        if (m_saveGenerations.value(requestId) != generation || !m_saveDialogs.contains(requestId)) return;
        m_saveDialogs.remove(requestId);
        queueSaveFileReady(requestId, generation, false, QStringLiteral("saveCancelled"));
    });
    // QDialog::open() shows asynchronously without exec()'s nested event loop
    // (Qt 6.12 qtbase/src/widgets/dialogs/qdialog.cpp:522-539,552-556).
    QMetaObject::invokeMethod(this, [this, requestId, generation, pendingDialog = QPointer<QFileDialog>(dialog), ownerWindow] {
        if (!pendingDialog || m_saveGenerations.value(requestId) != generation || m_saveDialogs.value(requestId) != pendingDialog)
            return;
        pendingDialog->winId();
        if (ownerWindow && pendingDialog->windowHandle() && pendingDialog->windowHandle() != ownerWindow.data())
            pendingDialog->windowHandle()->setTransientParent(ownerWindow.data());
        pendingDialog->open();
    }, Qt::QueuedConnection);
    return true;
#endif
}

void LocalFileSelection::queueSaveFileReady(const QString& requestId, quint64 generation,
                                            bool success, const QString& reason)
{
    QMetaObject::invokeMethod(this, [this, requestId, generation, success, reason] {
        if (m_saveGenerations.value(requestId) != generation) return;
        if (!success) m_saveGenerations.remove(requestId);
        emit saveFileReady(requestId, success, reason);
    }, Qt::QueuedConnection);
}

bool LocalFileSelection::beginSaveFileAtPath(const QString& requestId,
                                             const QString& safeName,
                                             qint64 totalBytes,
                                             const QString& path,
                                             const QString& mimeType, const QString& filter)
{
#ifdef __EMSCRIPTEN__
    Q_UNUSED(requestId);
    Q_UNUSED(safeName);
    Q_UNUSED(totalBytes);
    Q_UNUSED(path);
    Q_UNUSED(mimeType);
    Q_UNUSED(filter);
    return false;
#else
    if (requestId.trimmed().isEmpty() || requestId.size() > 128
        || safeName.isEmpty() || safeName.size() > 128
        || QFileInfo(safeName).fileName() != safeName
        || !validSaveFormat(safeName, totalBytes, mimeType, filter)
        || path.isEmpty() || totalBytes <= 0 || totalBytes > MaxDownloadBytes
        || m_saveFiles.size() >= 1 || m_saveFiles.contains(requestId))
        return false;
    auto* output = new QSaveFile(path, this);
    // Local paths keep QSaveFile's atomic write-then-rename.
    const bool pickerDocument = isPickerDocument(path);
    output->setDirectWriteFallback(pickerDocument);
    if (!output->open(QIODevice::WriteOnly)) {
        output->deleteLater();
        return false;
    }
    m_saveFiles.insert(requestId, SaveFile{safeName, mimeType, totalBytes, 0, {}, output,
                                           pickerDocument ? path : QString()});
    return true;
#endif
}

#ifndef __EMSCRIPTEN__
bool LocalFileSelection::beginDownloadInDirectory(const QString& requestId, const QString& safeName,
                                                  qint64 totalBytes, const QString& directory,
                                                  const QString& mimeType, const QString& filter)
{
    if (directory.isEmpty() || QFileInfo(safeName).fileName() != safeName
        || !validSaveFormat(safeName, totalBytes, mimeType, filter)
        || !QDir().mkpath(directory))
        return false;
    const QFileInfo name(safeName);
    for (int index = 0; ; ++index) {
        const QString numberedName = index == 0 ? safeName
            : name.completeBaseName() + QStringLiteral(" (%1).").arg(index) + name.suffix();
        const QString path = QDir(directory).filePath(numberedName);
        QFile reservation(path);
        if (!reservation.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (QFileInfo::exists(path)) continue;
            return false;
        }
        reservation.close();
        if (!beginSaveFileAtPath(requestId, safeName, totalBytes, path, mimeType, filter)) {
            reservation.remove();
            return false;
        }
        m_saveFiles[requestId].reservedPath = path;
        return true;
    }
}
#endif

bool LocalFileSelection::appendSaveFileChunk(const QString& requestId, qint64 offset,
                                             const QByteArray& bytes)
{
    auto it = m_saveFiles.find(requestId);
    if (it == m_saveFiles.end() || bytes.isEmpty() || bytes.size() > ChunkBytes
        || offset != it->offset || offset + bytes.size() > it->expectedSize)
        return false;
#ifdef __EMSCRIPTEN__
    if (!it->browserParts || !it->browserParts->append(bytes)) return false;
#else
    if (!it->nativeFile || it->nativeFile->write(bytes) != bytes.size())
        return false;
#endif
    it->offset += bytes.size();
    return true;
}

bool LocalFileSelection::finishSaveFile(const QString& requestId)
{
    auto it = m_saveFiles.find(requestId);
    if (it == m_saveFiles.end() || it->offset != it->expectedSize)
        return false;
    const SaveFile save = it.value();
    m_saveFiles.erase(it);
    m_saveGenerations.remove(requestId);
#ifdef __EMSCRIPTEN__
    return save.browserParts && save.browserParts->save(save.displayName, save.mimeType);
#else
    if (!save.nativeFile) return false;
    const bool success = save.nativeFile->commit();
    if (!success && !save.reservedPath.isEmpty()) QFile::remove(save.reservedPath);
    save.nativeFile->deleteLater();
    return success;
#endif
}

void LocalFileSelection::cancelSaveFile(const QString& requestId)
{
    m_saveGenerations.remove(requestId);
#ifndef __EMSCRIPTEN__
    if (auto dialog = m_saveDialogs.take(requestId)) {
        disconnect(dialog, nullptr, this, nullptr);
        dialog->reject();
        dialog->deleteLater();
    }
#endif
    auto it = m_saveFiles.find(requestId);
    if (it == m_saveFiles.end()) return;
    if (it->nativeFile) {
        it->nativeFile->cancelWriting();
        it->nativeFile->deleteLater();
    }
    if (!it->reservedPath.isEmpty()) QFile::remove(it->reservedPath);
    m_saveFiles.erase(it);
}

void LocalFileSelection::finishFile(const QString& requestId)
{
    auto it = m_openFiles.find(requestId);
    if (it == m_openFiles.end()) return;
    if (it->file) { it->file->close(); it->file->deleteLater(); }
    m_openFiles.erase(it);
}
