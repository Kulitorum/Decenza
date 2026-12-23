#pragma once

#include <QObject>
#include "appsettings.h"
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonArray>
#include <QJsonObject>
#include <QPair>
#include <QVector>

class SettingsNetwork : public QObject {
    Q_OBJECT

    // Saved searches & shot history sort
    Q_PROPERTY(QStringList savedSearches READ savedSearches WRITE setSavedSearches NOTIFY savedSearchesChanged FINAL)
    Q_PROPERTY(QString shotHistorySortField READ shotHistorySortField WRITE setShotHistorySortField NOTIFY shotHistorySortFieldChanged FINAL)
    Q_PROPERTY(QString shotHistorySortDirection READ shotHistorySortDirection WRITE setShotHistorySortDirection NOTIFY shotHistorySortDirectionChanged FINAL)

    // Recipes page sort (recipe-list-organization)
    Q_PROPERTY(QString recipeSortField READ recipeSortField WRITE setRecipeSortField NOTIFY recipeSortFieldChanged FINAL)
    Q_PROPERTY(QString recipeSortDirection READ recipeSortDirection WRITE setRecipeSortDirection NOTIFY recipeSortDirectionChanged FINAL)

    // Beans page sort
    Q_PROPERTY(QString bagSortField READ bagSortField WRITE setBagSortField NOTIFY bagSortFieldChanged FINAL)
    Q_PROPERTY(QString bagSortDirection READ bagSortDirection WRITE setBagSortDirection NOTIFY bagSortDirectionChanged FINAL)

    // Shot server (HTTP API)
    Q_PROPERTY(bool shotServerEnabled READ shotServerEnabled WRITE setShotServerEnabled NOTIFY shotServerEnabledChanged FINAL)
    Q_PROPERTY(int shotServerPort READ shotServerPort WRITE setShotServerPort NOTIFY shotServerPortChanged FINAL)
    Q_PROPERTY(bool webSecurityEnabled READ webSecurityEnabled WRITE setWebSecurityEnabled NOTIFY webSecurityEnabledChanged FINAL)
    // The web interface through the embedded Tailscale Funnel, with its own
    // capability token (separate from the MCP connector's).
    Q_PROPERTY(bool remoteWebEnabled READ remoteWebEnabled WRITE setRemoteWebEnabled NOTIFY remoteWebEnabledChanged FINAL)
    Q_PROPERTY(QString remoteWebToken READ remoteWebToken NOTIFY remoteWebTokenChanged FINAL)

    Q_PROPERTY(double autoFavoriteGraphHeight READ autoFavoriteGraphHeight WRITE setAutoFavoriteGraphHeight NOTIFY autoFavoriteGraphHeightChanged FINAL)

    // Auto-favorites
    Q_PROPERTY(QString autoFavoritesGroupBy READ autoFavoritesGroupBy WRITE setAutoFavoritesGroupBy NOTIFY autoFavoritesGroupByChanged FINAL)
    Q_PROPERTY(int autoFavoritesMaxItems READ autoFavoritesMaxItems WRITE setAutoFavoritesMaxItems NOTIFY autoFavoritesMaxItemsChanged FINAL)
    Q_PROPERTY(bool autoFavoritesOpenBrewSettings READ autoFavoritesOpenBrewSettings WRITE setAutoFavoritesOpenBrewSettings NOTIFY autoFavoritesOpenBrewSettingsChanged FINAL)
    Q_PROPERTY(bool autoFavoritesHideUnrated READ autoFavoritesHideUnrated WRITE setAutoFavoritesHideUnrated NOTIFY autoFavoritesHideUnratedChanged FINAL)

    // Shot export
    Q_PROPERTY(bool exportShotsToFile READ exportShotsToFile WRITE setExportShotsToFile NOTIFY exportShotsToFileChanged FINAL)

    // Layout configuration
    Q_PROPERTY(QString layoutConfiguration READ layoutConfiguration WRITE setLayoutConfiguration NOTIFY layoutConfigurationChanged FINAL)

    // Discuss Shot URLs
    Q_PROPERTY(int discussShotApp READ discussShotApp WRITE setDiscussShotApp NOTIFY discussShotAppChanged FINAL)
    Q_PROPERTY(QString discussShotCustomUrl READ discussShotCustomUrl WRITE setDiscussShotCustomUrl NOTIFY discussShotCustomUrlChanged FINAL)
    Q_PROPERTY(QString claudeRcSessionUrl READ claudeRcSessionUrl WRITE setClaudeRcSessionUrl NOTIFY claudeRcSessionUrlChanged FINAL)
    Q_PROPERTY(int discussAppNone READ discussAppNone CONSTANT FINAL)
    Q_PROPERTY(int discussAppClaudeDesktop READ discussAppClaudeDesktop CONSTANT FINAL)

public:
    explicit SettingsNetwork(QObject* parent = nullptr);
    // Detached layout preview: layout mutators neither persist nor publish.
    explicit SettingsNetwork(const QJsonObject& layoutPreview, QObject* parent = nullptr);

