#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonObject>
#include <QJsonArray>
#include <QImage>
#include <QSet>

class Settings;

/**
 * Library entries are stored as individual JSON files in <AppDataLocation>/library/.
 * An index file (library/index.json) caches metadata for fast startup.
 *
 * Four entry types:
 *   - "item":   A single layout widget (custom, temperature, etc.)
 *   - "zone":   A complete zone configuration (all items + Y offset)
 *   - "layout": An entire layout (all zones + offsets, optionally with theme)
 *   - "theme":  A color/font theme (colors + fonts + name)
 */
class WidgetLibrary : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    Q_PROPERTY(int count READ count NOTIFY entriesChanged)
    Q_PROPERTY(QString selectedEntryId READ selectedEntryId WRITE setSelectedEntryId NOTIFY selectedEntryIdChanged)

public:
    explicit WidgetLibrary(Settings* settings, QObject* parent = nullptr);

    QVariantList entries() const;
    // Metadata and origin-relative thumbnail routes suitable for QtRO/HTTP clients.
    // Never includes local filesystem paths.
    QVariantList entriesForRemote() const;
    QVariantMap entryForRemote(const QString& entryId) const;
    int count() const;
    QString selectedEntryId() const;
    void setSelectedEntryId(const QString& id);

    // Save from current layout to library
    Q_INVOKABLE QString addItemFromLayout(const QString& itemId);
    Q_INVOKABLE QString addZoneFromLayout(const QString& zoneName);
    Q_INVOKABLE QString addCurrentLayout(bool includeTheme = false);

    // Save/apply standalone theme entries
    Q_INVOKABLE QString addCurrentTheme(const QString& name = QString());
    Q_INVOKABLE bool applyThemeEntry(const QString& entryId);

    // Manage library entries
    Q_INVOKABLE bool removeEntry(const QString& entryId);
    Q_INVOKABLE QVariantMap getEntry(const QString& entryId) const;
    Q_INVOKABLE QVariantMap getEntryData(const QString& entryId) const;

    // Apply a library entry to the active layout, in one write. Each returns an empty string,
    // or LibraryService's reason code with the layout unchanged.
    QString applyItem(const QString& entryId, const QString& targetZone);
    QString applyZone(const QString& entryId, const QString& targetZone);
    QString applyLayout(const QString& entryId, bool applyTheme = false);

    // Theme thumbnail generation (color palette grid)
    Q_INVOKABLE void generateThemeThumbnail(const QString& entryId);

    // Thumbnail management
    Q_INVOKABLE void saveThumbnail(const QString& entryId, const QImage& image);
    Q_INVOKABLE void saveThumbnailCompact(const QString& entryId, const QImage& image);
    Q_INVOKABLE QString thumbnailPath(const QString& entryId) const;
    Q_INVOKABLE QString thumbnailCompactPath(const QString& entryId) const;
    Q_INVOKABLE bool hasThumbnail(const QString& entryId) const;
    Q_INVOKABLE bool hasThumbnailCompact(const QString& entryId) const;

signals:
    void entriesChanged();
    void selectedEntryIdChanged();
    void entryAdded(const QString& entryId);
    void thumbnailSaved(const QString& entryId);

private:
    QString libraryPath() const;
    QString thumbnailsPath() const;
    void ensureDirectories();
    void loadIndex();
    void saveIndex();
    void rebuildIndex();
    QString saveEntryFile(const QJsonObject& entry);
    QJsonObject readEntryFile(const QString& entryId) const;
    bool deleteEntryFile(const QString& entryId);
    QJsonObject buildEnvelope(const QString& type, const QJsonObject& data) const;

    QString commitLayout(const QString& layoutJson);

    void populateThumbnailCache();

    Settings* m_settings;
    QVariantList m_index;
    QString m_selectedEntryId;
    QSet<QString> m_thumbExists;         // entry IDs with full thumbnail
    QSet<QString> m_thumbCompactExists;  // entry IDs with compact thumbnail
};
