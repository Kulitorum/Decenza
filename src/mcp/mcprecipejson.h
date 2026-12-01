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

// Full recipe JSON; the linked bag comes from the view the loaders attach.
QJsonObject recipeToJson(const Recipe& r, Settings* settings, qint64 shotCount = -1,
                         const QHash<QString, QString>& bevByTitle = {});

// The error for a storage failure reason ("nameInUse", a water rule), else
// `fallback`. Shared by every recipe write tool.
QJsonObject failureResponse(const QString& reason, const QString& fallback);

// The response for a RecipeStorage::recipeCreated result, shared by
// recipe_create, recipe_create_from_shot and recipe_clone.
QJsonObject createdResponse(qint64 recipeId, const QVariantMap& recipe, Settings* settings,
                            const QString& failureMessage);

} // namespace McpRecipeJson