    int discussAppNone() const { return 6; }
    int discussAppClaudeDesktop() const { return 7; }
    // The Claude apps and ChatGPT read it through a live remote connector, Claude
    // Desktop through the local server; any other app gets it on the clipboard.
    static bool discussAppReadsShot(int app, bool localMcpServing, bool remoteConnectorLive);

    // Saved searches
    QStringList savedSearches() const;
    void setSavedSearches(const QStringList& searches);
    Q_INVOKABLE void addSavedSearch(const QString& search);
    Q_INVOKABLE void removeSavedSearch(const QString& search);

    // Shot history sort
    QString shotHistorySortField() const;
    void setShotHistorySortField(const QString& field);
    QString shotHistorySortDirection() const;
    void setShotHistorySortDirection(const QString& direction);

    // Recipes page sort
    QString recipeSortField() const;
    void setRecipeSortField(const QString& field);
    QString recipeSortDirection() const;
    void setRecipeSortDirection(const QString& direction);

    // Beans page sort
    QString bagSortField() const;
    void setBagSortField(const QString& field);
    QString bagSortDirection() const;
    void setBagSortDirection(const QString& direction);

    // Shot server
    bool shotServerEnabled() const;
    void setShotServerEnabled(bool enabled);
    int shotServerPort() const;
    void setShotServerPort(int port);
    bool webSecurityEnabled() const;
    void setWebSecurityEnabled(bool enabled);
    bool remoteWebEnabled() const;
    void setRemoteWebEnabled(bool enabled);
    // Generated on first read; rotation replaces it (the old URL stops working).
    QString remoteWebToken() const;
    void rotateRemoteWebToken();

    // Auto-favorites
    double autoFavoriteGraphHeight() const;
    void setAutoFavoriteGraphHeight(double height);
    QString autoFavoritesGroupBy() const;
    void setAutoFavoritesGroupBy(const QString& groupBy);
    int autoFavoritesMaxItems() const;
    void setAutoFavoritesMaxItems(int maxItems);
    bool autoFavoritesOpenBrewSettings() const;
    void setAutoFavoritesOpenBrewSettings(bool open);
    bool autoFavoritesHideUnrated() const;
    void setAutoFavoritesHideUnrated(bool hide);

    // Shot export
    bool exportShotsToFile() const;
    void setExportShotsToFile(bool enabled);

    // Discuss Shot
    int discussShotApp() const;
    void setDiscussShotApp(int app);
    QString discussShotCustomUrl() const;
    void setDiscussShotCustomUrl(const QString& url);
    QString claudeRcSessionUrl() const;
    void setClaudeRcSessionUrl(const QString& url);
    Q_INVOKABLE QString discussShotUrl() const;

    // mDNS resilience. Keyed by bare hostname (no "wifi:" prefix); empty means
    // no entry, so resolve the hostname.
    Q_INVOKABLE QString wifiScaleIp(const QString& hostname) const;
    Q_INVOKABLE void setWifiScaleIp(const QString& hostname, const QString& ip);

    // Layout configuration (dynamic IdlePage layout)
    // LayoutService cannot publish a larger one, so every editing path must refuse it.
    static constexpr qsizetype MaximumLayoutBytes = 256 * 1024;
    QString layoutConfiguration() const;
    void setLayoutConfiguration(const QString& json);
    Q_INVOKABLE QVariantList getZoneItems(const QString& zoneName) const;
    Q_INVOKABLE void moveItem(const QString& itemId, const QString& fromZone, const QString& toZone, int toIndex);
    Q_INVOKABLE void addItem(const QString& type, const QString& zone, int index = -1);
    Q_INVOKABLE void removeItem(const QString& itemId, const QString& zone);
    Q_INVOKABLE void reorderItem(const QString& zoneName, int fromIndex, int toIndex);
    Q_INVOKABLE void resetLayoutToDefault();
    Q_INVOKABLE int getZoneYOffset(const QString& zoneName) const;
    Q_INVOKABLE void setZoneYOffset(const QString& zoneName, int offset);
    Q_INVOKABLE double getZoneScale(const QString& zoneName) const;
    Q_INVOKABLE void setZoneScale(const QString& zoneName, double scale);
    // composable-brew-bar. Keys: "distribution", "alignment", "style".
    Q_INVOKABLE QString getZoneOption(const QString& zoneName, const QString& key, const QString& defaultValue) const;
    Q_INVOKABLE void setZoneOption(const QString& zoneName, const QString& key, const QString& value);
    // Used by "populate from preset".
    Q_INVOKABLE void setZoneItems(const QString& zoneName, const QVariantList& items);
    // Items and options land in one save and one layoutConfigurationChanged.
    void applyZonePreset(const QString& zoneName, const QVariantList& items,
                         const QVariantMap& options);
    Q_INVOKABLE void resetZoneToDefault(const QString& zoneName);
    // A "settings" item, or a "custom" one navigating to settings; otherwise adds
    // a settings widget to bottomRight. Called by both layout editors.
    Q_INVOKABLE void ensureSettingsAccessible();

