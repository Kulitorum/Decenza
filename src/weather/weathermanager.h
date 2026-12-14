#pragma once

#include "core/logcollapse.h"
#include <QObject>
#include <QTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QDateTime>
#include <QVariantList>

class LocationProvider;

struct HourlyForecast {
    QDateTime time;
    double temperature = 0.0;             // Celsius
    double apparentTemperature = 0.0;     // Celsius (feels like)
    int relativeHumidity = 0;             // %
    double windSpeed = 0.0;               // km/h
    int windDirection = 0;                // degrees (0-360)
    double precipitation = 0.0;           // mm
    int precipitationProbability = 0;     // %
    int weatherCode = -1;                 // WMO standard code (0-99)
    double cloudCover = 0.0;              // %
    double uvIndex = 0.0;
    bool isDaytime = true;

    QVariantMap toVariantMap() const;
};

enum class WeatherProvider {
    None,
    OpenMeteo,
    NWS,        // US National Weather Service
    MetNorway   // Norwegian Meteorological Institute (yr.no)
};

class WeatherManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool valid READ valid NOTIFY weatherChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString provider READ providerName NOTIFY weatherChanged)
    Q_PROPERTY(QString locationName READ locationName NOTIFY weatherChanged)
    Q_PROPERTY(QVariantList hourlyForecast READ hourlyForecast NOTIFY weatherChanged)
    Q_PROPERTY(bool useImperialUnits READ useImperialUnits NOTIFY weatherChanged)


public:
    explicit WeatherManager(QNetworkAccessManager* networkManager, QObject* parent = nullptr);

    void setLocationProvider(LocationProvider* provider);

    // Call after engine.load() returns; fetches requested earlier run then.
    void setQmlReady();

    bool valid() const { return m_valid; }
    bool loading() const { return m_loading; }
    QString providerName() const;
    QString locationName() const { return m_locationName; }
    QVariantList hourlyForecast() const;
    bool useImperialUnits() const;


    Q_INVOKABLE void refresh();

    static QString weatherDescription(int wmoCode);
    static QString weatherIconName(int wmoCode);

signals:
    void weatherChanged();
    void loadingChanged();

private slots:
    void onLocationChanged();
    void onRefreshTimer();

private:
    // The two periodic fetch lines, collapsed: byte-identical between fetches, 125
    // occurrences each in one submitted log. No flush: this manager lives as long as the
    // process. A moved location or switched provider changes the text and logs at once.
    LogCollapse m_fetchLog{LogCollapse::kChangesOnly};
    LogCollapse m_sunTimesLog{LogCollapse::kChangesOnly};
    bool m_sunTimesFailed = false;  // the last result was a failure; the recovery logs at INFO
    LogCollapse m_forecastLog{LogCollapse::kChangesOnly};
    void logForecastResult(const QString& message, bool failed);

    WeatherProvider selectProvider() const;

    void fetchWeather();
    void fetchFromOpenMeteo(double lat, double lon);
    void fetchFromNWS(double lat, double lon);
    void fetchFromMetNorway(double lat, double lon);

    // NWS two-step: first resolve grid point, then fetch hourly forecast
    void fetchNWSHourlyFromGridUrl(const QString& forecastHourlyUrl);

    QList<HourlyForecast> parseOpenMeteoResponse(const QJsonDocument& doc);
    QList<HourlyForecast> parseNWSResponse(const QJsonDocument& doc);
    QList<HourlyForecast> parseMetNorwayResponse(const QJsonDocument& doc);

    void storeForecasts(const QList<HourlyForecast>& forecasts, WeatherProvider provider);

    void fetchSunTimes(double lat, double lon);
    void applySunTimes();
    bool isDaytimeAt(const QDateTime& time) const;

    void fallbackToOpenMeteo(double lat, double lon, const QString& reason);

    static int metNorwaySymbolToWMO(const QString& symbolCode);
    static int nwsIconToWMO(const QString& iconUrl);

    void setLoading(bool loading);

    double effectiveLatitude() const;
    double effectiveLongitude() const;

    LocationProvider* m_locationProvider = nullptr;
    QNetworkAccessManager* m_networkManager;
    QTimer m_refreshTimer;

    QList<HourlyForecast> m_forecasts;
    WeatherProvider m_provider = WeatherProvider::None;
    QString m_locationName;
    bool m_valid = false;
    bool m_loading = false;

    QVector<QPair<QDateTime, QDateTime>> m_sunTimes;

    // Track last fetch coordinates to detect significant moves
    double m_lastFetchLat = 0.0;
    double m_lastFetchLon = 0.0;

    bool m_fetchInProgress = false;

    // Prevents loadingChanged() during QML incubation, which can crash
    // connectSignalsToMethods (#718)
    bool m_qmlReady = false;
    bool m_pendingFetch = false;

    static constexpr int REFRESH_INTERVAL_MS = 60 * 60 * 1000;  // 1 hour
    static constexpr double LOCATION_CHANGE_THRESHOLD = 0.1;     // ~11km
    static constexpr int MAX_HOURLY_ENTRIES = 73;                 // 3 days + current hour

    static const QString USER_AGENT;
};
