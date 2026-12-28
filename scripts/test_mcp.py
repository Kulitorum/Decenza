#!/usr/bin/env python3
"""Smoke-test a running app's MCP server: python3 scripts/test_mcp.py [host:port]

Changes nothing: it calls only read actions. The app needs MCP on. What each tool does is covered by
the unit tests of the service it calls; this covers the real wiring in main.cpp, which they do not.
"""
import json
import sys
import urllib.request

BASE = f"http://{sys.argv[1] if len(sys.argv) > 1 else 'localhost:8888'}/mcp"

READS = [
    ("app", ["info", "log", "log_sessions", "log_census"]),
    ("machine_status", ["state", "telemetry", "steam_health"]),
    ("devices", ["status", "wifi_results"]),
    ("shot", ["list"]),
    ("recipe", ["list"]),
    ("profile", ["list", "get"]),
    ("bag", ["list"]),
    ("equipment", ["list"]),
    ("dialing", ["context", "grinder_calibration", "get_next_shot"]),
    ("ai_advisor", ["list_conversations"]),
    ("settings", ["get"]),
    ("calibration", ["get", "get_profile_flow", "list_profile_flow"]),
    ("theme", ["get"]),
    ("mqtt", ["get"]),
    ("backup", ["list"]),
]
RESOURCES = ["machine/state", "machine/telemetry", "profiles/active", "profiles/list", "shots/recent", "debug/memory"]

session = None
failures = 0


def rpc(method, params):
    global session
    headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
    if session:
        headers["Mcp-Session-Id"] = session
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params}).encode()
    with urllib.request.urlopen(urllib.request.Request(BASE, body, headers), timeout=30) as reply:
        session = reply.headers.get("Mcp-Session-Id") or session
        return json.load(reply)


def check(name, ok, detail=""):
    global failures
    failures += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {name}{'' if ok else f': {detail}'}")


def call(tool, args):
    """The tool's failure text, or None when it answered."""
    reply = rpc("tools/call", {"name": tool, "arguments": args})
    if "error" in reply:
        return reply["error"]["message"]
    result = reply["result"]
    text = next((c["text"] for c in result["content"] if "text" in c), "")
    return text if result.get("isError") else None


info = rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                          "clientInfo": {"name": "test_mcp", "version": "1"}})["result"]
print(f"{info['serverInfo']['name']} {info['serverInfo']['version']}, protocol {info['protocolVersion']}")

tools = {t["name"]: t for t in rpc("tools/list", {})["result"]["tools"]}
check(f"tools/list ({len(tools)} tools)", len(tools) > 0)

for tool, actions in READS:
    for action in actions:
        reason = call(tool, {"action": action})
        check(f"{tool} {action}", reason is None, reason)
for kind in ("steam_pitcher", "water_vessel", "flush"):
    reason = call("preset", {"action": "list", "kind": kind})
    check(f"preset list {kind}", reason is None, reason)

for name, tool in tools.items():
    if "action" in tool["inputSchema"].get("properties", {}):
        check(f"{name} refuses an unknown action", call(name, {"action": "nonsense"}) is not None, "it was accepted")

for uri in RESOURCES:
    reply = rpc("resources/read", {"uri": f"decenza://{uri}"})
    check(f"decenza://{uri}", "error" not in reply, reply.get("error"))

print(f"{failures} failed")
sys.exit(failures > 0)
