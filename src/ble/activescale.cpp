#include "activescale.h"

#include "scaledevice.h"
#include "scaledeviceproxy.h"

ActiveScale::ActiveScale(ScaleDevice& flowScale, ScaleDevice& builtInScale, ScaleDeviceProxy& proxy,
                         QObject* parent)
    : QObject(parent), m_flowScale(flowScale), m_builtInScale(builtInScale), m_proxy(proxy)
{
    connect(&builtInScale, &ScaleDevice::connectedChanged, this, &ActiveScale::choose);
    choose();
}

void ActiveScale::setExternal(ScaleDevice* scale)
{
    if (m_external)
        disconnect(m_external, nullptr, this, nullptr);
    m_external = scale;
    if (scale)
        connect(scale, &ScaleDevice::connectedChanged, this, &ActiveScale::choose);
    choose();
}

void ActiveScale::choose()
{
    if (m_external && m_external->isConnected())
        m_proxy.setTarget(m_external);
    else if (m_builtInScale.isConnected())
        m_proxy.setTarget(&m_builtInScale);
    else
        m_proxy.setTarget(&m_flowScale);
}
