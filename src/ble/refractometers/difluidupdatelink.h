#pragma once

#include "difluidframe.h"

#include <QObject>
#include <QString>

#include <functional>

/**
 * What a DiFluid driver lends the WiFi firmware update: its identity and its encrypted
 * channel. The RS and the R2 on FF01 each own one; the update session talks only to this.
 *
 * Replies on the update registers (func 0 and 6) come here instead of through the
 * driver's own frame log, because they can echo the WiFi password or carry the cloud
 * challenge. The session decides what of them is logged.
 */
class DiFluidUpdateLink : public QObject {
    Q_OBJECT

public:
    // Writes one request on the driver's channel; false if nothing was written.
    using Sender = std::function<bool(const DiFluidFrame::Command&, const QByteArray&, quint8 keyLevel)>;

    DiFluidUpdateLink(DiFluidFrame::Channel* channel, DiFluidFrame::Padding padding, Sender sender,
                      QObject* parent);

    // Ready: connected, identity read, encrypted channel up.
    bool isReady() const { return m_ready; }
    // The model's product code, as DiFluid's cloud knows it (DiFluidFrame::*_PRODUCT_CODE).
    QString deviceModel() const { return m_deviceModel; }
    QString firmwareVersion() const { return m_firmwareVersion; }
    DiFluidFrame::Padding padding() const { return m_padding; }

    bool send(const DiFluidFrame::Command& command, const QByteArray& payload, quint8 keyLevel);
    void setLevel2Cipher(const DiFluidFrame::Cipher& cipher);

    // Driver side.
    static bool isUpdateReply(const DiFluidFrame::Message& message) {
        return message.func == 0 || message.func == 6;
    }
    void setReady(const QString& deviceModel, const QString& firmwareVersion);
    void setNotReady();
    void deliver(const DiFluidFrame::Message& message) { emit replyReceived(message); }

signals:
    void readyChanged();
    void replyReceived(const DiFluidFrame::Message& message);

private:
    DiFluidFrame::Channel* m_channel;
    DiFluidFrame::Padding m_padding;
    Sender m_sender;
    bool m_ready = false;
    QString m_deviceModel;
    QString m_firmwareVersion;
};
