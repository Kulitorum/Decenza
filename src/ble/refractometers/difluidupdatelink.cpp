#include "difluidupdatelink.h"

#include <utility>

DiFluidUpdateLink::DiFluidUpdateLink(DiFluidFrame::Channel* channel, DiFluidFrame::Padding padding,
                                     Sender sender, QObject* parent)
    : QObject(parent), m_channel(channel), m_padding(padding), m_sender(std::move(sender)) {}

bool DiFluidUpdateLink::send(const DiFluidFrame::Command& command, const QByteArray& payload, quint8 keyLevel) {
    return m_ready && m_sender(command, payload, keyLevel);
}

void DiFluidUpdateLink::setLevel2Cipher(const DiFluidFrame::Cipher& cipher) {
    m_channel->setLevel2Cipher(cipher);
}

void DiFluidUpdateLink::setReady(const QString& deviceModel, const QString& firmwareVersion) {
    const bool changed = !m_ready || deviceModel != m_deviceModel || firmwareVersion != m_firmwareVersion;
    m_ready = true;
    m_deviceModel = deviceModel;
    m_firmwareVersion = firmwareVersion;
    if (changed) emit readyChanged();
}

void DiFluidUpdateLink::setNotReady() {
    if (!m_ready) return;
    m_ready = false;
    m_channel->clearLevel2Cipher();
    emit readyChanged();
}
