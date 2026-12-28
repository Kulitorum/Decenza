#include "mcptools.h"
#include "mcplogging.h"
#include "mcpresourceregistry.h"
#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../controllers/profilemanager.h"
#include "../history/shothistorystorage.h"
#include "../machine/machinestate.h"

void registerMcpTools(McpServer& server, const McpServices& services)
{
    for (const auto registerTools : {registerAITools, registerAgentTools, registerAppTools, registerBagTools,
                                     registerBeanSearchTool, registerDeviceTools, registerDialingTools,
                                     registerEquipmentTools, registerMachineTools, registerPresetsTools,
                                     registerProfileTools, registerRecipeTools, registerSettingsTools,
                                     registerShotTools})
        registerTools(server.toolRegistry(), services);
    registerMcpResources(server.resourceRegistry(), server.toolRegistry(), services);
    MCP_LOG_TAGGED("Server", QStringLiteral("Registered %1 tools and %2 resources")
                       .arg(server.toolRegistry()->listTools(2, QStringLiteral("2025-11-25")).size())
                       .arg(server.resourceRegistry()->listResources(QStringLiteral("2025-11-25")).size()));

    const auto announce = [&server](const char* uri) {
        return [&server, uri] { server.notifyResourceChanged(QLatin1String(uri)); };
    };
    QObject::connect(services.machineState, &MachineState::phaseChanged, &server, announce("decenza://machine/state"));
    QObject::connect(services.profileManager, &ProfileManager::currentProfileChanged, &server,
                     announce("decenza://profiles/active"));
    QObject::connect(services.shotHistory, &ShotHistoryStorage::shotSaved, &server, announce("decenza://shots/recent"));
}
