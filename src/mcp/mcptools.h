#pragma once

#include "mcpservices.h"

class McpResourceRegistry;
class McpServer;
class McpToolRegistry;

// Gives the server its tools and resources, and tells its clients when a resource changes.
void registerMcpTools(McpServer& server, const McpServices& services);

// What it registers, one per mcptools_*.cpp.
void registerMcpResources(McpResourceRegistry* registry, const McpToolRegistry* tools, const McpServices& services);
void registerAITools(McpToolRegistry* registry, const McpServices& services);
void registerAgentTools(McpToolRegistry* registry, const McpServices& services);
void registerAppTools(McpToolRegistry* registry, const McpServices& services);
void registerBagTools(McpToolRegistry* registry, const McpServices& services);
void registerBeanSearchTool(McpToolRegistry* registry, const McpServices& services);
void registerDeviceTools(McpToolRegistry* registry, const McpServices& services);
void registerDialingTools(McpToolRegistry* registry, const McpServices& services);
void registerEquipmentTools(McpToolRegistry* registry, const McpServices& services);
void registerMachineTools(McpToolRegistry* registry, const McpServices& services);
void registerPresetsTools(McpToolRegistry* registry, const McpServices& services);
void registerProfileTools(McpToolRegistry* registry, const McpServices& services);
void registerRecipeTools(McpToolRegistry* registry, const McpServices& services);
void registerSettingsTools(McpToolRegistry* registry, const McpServices& services);
void registerShotTools(McpToolRegistry* registry, const McpServices& services);
