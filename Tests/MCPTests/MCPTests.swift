import ComputerUse
import MCPServer
import XCTest

@MainActor
final class MCPTests: XCTestCase {
    func makeServer() -> MCPServer {
        var o = Session.Options()
        o.requireApproval = false
        o.overlay = false
        return MCPServer(session: Session(options: o))
    }

    func call(_ s: MCPServer, _ id: Int, _ method: String, _ params: [String: Any] = [:]) async -> [String: Any] {
        await s.handle(["jsonrpc": "2.0", "id": id, "method": method, "params": params]) ?? [:]
    }

    func text(_ resp: [String: Any]) -> String {
        let r = resp["result"] as? [String: Any]
        let c = r?["content"] as? [[String: Any]] ?? []
        return c.compactMap { $0["text"] as? String }.joined(separator: "\n")
    }

    func testInitializeAndList() async {
        let s = makeServer()
        let r = await call(s, 1, "initialize", ["protocolVersion": "2025-06-18", "capabilities": [:] as [String: Any],
                                                 "clientInfo": ["name": "test", "version": "1"]])
        let result = r["result"] as? [String: Any]
        XCTAssertEqual(result?["protocolVersion"] as? String, "2025-06-18")
        XCTAssertNotNil((result?["capabilities"] as? [String: Any])?["tools"])
        let old = await call(s, 2, "initialize", ["protocolVersion": "1999-01-01"])
        XCTAssertEqual((old["result"] as? [String: Any])?["protocolVersion"] as? String, MCPServer.supportedVersions[0])
        let n = await s.handle(["jsonrpc": "2.0", "method": "notifications/initialized"])
        XCTAssertNil(n)
        let list = await call(s, 3, "tools/list")
        let tools = ((list["result"] as? [String: Any])?["tools"] as? [[String: Any]]) ?? []
        let names = Set(tools.compactMap { $0["name"] as? String })
        for t in ["screenshot", "ax_tree", "click", "type_text", "key", "ocr", "nerdle_suggest", "nerdle_new_game"] {
            XCTAssertTrue(names.contains(t), "缺少工具 \(t)")
        }
        for t in tools {
            let schema = t["inputSchema"] as? [String: Any]
            XCTAssertEqual(schema?["type"] as? String, "object")
        }
        let ping = await call(s, 4, "ping")
        XCTAssertNotNil(ping["result"])
        let bad = await call(s, 5, "no/such")
        XCTAssertEqual((bad["error"] as? [String: Any])?["code"] as? Int, -32601)
        let line = await s.handleLine("{not json")
        XCTAssertTrue(line?.contains("-32700") ?? false)
    }

    func testNerdleTools() async {
        let s = makeServer()
        let args: [String: Any] = [
            "length": 8, "strategy": "entropy",
            "history": [["guess": "48-32=16", "feedback": "pbbgpgpg"]],
        ]
        let sug = await call(s, 1, "tools/call", ["name": "nerdle_suggest", "arguments": args])
        XCTAssertEqual((sug["result"] as? [String: Any])?["isError"] as? Bool, false)
        XCTAssertTrue(text(sug).contains("剩余候选"), text(sug))
        let g = await call(s, 2, "tools/call", ["name": "nerdle_new_game", "arguments": ["length": 8, "seed": 7]])
        XCTAssertTrue(text(g).contains("g1"))
        let guess = await call(s, 3, "tools/call", ["name": "nerdle_guess",
                                                    "arguments": ["game_id": "g1", "equation": "48-32=16"]])
        XCTAssertTrue(text(guess).contains("第 1 次"), text(guess))
        let invalid = await call(s, 4, "tools/call", ["name": "nerdle_guess",
                                                      "arguments": ["game_id": "g1", "equation": "48-32=17"]])
        XCTAssertEqual((invalid["result"] as? [String: Any])?["isError"] as? Bool, true)
        let unknown = await call(s, 5, "tools/call", ["name": "nope", "arguments": [:] as [String: Any]])
        XCTAssertEqual((unknown["error"] as? [String: Any])?["code"] as? Int, -32602)
    }

    func testComputerToolsValidate() async {
        let s = makeServer()
        // 没有截图时用截图坐标点击应报参数错误，而不是崩溃或真的点击
        let r = await call(s, 1, "tools/call", ["name": "click", "arguments": ["x": 10, "y": 10]])
        XCTAssertEqual((r["result"] as? [String: Any])?["isError"] as? Bool, true)
        XCTAssertTrue(text(r).contains("截图"), text(r))
        let k = await call(s, 2, "tools/call", ["name": "key", "arguments": ["combo": "hyper+q"]])
        XCTAssertEqual((k["result"] as? [String: Any])?["isError"] as? Bool, true)
        let url = await call(s, 3, "tools/call", ["name": "open_url", "arguments": ["url": "file:///etc/passwd"]])
        XCTAssertEqual((url["result"] as? [String: Any])?["isError"] as? Bool, true)
    }
}
