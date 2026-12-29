#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

// Local comparison only. Never expose a digest of private notes to subscribers.
struct ShotFeedbackGuard {
    QString uuid;
    QByteArray fingerprint;
    bool operator!=(const ShotFeedbackGuard& other) const
    { return uuid != other.uuid || fingerprint != other.fingerprint; }
};
struct BrewSummary {
    qint64 startEpochSec = 0;
    double durationSec = 0;
    double doseG = 0;
    double yieldG = 0;
    QString profile;
    qint64 id = 0;
    QString beverageType;
    int enjoyment = 0;
    QString visualizerUrl;
    ShotFeedbackGuard feedback;
};

struct BrewSnapshot {
    BrewSummary latest;
    QList<BrewSummary> brews;
};
