#pragma once

// NOT part of the public API — do not include from outside src/history/.

#include <QString>
#include <QStringList>

#include <optional>

#include "../ai/shotanalysis.h"  // ShotAnalysis::ExpertBand
#include "../profile/profile.h" // ProfileFrameInfo::profile
#include "../ai/profileshapeindex.h" // KbResolution

namespace decenza::storage::detail {

// Defaults (-1) mean "unknown", so skip-first-frame detection falls back to
// its hard 2 s window.
struct ProfileFrameInfo {
    int frameCount = -1;
    double firstFrameSeconds = -1.0;
    // For a fresh kbId re-resolution against the current KB: the persisted
    // profileKbId can be stale for shots saved before a KB reorganization
    // (#1160/#1175).
    QString profileTitle;
    QString editorType;
    // The parsed profile, so SHAPE resolution reuses this parse. Optional
    // because a default-constructed Profile is not neutral: it is titled
    // "Default", a real shipped profile whose KB entry carries flow_trend_ok,
    // so an unchecked caller would hand an unreadable shot another profile's
    // suppression flags.
    std::optional<Profile> profile;
};

ProfileFrameInfo profileFrameInfoFromJson(const QString& profileJson);

// One preparation for saveShot, loadShotRecordStatic and convertShotRecord,
// so the three cannot diverge.
struct AnalysisInputs {
    QStringList analysisFlags;
    double firstFrameSeconds = -1.0;
    int frameCount = -1;
    std::optional<ShotAnalysis::ExpertBand> expertBand;  // cited per-profile band (D14); nullopt → no-op
    // From the shot's own saved profile; empty when it did not parse.
    QVector<double> framePressureLimitsBar;
    QList<ProfileFrame> steps;
    double targetVolumeMl = 0.0;

    // Gates grind Arm 1 (openspec: skip-grind-arm1-when-kb-unresolved).
    // Read this, never derive it from the persisted profileKbId: a profile can
    // resolve by SHAPE with no persisted id (resolve-profile-kb-by-shape), and
    // the shape answers Arm 1's question — is the flow goal a real target or
    // a safety limiter.
    bool profileKbResolved = false;

    // The KB entry to NAME when a surface shows which profile's knowledge was
    // used. Empty when nothing resolved, or when the shape matched several
    // entries: there is no single profile to name, though the analysis facts
    // above still transfer.
    QString identityKbId;

    // So a surface can present a shape match as a derivation ("Based on X")
    // rather than as something the profile's own name asserted.
    bool identityFromShape = false;
};

AnalysisInputs prepareAnalysisInputs(const QString& profileKbId,
                                     const QString& profileJson);

// Cached after the first call so QLocale is not re-walked on every row.
bool use12h();

} // namespace decenza::storage::detail
