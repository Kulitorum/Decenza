#include "difluidcloudclient.h"

#include "ble/refractometers/refractometerlogging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QUrl>

#define CLOUD_LOG(msg) REFRACTOMETER_LOG_STDERR_TAGGED("DiFluid Cloud", msg)
#define CLOUD_INFO(msg) REFRACTOMETER_INFO_STDERR_TAGGED("DiFluid Cloud", msg)
#define CLOUD_WARN(msg) REFRACTOMETER_WARN_STDERR_TAGGED("DiFluid Cloud", msg)

namespace {

// No event marks a server that never answers; this bounds the wait, as every other
// network client here does.
constexpr int TRANSFER_TIMEOUT_MS = 20000;

QString shape(const QJsonValue& v) {
    switch (v.type()) {
    case QJsonValue::String: return QStringLiteral("string(%1)").arg(v.toString().size());
    case QJsonValue::Array: return QStringLiteral("array(%1)").arg(v.toArray().size());
    case QJsonValue::Object: return QStringLiteral("object(%1)").arg(v.toObject().size());
    case QJsonValue::Bool: return QStringLiteral("bool");
    case QJsonValue::Double: return QStringLiteral("number");
    case QJsonValue::Null: return QStringLiteral("null");
    default: return QStringLiteral("absent");
    }
}

QString shown(const QJsonValue& v) {
    if (v.isString()) {
        const QUrl url(v.toString());
        if (url.isValid() && !url.host().isEmpty()) return QStringLiteral("host %1").arg(url.host());
        return QStringLiteral("\"%1\"").arg(v.toString());
    }
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}

} // namespace

DiFluidCloudClient::DiFluidCloudClient(QNetworkAccessManager* manager, QObject* parent)
    : QObject(parent), m_manager(manager) {}

QNetworkReply* DiFluidCloudClient::post(const QString& path, const QJsonObject& body,
                                        const QStringList& shownValues, Callback callback) {
    QNetworkRequest request(QUrl(QString::fromLatin1(BASE_URL) + path));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=utf-8"));
    request.setRawHeader("Accept", "application/json,*/*");
    request.setTransferTimeout(TRANSFER_TIMEOUT_MS);
    if (!m_token.isEmpty() && path != QLatin1String(LOGIN_PATH))
        request.setRawHeader("authorization", "bearer " + m_token.toUtf8());
    CLOUD_LOG(QStringLiteral("POST %1 with fields %2").arg(path, body.keys().join(QLatin1Char(','))));
    QNetworkReply* reply = m_manager->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, path, shownValues, onDone = std::move(callback)]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) return;
        const Result result = parse(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                                    reply->error(), reply->errorString(), reply->readAll());
        const QString line = describe(path, result, shownValues);
        if (result.ok) CLOUD_INFO(line);
        else CLOUD_WARN(line);
        onDone(result);
    });
    return reply;
}

DiFluidCloudClient::Result DiFluidCloudClient::parse(int httpStatus, QNetworkReply::NetworkError error,
                                                     const QString& errorString, const QByteArray& body) {
    Result r;
    r.httpStatus = httpStatus;
    const QJsonObject envelope = QJsonDocument::fromJson(body).object();
    if (envelope.contains(QLatin1String("code"))) r.code = envelope.value(QLatin1String("code")).toInt();
    // The live server says "message" (2026-11-29); CoffeeOS's own reader is not decoded, so "msg" stays a fallback.
    r.msg = envelope.value(QLatin1String("message")).toString();
    if (r.msg.isEmpty()) r.msg = envelope.value(QLatin1String("msg")).toString();
    r.data = envelope.value(QLatin1String("data"));

    if (error != QNetworkReply::NoError && httpStatus == 0)
        r.whyNot = errorString;
    else if (httpStatus < 200 || httpStatus >= 300)
        r.whyNot = QStringLiteral("HTTP %1").arg(httpStatus);
    else if (!r.code)
        r.whyNot = QStringLiteral("no result code in the reply");
    else if (*r.code != 0 && *r.code != 200)
        r.whyNot = QStringLiteral("result code %1").arg(*r.code);
    r.ok = r.whyNot.isEmpty();
    return r;
}

QString DiFluidCloudClient::describe(const QString& path, const Result& r, const QStringList& shownValues) {
    QStringList fields;
    if (r.data.isObject()) {
        const QJsonObject data = r.data.toObject();
        for (auto it = data.begin(); it != data.end(); ++it)
            fields.append(shownValues.contains(it.key())
                              ? QStringLiteral("%1=%2").arg(it.key(), shown(it.value()))
                              : QStringLiteral("%1:%2").arg(it.key(), shape(it.value())));
    } else {
        fields.append(QStringLiteral("data:%1").arg(shape(r.data)));
    }
    return QStringLiteral("%1: HTTP %2, code %3, msg \"%4\", %5%6")
        .arg(path)
        .arg(r.httpStatus)
        .arg(r.code ? QString::number(*r.code) : QStringLiteral("none"))
        .arg(r.msg)
        .arg(fields.join(QStringLiteral(", ")))
        .arg(r.ok ? QString() : QStringLiteral(" — failed: %1").arg(r.whyNot));
}

QString DiFluidCloudClient::stringField(const Result& result, const QString& name) {
    if (result.data.isString()) return result.data.toString();
    return result.data.toObject().value(name).toString();
}
