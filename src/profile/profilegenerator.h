#pragma once

#include "profileframe.h"
#include "profileparams.h"
#include <QList>

class Profile;

// D-Flow matches de1app's update_D-Flow, A-Flow update_A-Flow, Pressure
// pressure_to_advanced_list() and Flow flow_to_advanced_list().
class ProfileGenerator {
public:
    static QList<ProfileFrame> generateFrames(const ProfileParams& params);

    static Profile createProfile(const ProfileParams& params,
                                  const QString& title = "New Profile");

private:
    // D-Flow frame generators
    static ProfileFrame createFillFrame(const ProfileParams& params);
    static ProfileFrame createInfuseFrame(const ProfileParams& params);
    static ProfileFrame createPourFrame(const ProfileParams& params);

    // A-Flow frame generation
    static QList<ProfileFrame> generateAFlowFrames(const ProfileParams& params);

    // Simple pressure/flow profile generators
    static QList<ProfileFrame> generatePressureFrames(const ProfileParams& params);
    static QList<ProfileFrame> generateFlowFrames(const ProfileParams& params);
};
