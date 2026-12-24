#pragma once

#include <QObject>
#include <QPointer>

class ScaleDevice;
class ScaleDeviceProxy;

// Decides which scale the app weighs with, and points the proxy at it: the external scale if
// connected, else the machine's own, else the estimate from flow. Listeners connect to the
// proxy once and never see the change of hands.
class ActiveScale : public QObject {
    Q_OBJECT

public:
    ActiveScale(ScaleDevice& flowScale, ScaleDevice& builtInScale, ScaleDeviceProxy& proxy,
                QObject* parent = nullptr);

    // The external scale to weigh with whenever it is connected, over any transport. Pass null
    // before destroying it.
    void setExternal(ScaleDevice* scale);

private:
    void choose();

    ScaleDevice& m_flowScale;
    ScaleDevice& m_builtInScale;
    ScaleDeviceProxy& m_proxy;
    QPointer<ScaleDevice> m_external;
};
