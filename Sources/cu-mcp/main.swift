// cu-mcp：Nerdle Computer Use 的 MCP 服务器（stdio）。
// 在 Claude Code / Codex 等 MCP 客户端中注册后，AI 可以看屏幕、读无障碍树、点击和输入，并调用本地 Nerdle 求解器。
//   cu-mcp [--data 目录] [--no-overlay] [--no-approval]
import ComputerUse
import Foundation
import MCPServer

let args = CommandLine.arguments
func value(_ name: String) -> String? {
    guard let i = args.firstIndex(of: name), i + 1 < args.count else { return nil }
    return args[i + 1]
}
if args.contains("--help") || args.contains("-h") {
    print("用法：cu-mcp [--data 目录] [--no-overlay] [--no-approval]\n通过标准输入输出说 MCP（JSON-RPC 2.0，每行一条）。")
    exit(0)
}
MainActor.assumeIsolated {
    var o = Session.Options()
    o.overlay = !args.contains("--no-overlay")
    o.requireApproval = !args.contains("--no-approval")
    MCPServer.runForever(session: Session(options: o), dataDir: value("--data"))
}
