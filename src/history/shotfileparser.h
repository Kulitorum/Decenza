#pragma once

#include <QString>
#include <QVector>
#include <QPointF>
#include <QVariantMap>
#include <QJsonObject>
#include "shothistory_types.h"

// .shot files (Tcl format) recorded by the original Decent Espresso tablet app.
class ShotFileParser {
public:
    struct ParseResult {
        bool success = false;
        QString errorMessage;
        ShotRecord record;
    };

    static ParseResult parse(const QByteArray& fileContents, const QString& filename = QString());

    static ParseResult parseFile(const QString& filePath);

    /**
     * Build a ShotRecord from the JSON that visualizer.coffee's
     * GET /api/shots/{id}/download returns: a flat `data` object of
     * `espresso_*` sample arrays aligned to a `timeframe` array, plus DYE
     * metadata at the top level.
     *
     * @param profileJson From GET /api/shots/{id}/profile?format=json (the
     *                    download carries only a profile_url). May be empty.
     * @param visualizerId Keys the deterministic ShotRecord uuid, so re-running
     *                    the recovery dedupes idempotently.
     * @param clockEpoch  Start time in Unix seconds from the shot-list entry
     *                    (the download's `clock` is null).
     */
    static ParseResult parseVisualizerShot(const QJsonObject& shotJson,
                                            const QString& profileJson,
                                            const QString& visualizerId,
                                            qint64 clockEpoch);

private:
    // Parse Tcl list format: {value1 value2 value3 ...}
    static QVector<double> parseTclList(const QString& listStr);

    // Parse Tcl dictionary format: key1 value1 key2 value2 ...
    static QVariantMap parseTclDict(const QString& dictStr);

    static QString extractValue(const QString& content, const QString& key);

    // Handles nested braces.
    static QString extractBracedBlock(const QString& content, const QString& key);

    static QVector<QPointF> toPointVector(const QVector<double>& times, const QVector<double>& values);

    static QString extractProfileJson(const QString& content);

    static QString generateUuid(qint64 timestamp, const QString& filename);
};
