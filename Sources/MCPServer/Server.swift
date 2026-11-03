import AppKit
import ComputerUse
import Foundation

/// MCP（Model Context Protocol）服务器：标准输入输出上的 JSON-RPC 2.0，每行一条消息。
/// 支持 initialize、ping、tools/list、tools/call；工具见 ComputerTools 与 NerdleTools。
@MainActor
public final class MCPServer {
    public static let supportedVersions = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]
    public static let serverVersion = "1.0.0"

    let computer: ComputerTools
    let nerdle: NerdleTools
    var tools: [Tool] { computer.tools + nerdle.tools }

    public init(session: Session = Session(), dataDir: String? = nil) {
        computer = ComputerTools(session: session)
        nerdle = NerdleTools(dataDir: dataDir)
    }

    static let instructions = """
    本服务器提供类似 Codex Computer Use 的 macOS 操作能力，以及本地 Nerdle 求解器。
    建议流程：screenshot 观察 → 必要时 ax_tree（拿到元素和屏幕坐标）或 ocr → click / type_text / key 操作 → 再 screenshot 确认。
    坐标：click 等默认使用最近一次 screenshot 的像素坐标（space=screenshot）；ax_tree 与 list_windows 给出的是屏幕坐标，需传 space=screen。
    安全：首次操作某个 App 会弹窗请用户授权；终端、系统设置、钥匙串等一律拒绝；用户按 ⌃⌥⌘. 急停、移动鼠标则暂停（需调用 resume）。
    Nerdle：nerdle_suggest 给出下一步推荐（反馈串 g 绿 p 紫 b 黑）；nerdle_new_game / nerdle_guess 可在本地出题和验证。
    """

    // MARK: 消息处理

    /// 处理一行 JSON；返回要写回的一行 JSON（通知没有返回）。
    public func handleLine(_ line: String) async -> String? {
        guard let data = line.data(using: .utf8),
              let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any]
        else {
            return Self.encode(Self.error(id: NSNull(), code: -32700, message: "无法解析 JSON"))
        }
        guard let resp = await handle(obj) else { return nil }
        return Self.encode(resp)
    }

    public func handle(_ msg: [String: Any]) async -> [String: Any]? {
        let id = msg["id"]
        guard let method = msg["method"] as? String else {
            return id == nil ? nil : Self.error(id: id!, code: -32600, message: "缺少 method")
        }
        let params = msg["params"] as? [String: Any] ?? [:]
        if id == nil { return nil }  // 通知：notifications/initialized、notifications/cancelled 等
        switch method {
        case "initialize":
            let asked = params["protocolVersion"] as? String ?? ""
            let version = Self.supportedVersions.contains(asked) ? asked : Self.supportedVersions[0]
            return Self.result(id: id!, [
                "protocolVersion": version,
                "capabilities": ["tools": ["listChanged": false]],
                "serverInfo": ["name": "nerdle-computer-use", "title": "Nerdle Computer Use", "version": Self.serverVersion],
                "instructions": Self.instructions,
            ])
        case "ping":
            return Self.result(id: id!, [:])
        case "tools/list":
            return Self.result(id: id!, ["tools": tools.map { $0.json }])
        case "tools/call":
            guard let name = params["name"] as? String else {
                return Self.error(id: id!, code: -32602, message: "缺少工具名")
            }
            let args = params["arguments"] as? [String: Any] ?? [:]
            guard let tool = tools.first(where: { $0.name == name }) else {
                return Self.error(id: id!, code: -32602, message: "未知工具：\(name)")
            }
            do {
                let content = try await tool.run(Args(args))
                return Self.result(id: id!, ["content": content.map { $0.json }, "isError": false])
            } catch {
                let text = (error as? CUError)?.description ?? (error as? ToolError)?.message ?? "\(error)"
                return Self.result(id: id!, ["content": [["type": "text", "text": text]], "isError": true])
            }
        default:
            return Self.error(id: id!, code: -32601, message: "不支持的方法：\(method)")
        }
    }

    static func result(id: Any, _ r: [String: Any]) -> [String: Any] { ["jsonrpc": "2.0", "id": id, "result": r] }

    static func error(id: Any, code: Int, message: String) -> [String: Any] {
        ["jsonrpc": "2.0", "id": id, "error": ["code": code, "message": message] as [String: Any]]
    }

    static func encode(_ o: [String: Any]) -> String {
        guard let d = try? JSONSerialization.data(withJSONObject: o, options: [.withoutEscapingSlashes]),
              let s = String(data: d, encoding: .utf8)
        else { return #"{"jsonrpc":"2.0","id":null,"error":{"code":-32603,"message":"编码失败"}}"# }
        return s
    }

    // MARK: 运行

    /// 主线程运行 NSApplication（授权弹窗、急停监听、悬浮层需要），后台线程读取标准输入。
    public static func runForever(session: Session, dataDir: String? = nil) -> Never {
        let app = NSApplication.shared
        app.setActivationPolicy(.accessory)
        EmergencyStop.shared.install()
        let server = MCPServer(session: session, dataDir: dataDir)
        EmergencyStop.shared.onTrigger = {
            Task { @MainActor in Overlay.shared.show("已急停：自动操作已停止") }
        }
        let out = FileHandle.standardOutput
        Thread.detachNewThread {
            while let line = readLine(strippingNewline: true) {
                if line.trimmingCharacters(in: .whitespaces).isEmpty { continue }
                let done = DispatchSemaphore(value: 0)
                Task { @MainActor in
                    if let resp = await server.handleLine(line) {
                        out.write(Data((resp + "\n").utf8))
                    }
                    done.signal()
                }
                done.wait()
            }
            exit(0)  // 客户端关闭了输入
        }
        app.run()
        exit(0)
    }
}
