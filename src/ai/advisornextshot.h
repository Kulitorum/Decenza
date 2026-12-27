#pragma once

#include "../controllers/profilemanager.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <optional>

class MachineState;
class Settings;

// Puts an advisor reply's values on the next shot: what would change, making the change, undoing
// it, and reminding the user of the part they do by hand (setting the grinder, weighing the dose).
// There is one, so every AI window and every client's home screen agree.
//
// A change is {field: "grind" | "rpm" | "dose" | "target", before, after}.
class AdvisorNextShot final : public QObject
{
    Q_OBJECT
public:
    // A reply's `structuredNext`, and the coffee, profile, equipment and recipe it is about.
    struct Advice {
        QJsonObject values;
        QString conversationKey;  // ConversationKey::derive
        qint64 recipeId = 0;
    };

    AdvisorNextShot(ProfileManager& profiles, Settings& settings, const MachineState& machine,
                    QObject* parent = nullptr);

    // What the app is set to for the next shot, under the names a reply's block uses. Empty when
    // `about` names another setup than the one loaded.
    static QJsonObject setupFor(const ProfileManager& profiles, const Settings& settings,
                                const Advice& about);

    // What an AI window shows: {changes, alreadySet, offerId, canUndo, available}. `alreadySet`
    // lists the advised values the next shot has, when it has them all. Empty when the advice is
    // about another setup than the one loaded, or there is nothing to show.
    QVariantMap offer(const Advice& advice) const;

    // Applies the offer `offerId` names, all of it. False, changing nothing, when the machine is
    // running or that is no longer the offer.
    bool update(const Advice& advice, const QString& offerId);
    // False, changing nothing, when the machine is running, or the setup has changed or a shot has
    // started since update().
    bool undo();

    // The by-hand changes the user has not acknowledged and the loaded setup still has.
    QVariantList reminder() const;
    void acknowledge();

signals:
    // The setup, the machine or the reminder changed: offer() and reminder() may answer differently.
    void changed();

private:
    struct Plan {
        BrewSettingsSnapshot setup;
        BrewSettingsValues values;
        QVariantList changes;
        QVariantList alreadySet;
        QString id;
    };
    struct Undo {
        BrewSettingsValues values;
        QString revision;  // the setup as update() left it
        QJsonObject reminderBefore;
        QJsonObject reminderAfter;
    };

    Plan plan(const QJsonObject& advice) const;
    void remember(const QVariantList& waiting, const QVariantList& changes);
    void scheduleChanged();

    ProfileManager& m_profiles;
    Settings& m_settings;
    const MachineState& m_machine;
    std::optional<Undo> m_undo;
    bool m_changedScheduled = false;
};
