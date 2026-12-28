#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

struct Recipe;
class Settings;

// Recipe <-> MCP JSON, apart from the tool registrations so a test can link it
// without mcptools_recipes.cpp, which pulls in MainController's whole closure.
namespace McpRecipeJson {

QJsonObject hotWaterBlockToMcp(const QJsonObject& native);
QJsonObject hotWaterBlockFromMcp(const QJsonObject& mcp);

// Why recipe_create or recipe_update refuses `args`, or empty. A schema is only advice to the model.
QString recipeArgsError(const QJsonObject& args);

// The linked bag comes from the view the loaders attach.
QJsonObject recipeToJson(const Recipe& r, Settings* settings, qint64 shotCount = -1,
                         const QHash<QString, QString>& bevByTitle = {});

// The error for a storage failure reason ("nameInUse", a water rule), else
// `fallback`.
QJsonObject failureResponse(const QString& reason, const QString& fallback);

// For a RecipeStorage::recipeCreated result.
QJsonObject createdResponse(qint64 recipeId, const QVariantMap& recipe, Settings* settings,
                            const QString& failureMessage);

} // namespace McpRecipeJson
