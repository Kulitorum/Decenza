#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariantMap>

class ProfileManager;

// The recipe service's rows and failures as MCP sends them.
namespace McpRecipeJson {

QJsonObject hotWaterBlockFromMcp(const QJsonObject& mcp);

QJsonObject recipeToJson(const QVariantMap& row, qint64 activeRecipeId, const ProfileManager* profiles);

QJsonObject failureResponse(const QString& operation, const QString& reason, const QVariantMap& result);

} // namespace McpRecipeJson
