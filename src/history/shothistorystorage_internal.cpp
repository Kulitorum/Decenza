#include "core/diagnosticlogging.h"
#include "shothistorystorage_internal.h"

#include "ai/shotsummarizer.h"
#include "profile/profile.h"
#include "ai/profileshapeindex.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLocale>

namespace decenza::storage::detail {

ProfileFrameInfo profileFrameInfoFromJson(const QString& profileJson)
{
    if (profileJson.isEmpty())
        return {};

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(profileJson.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        // Loud: an unparseable profile yields an empty title, so the stale-id
        // fallback's own log line (which requires a title) never fires.
        DIAG_WARN(STORAGE, "shothistorystorage_internal") << "profileFrameInfoFromJson: stored profile JSON unparseable ("
                   << parseError.errorString()
                   << ") - shape resolution disabled for this shot; falling back"
                   << "to the persisted kbId";
        return {};
    }

    const Profile profile = Profile::fromJson(doc);
    ProfileFrameInfo info;
    info.frameCount = static_cast<int>(profile.steps().size());
    if (!profile.steps().isEmpty())
        info.firstFrameSeconds = profile.steps().first().seconds;
    info.profileTitle = profile.title();
    info.editorType = profile.editorType();
    info.profile = profile;
    return info;
}

AnalysisInputs prepareAnalysisInputs(const QString& profileKbId,
                                     const QString& profileJson)
{
    AnalysisInputs inputs;

    const ProfileFrameInfo frameInfo = profileFrameInfoFromJson(profileJson);
    inputs.firstFrameSeconds = frameInfo.firstFrameSeconds;
    inputs.frameCount = frameInfo.frameCount;
    if (frameInfo.profile) {
        inputs.framePressureLimitsBar = frameInfo.profile->flowStepPressureLimitsBar();
        inputs.steps = frameInfo.profile->steps();
        inputs.targetVolumeMl = frameInfo.profile->targetVolume();
    }

    // Resolve the KB from the shot's OWN stored profile, not the persisted id:
    // a shot saved before a KB reorganization carries a stale profileKbId
    // (#1160/#1175), and a profile whose TITLE resolves to nothing may still be
    // a re-tuned copy of a documented one, recognisable by its frame structure
    // (resolve-profile-kb-by-shape). Title steps run first and always win.
    //
    // The parsed-with-frames gate is load-bearing: `Profile` default-constructs
    // titled "Default", a REAL shipped profile (resources/profiles/
    // default.json) whose KB entry carries flow_trend_ok and a UGS of 0.75, so
    // a shot with absent or unparseable profileJson would silently inherit its
    // suppression.
    const KbResolution resolution =
        (!frameInfo.profile || frameInfo.profile->steps().isEmpty())
            ? KbResolution{}
            : resolveProfileKb(*frameInfo.profile);

    // A title that fails to re-resolve while a stored id survives falls back to
    // that possibly STALE id, silently reinstating the bug D14a targets.
    if (resolution.isEmpty() && !frameInfo.profileTitle.isEmpty()
        && !profileKbId.isEmpty()) {
        DIAG_DEBUG(STORAGE, "shothistorystorage_internal") << "prepareAnalysisInputs: fresh re-resolve missed for title="
                 << frameInfo.profileTitle
                 << "— falling back to stored kbId=" << profileKbId;
    }

    // A fresh SHAPE match that contradicts the recorded id wins deliberately,
    // but the shot's analysis then changes, and this is the only place that
    // knows.
    if (resolution.origin == KbResolution::Origin::Shape
        && !profileKbId.isEmpty() && !resolution.ids.contains(profileKbId)) {
        DIAG_INFO(STORAGE, "shothistorystorage_internal") << "prepareAnalysisInputs: shape match" << resolution.ids
                << "disagrees with the recorded kbId" << profileKbId
                << "for title" << frameInfo.profileTitle
                << "- using the shape match; the recorded id is being ignored";
    }

    // Older shots and imports may have no parseable profileJson.
    const QStringList ids = resolution.isEmpty()
        ? (profileKbId.isEmpty() ? QStringList{} : QStringList{ profileKbId })
        : resolution.ids;

    // Per-fact transfer rules live in the accessors, never here — see the
    // block above ShotSummarizer::getAnalysisFlags(QStringList).
    inputs.analysisFlags = ShotSummarizer::getAnalysisFlags(ids);
    inputs.expertBand    = ShotSummarizer::expertBandForKbIds(ids);

    // Arm 1's question is structural, so any candidate set — shape or title —
    // gives it the context it needs.
    inputs.profileKbResolved = !ids.isEmpty();

    // Identity needs exactly one candidate; an ambiguous shape still
    // suppresses false positives but cannot say WHICH profile it came from.
    // On the stored-id fallback the origin is None, so that id reports as a
    // recorded identity rather than an inference.
    if (ids.size() == 1) {
        inputs.identityKbId = ids.first();
        inputs.identityFromShape = (resolution.origin == KbResolution::Origin::Shape);
    }
    return inputs;
}

bool use12h()
{
    static const bool val = QLocale::system().timeFormat(QLocale::ShortFormat).contains("AP", Qt::CaseInsensitive);
    return val;
}

} // namespace decenza::storage::detail