    // False when the value is unstorable or itemId no longer exists (e.g. deleted
    // from another device while an editor was open); callers should surface it.
    Q_INVOKABLE bool setItemProperty(const QString& itemId, const QString& key, const QVariant& value);
    // Array values from QML must use this: the engine converts a JS array for a
    // typed parameter, but hands a QVariant one a wrapped QJSValue, which would
    // store as null (setItemProperty refuses it).
    Q_INVOKABLE bool setItemPropertyList(const QString& itemId, const QString& key, const QVariantList& value);
    // One persisted layout revision, for LayoutService's multi-field popups.
    Q_INVOKABLE bool setItemProperties(const QString& itemId, const QVariantMap& properties);
    Q_INVOKABLE QVariantMap getItemProperties(const QString& itemId) const;

    Q_INVOKABLE static bool typeHasOptions(const QString& type);
    Q_INVOKABLE static QStringList optionKeysForType(const QString& type);
    Q_INVOKABLE static QString defaultDisplayModeForType(const QString& type);
    Q_INVOKABLE static QVariantMap sleepOptionDefaults();

    Q_INVOKABLE static QVariantList widgetCatalog();
    Q_INVOKABLE static QVariantMap widgetChipNames();
    Q_INVOKABLE static QVariantList widgetCategoryNames();
    Q_INVOKABLE static QVariantList layoutActionCatalog();
    // Includes ids no longer offered in the picker, or a stored legacy action
    // renders as its raw id.
    Q_INVOKABLE static QVariantMap layoutActionLabels();
    // Empty for types that open their page on tap and may override both gestures.
    // Both editors derive the lock and label from this (layout-widget-gesture-overrides).
    Q_INVOKABLE static QString gestureReservedActionForType(const QString& type);
    Q_INVOKABLE static bool typeSupportsGestureOverrides(const QString& type);

    // TranslationManager's completeness scan parses QML SOURCE only, so without
    // this a C++ catalog key is missing until its screen is opened, and a bulk
    // translation run before that leaves it English in every locale.
    static QVector<QPair<QString, QString>> layoutCatalogTranslationStrings();
    // Its type has options, or it carries a property beyond type/id. Gates
    // remove-confirmation.
    Q_INVOKABLE bool itemIsConfigured(const QString& itemId) const;

signals:
    void savedSearchesChanged();
    void shotHistorySortFieldChanged();
    void shotHistorySortDirectionChanged();
    void recipeSortFieldChanged();
    void recipeSortDirectionChanged();
    void bagSortFieldChanged();
    void bagSortDirectionChanged();
    void shotServerEnabledChanged();
    void shotServerPortChanged();
    void webSecurityEnabledChanged();
    void remoteWebEnabledChanged();
    void remoteWebTokenChanged();
    void autoFavoriteGraphHeightChanged();
    void autoFavoritesGroupByChanged();
    void autoFavoritesMaxItemsChanged();
    void autoFavoritesOpenBrewSettingsChanged();
    void autoFavoritesHideUnratedChanged();
    void exportShotsToFileChanged();
    void discussShotAppChanged();
    void discussShotCustomUrlChanged();
    void claudeRcSessionUrlChanged();
    void layoutConfigurationChanged();

private:
    QString defaultLayoutJson() const;
    QJsonObject getLayoutObject() const;
    void saveLayoutObject(const QJsonObject& layout);
    QString generateItemId(const QString& type) const;
    void invalidateLayoutCache();

    mutable AppSettings m_settings;
    mutable QJsonObject m_layoutCache;
    mutable QString m_layoutJsonCache;
    mutable bool m_layoutCacheValid = false;
    bool m_layoutPreview = false;
};
