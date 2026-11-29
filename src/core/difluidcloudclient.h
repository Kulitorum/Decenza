#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkReply>
#include <QObject>
#include <QStringList>

#include <functional>
#include <optional>

class QNetworkAccessManager;

/**
 * DiFluid's cloud API, as CoffeeOS calls it for firmware updates (controllers/device/
 * device.dart: toolVersion, random, bleKey). JSON in, a {code, msg, data} envelope out.
 *
 * Every response is logged once, here, in a form that carries no secret: status, code,
 * message, and each data field's name and size. Only the fields a caller names in
 * `shownValues` have their values printed; a URL is printed as its host.
 */
class DiFluidCloudClient : public QObject {
    Q_OBJECT

public:
    static constexpr auto BASE_URL = "https://cloud-gateway-os.digitizefluid.com";
    static constexpr auto LOGIN_PATH = "/user/user/login";
    static constexpr auto VERSION_PATH = "/system/device/tool/version";
    static constexpr auto RANDOM_PATH = "/system/device/tool/random";
    static constexpr auto BLE_KEY_PATH = "/system/device/tool/bleKey";
    // The server's "sign in first" result code, in an HTTP 200 reply.
    static constexpr int UNAUTHORISED_CODE = 401;

    struct Result {
        bool ok = false;
        int httpStatus = 0;
        std::optional<int> code;
        QString msg;
        QJsonValue data;
        QString whyNot;  // set when !ok
    };
    using Callback = std::function<void(const Result&)>;

    explicit DiFluidCloudClient(QNetworkAccessManager* manager, QObject* parent = nullptr);

    // Sent as "authorization: bearer <token>" on every request but the sign-in,
    // as CoffeeOS does (DFUserController::setHttpHeader, user.dart:837).
    void setAccessToken(const QString& token) { m_token = token; }
    bool hasAccessToken() const { return !m_token.isEmpty(); }
    static bool isUnauthorised(const Result& r) { return r.code == UNAUTHORISED_CODE; }

    // The reply is parented to the manager; abort() it to cancel, and the callback does not run.
    QNetworkReply* post(const QString& path, const QJsonObject& body, const QStringList& shownValues,
                        Callback callback);

    // The data field `name`, from either {data: {name: …}} or a bare {data: "…"}.
    static QString stringField(const Result& result, const QString& name);

    static Result parse(int httpStatus, QNetworkReply::NetworkError error, const QString& errorString,
                        const QByteArray& body);
    static QString describe(const QString& path, const Result& result, const QStringList& shownValues);

private:
    QNetworkAccessManager* m_manager;
    QString m_token;
};
